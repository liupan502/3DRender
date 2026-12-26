#!/usr/bin/env python3
"""Offline material package compiler.

Combines the engine material shader templates with every material's vertex and
fragment hook source, compiles the fixed variant matrix with glslc, extracts
descriptor binding / push constant metadata from the effective (preprocessed)
shader sources, and packs the material manifest, parameter layouts, binding
metadata and every SPIR-V variant into a single .zmat package.

Package layout (little-endian), matching MaterialPackage in the engine:

    header          (64 bytes)
    manifest        (UTF-8 JSON)
    shader table    (64 bytes * shader_count, format version 2)
    param table     (16 bytes * param_count, all shaders)
    binding table   (24 bytes * binding_count, all variants)
    push table      (12 bytes * push_count, all variants)
    variant table   (48 bytes * variant_count, all shaders, format version 2)
    string table    (UTF-8 names / keys)
    blob data       (all SPIR-V blobs, each padded to 4 bytes)

Format version 1 packages (48 byte shader entries, 32 byte variant entries,
no binding metadata) remain readable by the engine runtime.

Usage:
    python tools/compile_material.py --shader-root code/shaders \
        --output code/shaders/spv/material/materials.zmat \
        code/shaders/materials/*.mat
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

MARKER = "//__MATERIAL_USER_SOURCE__"

MAGIC = b"ZMAT"
FORMAT_VERSION = 2
HEADER_SIZE = 64
SHADER_ENTRY_SIZE = 64
PARAM_ENTRY_SIZE = 16
VARIANT_ENTRY_SIZE = 48
BINDING_ENTRY_SIZE = 24
PUSH_ENTRY_SIZE = 12
FLAG_LIT = 1 << 0
FLAG_HAS_ENV = 1 << 1
FLAG_VERTEX_STAGE = 1 << 2
FLAG_FRAGMENT_STAGE = 1 << 3
HEADER_FLAG_BINDING_METADATA = 1 << 0

STD140_TYPES = {
    "float": (4, 4),
    "int": (4, 4),
    "vec2": (8, 8),
    "vec3": (16, 12),
    "vec4": (16, 16),
    "mat4": (16, 64),
    "ivec4": (16, 16),
}

PARAM_TYPE_ID = {
    "float": 0,
    "int": 1,
    "vec2": 2,
    "vec3": 3,
    "vec4": 4,
    "mat4": 5,
}

# Must match rhi::DescriptorType.
DESC_TYPE_SAMPLER = 1
DESC_TYPE_UNIFORM_BUFFER = 2

# Must match rhi::ShaderStageType bit values.
STAGE_VERTEX = 1
STAGE_FRAGMENT = 2

SHADER_STRUCT = struct.Struct("<IHHIIIIIQIHIHH14x")
VARIANT_STRUCT = struct.Struct("<IHHIIIIIIII8x")
BINDING_STRUCT = struct.Struct("<IHHHHHHII")
PUSH_STRUCT = struct.Struct("<III")
HEADER_STRUCT = struct.Struct("<4sHH" + "I" * 14)

assert SHADER_STRUCT.size == SHADER_ENTRY_SIZE
assert VARIANT_STRUCT.size == VARIANT_ENTRY_SIZE
assert BINDING_STRUCT.size == BINDING_ENTRY_SIZE
assert PUSH_STRUCT.size == PUSH_ENTRY_SIZE
assert HEADER_STRUCT.size == HEADER_SIZE


def find_glslc() -> str:
    sdk = os.environ.get("VULKAN_SDK")
    if sdk:
        sdk_path = Path(sdk)
        candidate = sdk_path / ("Bin" if sys.platform == "win32" else "bin") / (
            "glslc.exe" if sys.platform == "win32" else "glslc"
        )
        if candidate.is_file():
            return str(candidate.resolve())

    found = shutil.which("glslc")
    if found:
        return found

    raise FileNotFoundError(
        "glslc not found. Set VULKAN_SDK or ensure glslc is in PATH."
    )


def align_up(value: int, alignment: int) -> int:
    return (value + alignment - 1) // alignment * alignment


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", "", text)
    return text


DIRECTIVE_RE = re.compile(r"^\s*#\s*(\w+)\b(.*)$")
IDENT_RE = re.compile(r"[A-Za-z_]\w*")


def _eval_numeric_expression(expr: str, macros: dict) -> int:
    """Evaluate a small preprocessor constant expression."""
    def expand_defined(match):
        name = match.group(1) or match.group(2)
        return "1" if name in macros else "0"

    expr = re.sub(
        r"defined\s*\(\s*([A-Za-z_]\w*)\s*\)|defined\s+([A-Za-z_]\w*)",
        expand_defined,
        expr,
    )

    def replace_ident(match):
        name = match.group(0)
        if name in ("and", "or", "not"):
            return name
        if name not in macros:
            return "0"
        value = macros[name].strip()
        if not value:
            return "0"
        return value

    expr = IDENT_RE.sub(replace_ident, expr)
    expr = expr.replace("&&", " and ").replace("||", " or ")
    expr = re.sub(r"(?<![=!<>])!(?!=)", " not ", expr)
    if not re.fullmatch(r"[0-9a-zA-Z_()+\-*/%<>=&|^~.\s]+", expr):
        raise ValueError(f"unsupported preprocessor expression: {expr!r}")
    try:
        return int(eval(expr, {"__builtins__": {}}, {}))
    except Exception as error:
        raise ValueError(
            f"failed to evaluate preprocessor expression {expr!r}: {error}"
        )


def preprocess_glsl(source: str, macros: dict, include_dirs,
                    depth: int = 0) -> str:
    """Minimal GLSL preprocessor used to extract effective binding metadata.

    The runtime does not use this code; it only needs to resolve #include,
    #define and conditional blocks exactly like glslc does for the fixed
    variant matrix.
    """
    if depth > 16:
        raise ValueError("shader include depth exceeded")

    lines_out = []
    # Each stack entry tracks whether any branch has been taken in the current
    # conditional group and the active state of the enclosing scope.
    stack = []
    active = True

    for raw_line in source.splitlines():
        match = DIRECTIVE_RE.match(raw_line)
        if not match:
            if active:
                lines_out.append(raw_line)
            continue

        directive = match.group(1)
        rest = match.group(2).strip()

        if directive in ("version", "extension", "pragma", "line"):
            continue

        if directive == "define":
            if not active:
                continue
            definition = re.match(r"([A-Za-z_]\w*)(?:\s+(.*))?$", rest)
            if definition:
                macros[definition.group(1)] = (definition.group(2) or "").strip()
        elif directive == "undef":
            if active and rest:
                macros.pop(rest.split()[0], None)
        elif directive in ("ifdef", "ifndef"):
            name = rest.split()[0] if rest else ""
            condition = name in macros
            if directive == "ifndef":
                condition = not condition
            parent = active
            branch = parent and condition
            stack.append({"parent": parent, "taken": branch, "active": branch})
            active = branch
        elif directive == "if":
            condition = _eval_numeric_expression(rest, macros) if active else False
            parent = active
            branch = parent and bool(condition)
            stack.append({"parent": parent, "taken": branch, "active": branch})
            active = branch
        elif directive == "elif":
            if not stack:
                raise ValueError("#elif without #if")
            top = stack[-1]
            condition = (_eval_numeric_expression(rest, macros)
                         if top["parent"] else False)
            branch = top["parent"] and not top["taken"] and bool(condition)
            top["active"] = branch
            if branch:
                top["taken"] = True
            active = branch
        elif directive == "else":
            if not stack:
                raise ValueError("#else without #if")
            top = stack[-1]
            branch = top["parent"] and not top["taken"]
            top["active"] = branch
            top["taken"] = True
            active = branch
        elif directive == "endif":
            if not stack:
                raise ValueError("#endif without #if")
            top = stack.pop()
            active = top["parent"]
        elif directive == "include":
            if not active:
                continue
            include_match = re.match(r'["<]([^">]+)[">]', rest)
            if not include_match:
                raise ValueError(f"unsupported #include directive: {rest}")
            include_name = include_match.group(1)
            include_path = None
            for directory in include_dirs:
                candidate = Path(directory) / include_name
                if candidate.is_file():
                    include_path = candidate
                    break
            if include_path is None:
                raise ValueError(f"shader include not found: {include_name}")
            include_source = strip_comments(include_path.read_text(encoding="utf-8"))
            lines_out.append(
                preprocess_glsl(include_source, macros, include_dirs, depth + 1))

    if stack:
        raise ValueError("unterminated preprocessor conditional")
    return "\n".join(lines_out)


def parse_layout_attrs(body: str) -> dict:
    attrs = {}
    for part in body.split(","):
        part = part.strip()
        if not part:
            continue
        if "=" in part:
            key, value = part.split("=", 1)
            attrs[key.strip()] = value.strip()
        else:
            attrs[part] = ""
    return attrs


def resolve_int(token: str, macros: dict) -> int:
    token = token.strip()
    if re.fullmatch(r"[0-9]+", token):
        return int(token)
    return _eval_numeric_expression(token, macros)


def _read_declaration(text: str, start: int):
    """Return the declaration following a layout qualifier up to its ';'."""
    depth = 0
    index = start
    length = len(text)
    while index < length:
        char = text[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
        elif char == ";" and depth == 0:
            return text[start:index + 1], index + 1
        index += 1
    raise ValueError("unterminated uniform declaration")


def _matching_brace(text: str, open_index: int) -> int:
    depth = 0
    for index in range(open_index, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return index
    raise ValueError("unterminated uniform block")


def _parse_instance(instance: str, macros: dict):
    instance = instance.strip().rstrip(";").strip()
    if not instance:
        return "", 0
    match = re.match(
        r"^([A-Za-z_]\w*)\s*(?:\[\s*([^\]]+)\s*\])?\s*$", instance)
    if not match:
        raise ValueError(f"unsupported uniform instance declaration: {instance!r}")
    name, array_size = match.groups()
    count = resolve_int(array_size, macros) if array_size else 1
    return name, max(count, 1)


def _merge_binding(bindings: list, binding: dict) -> None:
    for existing in bindings:
        if (existing["set"] == binding["set"] and
                existing["binding"] == binding["binding"]):
            if existing["descriptor_type"] != binding["descriptor_type"]:
                raise ValueError(
                    f"conflicting descriptor types for binding "
                    f"{binding['binding']}")
            if existing["name"] != binding["name"]:
                raise ValueError(
                    f"conflicting binding names for binding "
                    f"{binding['binding']}: {existing['name']} vs "
                    f"{binding['name']}")
            existing["stage_flags"] |= binding["stage_flags"]
            existing["descriptor_count"] = max(
                existing["descriptor_count"], binding["descriptor_count"])
            return
        if (existing["set"] == binding["set"] and
                existing["name"] == binding["name"]):
            raise ValueError(
                f"duplicate binding name {binding['name']} at different bindings")
    bindings.append(binding)


def extract_bindings(source: str, stage_flag: int, macros: dict) -> list:
    bindings = []
    for match in re.finditer(
            r"\blayout\s*\(([^)]*)\)\s*(uniform|buffer)\b", source):
        attrs = parse_layout_attrs(match.group(1))
        if "binding" not in attrs or "push_constant" in attrs:
            continue

        set_index = resolve_int(attrs.get("set", "0"), macros)
        binding_index = resolve_int(attrs["binding"], macros)
        declaration, _ = _read_declaration(source, match.end())

        if "{" in declaration:
            brace_start = declaration.index("{")
            brace_end = _matching_brace(declaration, brace_start)
            block_head = declaration[:brace_start].strip()
            block_name = block_head.split()[-1] if block_head.split() else ""
            instance = declaration[brace_end + 1:].strip()
            name, count = _parse_instance(instance, macros)
            if not name:
                name = block_name
            if not name:
                raise ValueError(
                    f"uniform block at binding {binding_index} has no name")
            desc_type = DESC_TYPE_UNIFORM_BUFFER
        else:
            stripped = declaration.strip().rstrip(";").strip()
            member = re.match(
                r"^([A-Za-z_]\w*)\s+([A-Za-z_]\w*)\s*"
                r"(?:\[\s*([^\]]+)\s*\])?\s*$",
                stripped,
            )
            if not member:
                continue
            type_name, name, array_size = member.groups()
            if type_name in ("sampler2D", "samplerCube", "sampler3D",
                             "sampler2DArray", "samplerCubeArray",
                             "sampler2DShadow", "samplerCubeShadow",
                             "sampler2DArrayShadow",
                             "samplerCubeArrayShadow"):
                desc_type = DESC_TYPE_SAMPLER
            else:
                # Plain uniform variables cannot be bound in a descriptor set
                # without a block; skip them rather than emitting bogus metadata.
                continue
            count = resolve_int(array_size, macros) if array_size else 1
            count = max(count, 1)

        _merge_binding(bindings, {
            "name": name,
            "set": set_index,
            "binding": binding_index,
            "descriptor_type": desc_type,
            "stage_flags": stage_flag,
            "descriptor_count": count,
        })

    return bindings


def _parse_std140_block_size(block: str, macros: dict) -> int:
    offset = 0
    max_alignment = 1
    for declaration in block.split(";"):
        declaration = declaration.strip()
        if not declaration:
            continue
        member = re.match(
            r"^(float|int|vec2|vec3|vec4|mat4|ivec4)\s+([A-Za-z_]\w*)\s*"
            r"(?:\[\s*([^\]]+)\s*\])?\s*$",
            declaration,
        )
        if not member:
            raise ValueError(
                f"unsupported push constant member: {declaration!r}")
        type_name, _name, array_size = member.groups()
        alignment, size = STD140_TYPES[type_name]
        max_alignment = max(max_alignment, alignment)
        if array_size:
            count = resolve_int(array_size, macros)
            stride = align_up(size, alignment)
            offset = align_up(offset, alignment)
            offset += stride * max(count, 1)
        else:
            offset = align_up(offset, alignment)
            offset += size
    return align_up(offset, max_alignment)


def extract_push_constants(text: str, stage_flag: int, macros: dict) -> list:
    ranges = []
    for match in re.finditer(
            r"\blayout\s*\(([^)]*)\)\s*(uniform|buffer)\b", text):
        attrs = parse_layout_attrs(match.group(1))
        if "push_constant" not in attrs:
            continue
        declaration, _ = _read_declaration(text, match.end())
        if "{" not in declaration:
            raise ValueError("push constant declaration must be a block")
        brace_start = declaration.index("{")
        brace_end = _matching_brace(declaration, brace_start)
        block = strip_comments(declaration[brace_start + 1:brace_end])
        size = _parse_std140_block_size(block, macros)
        ranges.append({
            "offset": 0,
            "size": size,
            "stage_flags": stage_flag,
        })
    return ranges


def _merge_push_constants(ranges: list) -> list:
    merged = []
    for entry in ranges:
        found = None
        for existing in merged:
            if (existing["offset"] == entry["offset"] and
                    existing["size"] == entry["size"]):
                found = existing
                break
        if found is not None:
            found["stage_flags"] |= entry["stage_flags"]
        else:
            merged.append(dict(entry))
    merged.sort(key=lambda item: (item["offset"], item["size"]))
    return merged


def parse_material_layout(fragment_source: str):
    text = strip_comments(fragment_source)
    match = re.search(
        r"layout\s*\(([^)]*)\)\s*uniform\s+MaterialParams\s*"
        r"\{(.*?)\}\s*[A-Za-z_]\w*\s*;",
        text,
        re.DOTALL,
    )
    if not match:
        return {"paramBlockSize": 0, "params": [], "binding": 0}

    attrs = parse_layout_attrs(match.group(1))
    binding = 20
    if "binding" in attrs:
        binding = int(resolve_int(attrs["binding"], {}))

    block = match.group(2)
    offset = 0
    max_alignment = 1
    params = []
    for declaration in block.split(";"):
        declaration = declaration.strip()
        if not declaration:
            continue
        member = re.match(
            r"^(float|int|vec2|vec3|vec4|mat4)\s+([A-Za-z_]\w*)\s*$",
            declaration,
        )
        if not member:
            raise ValueError(f"unsupported MaterialParams member: {declaration!r}")

        type_name, name = member.groups()
        alignment, size = STD140_TYPES[type_name]
        offset = align_up(offset, alignment)
        params.append(
            {"name": name, "type": type_name, "offset": offset, "size": size}
        )
        offset += size
        max_alignment = max(max_alignment, alignment)

    block_size = align_up(offset, max_alignment)
    return {"paramBlockSize": block_size, "params": params, "binding": binding}


def build_source(template: str, user_source: str) -> str:
    if MARKER not in template:
        raise ValueError(f"template is missing marker {MARKER}")
    return template.replace(MARKER, user_source)


def variant_key(lit: bool, skin: bool, env: bool, vertex_color: bool,
                uv1: bool = False) -> str:
    key = (
        f"lit{int(lit)}_sk{int(skin)}_env{int(env)}"
        f"_vc{int(vertex_color)}"
    )
    if uv1:
        key += "_uv1"
    return key


def sanitize_identifier(text: str) -> str:
    return re.sub(r"[^A-Za-z0-9_]+", "_", text).strip("_") or "material"


def compile_shader(glslc: str, stage: str, source: str, defines, include_dirs,
                   output: Path) -> bool:
    output.parent.mkdir(parents=True, exist_ok=True)
    cmd = [glslc, f"-fshader-stage={stage}"]
    cmd.extend(defines)
    for include_dir in include_dirs:
        cmd.extend(["-I", str(include_dir)])
    cmd.extend(["-o", str(output), "-"])

    result = subprocess.run(
        cmd, input=source, capture_output=True, text=True, timeout=180
    )
    if result.returncode != 0:
        print(f"FAIL: {output.name}")
        if result.stderr.strip():
            print(result.stderr.strip())
        return False
    return True


class StringTable:
    def __init__(self):
        self.data = bytearray()

    def add(self, text: str):
        encoded = text.encode("utf-8")
        offset = len(self.data)
        self.data.extend(encoded)
        return offset, len(encoded)


def load_material_entries(path: Path):
    with path.open("r", encoding="utf-8") as material_file:
        data = json.load(material_file)
    if isinstance(data, dict) and isinstance(data.get("mats"), list):
        return data["mats"]
    if isinstance(data, dict):
        return [data]
    raise ValueError(f"{path}: expected a JSON object")


def prepare_material(entry, path: Path, index: int, shader_root: Path,
                     template_vert: str, template_frag: str):
    if not isinstance(entry, dict):
        raise ValueError(f"{path}: material entry is not an object")

    name = entry.get("name") or path.stem
    if index > 0 and not entry.get("name"):
        name = f"{path.stem}_{index}"
    shader_key = entry.get("shaderKey") or sanitize_identifier(name)
    lit = bool(entry.get("lit", True))

    vertex_path = shader_root / entry["vertexShader"]
    fragment_path = shader_root / entry["fragmentShader"]
    if not vertex_path.is_file():
        raise ValueError(f"vertex shader not found: {vertex_path}")
    if not fragment_path.is_file():
        raise ValueError(f"fragment shader not found: {fragment_path}")

    user_vert = vertex_path.read_text(encoding="utf-8")
    user_frag = fragment_path.read_text(encoding="utf-8")
    layout = parse_material_layout(user_frag)

    vert_source = build_source(template_vert, user_vert)
    frag_source = build_source(template_frag, user_frag)
    digest = hashlib.sha256()
    digest.update(vert_source.encode("utf-8"))
    digest.update(b"\0")
    digest.update(frag_source.encode("utf-8"))
    digest.update(b"\0")
    digest.update(b"1" if lit else b"0")
    source_hash = int.from_bytes(digest.digest()[:8], "little")

    return {
        "entry": dict(entry),
        "name": name,
        "shader_key": shader_key,
        "lit": lit,
        "layout": layout,
        "vert_source": vert_source,
        "frag_source": frag_source,
        "source_hash": source_hash,
    }


def collect_binding_metadata(group, defines, include_dirs):
    """Preprocess a variant and extract binding / push constant metadata."""
    initial_macros = {}
    for define in defines:
        value = define[2:] if define.startswith("-D") else define
        if "=" in value:
            name, macro_value = value.split("=", 1)
            initial_macros[name] = macro_value
        else:
            initial_macros[value] = ""

    vert_macros = dict(initial_macros)
    frag_macros = dict(initial_macros)
    vert_source = preprocess_glsl(
        group["vert_source"], vert_macros, include_dirs)
    frag_source = preprocess_glsl(
        group["frag_source"], frag_macros, include_dirs)

    bindings = []
    for binding in extract_bindings(
            vert_source, STAGE_VERTEX, vert_macros):
        _merge_binding(bindings, binding)
    for binding in extract_bindings(
            frag_source, STAGE_FRAGMENT, frag_macros):
        _merge_binding(bindings, binding)
    bindings.sort(key=lambda item: (
        item["set"], item["binding"], item["name"]))

    push_constants = _merge_push_constants(
        extract_push_constants(vert_source, STAGE_VERTEX, vert_macros) +
        extract_push_constants(frag_source, STAGE_FRAGMENT, frag_macros))

    vert_entry = "main" if re.search(
        r"\bvoid\s+main\s*\(", vert_source) else "main"
    frag_entry = "main" if re.search(
        r"\bvoid\s+main\s*\(", frag_source) else "main"
    return {
        "bindings": bindings,
        "push_constants": push_constants,
        "vert_entry": vert_entry,
        "frag_entry": frag_entry,
    }


def compile_variants(group, glslc, include_dirs, tmp_path):
    lit = group["lit"]
    variants = []
    ok = True
    for uv1 in (False, True):
        for skin in (False, True):
            for vertex_color in (False, True):
                env_values = (False, True) if lit else (False,)
                for env in env_values:
                    key = variant_key(lit, skin, env, vertex_color, uv1)
                    defines = []
                    if lit:
                        defines.extend([
                            "-DLIGHTING",
                            "-DDIRECTIONAL_LIGHT_COUNT=5",
                            "-DPOINT_LIGHT_COUNT=3",
                            "-DSPOT_LIGHT_COUNT=3",
                        ])
                    if env:
                        defines.append("-DENVIRONMENT_LIGHT")
                    if skin:
                        defines.append("-DSKINNING")
                    if vertex_color:
                        defines.append("-DVERTEX_COLOR")
                    if uv1:
                        defines.append("-DMATERIAL_UV1")

                    metadata = collect_binding_metadata(
                        group, defines, include_dirs)

                    vert_output = tmp_path / f"{key}.vert.spv"
                    frag_output = tmp_path / f"{key}.frag.spv"
                    ok = compile_shader(
                        glslc, "vertex", group["vert_source"], defines,
                        include_dirs, vert_output
                    ) and ok
                    ok = compile_shader(
                        glslc, "fragment", group["frag_source"], defines,
                        include_dirs, frag_output
                    ) and ok
                    if not ok:
                        continue

                    variants.append({
                        "key": key,
                        "vert": vert_output.read_bytes(),
                        "frag": frag_output.read_bytes(),
                        "bindings": metadata["bindings"],
                        "push_constants": metadata["push_constants"],
                        "vert_entry": metadata["vert_entry"],
                        "frag_entry": metadata["frag_entry"],
                    })
                if not ok:
                    return None
    return variants


def pack_package(groups, manifest_entries) -> bytes:
    strings = StringTable()
    manifest = json.dumps(
        {"materials": manifest_entries},
        ensure_ascii=False,
        separators=(",", ":"),
    ).encode("utf-8")

    blob = bytearray()
    blob_index = {}

    def add_blob(data: bytes):
        digest = hashlib.sha256(data).digest()
        if digest in blob_index:
            return blob_index[digest]
        offset = len(blob)
        blob.extend(data)
        blob.extend(b"\x00" * ((4 - len(blob) % 4) % 4))
        blob_index[digest] = (offset, len(data))
        return offset, len(data)

    shader_records = []
    for group in groups:
        key_offset, key_length = strings.add(group["shader_key"])
        params = group["layout"].get("params", [])
        param_block_size = group["layout"].get("paramBlockSize", 0)
        param_block_binding = group["layout"].get("binding", 0)
        if param_block_size == 0:
            param_block_binding = 0

        param_entries = []
        for param in params:
            name_offset, name_length = strings.add(param["name"])
            param_entries.append((
                name_offset,
                name_length,
                PARAM_TYPE_ID.get(param.get("type", "float"), 0),
                param["offset"],
                param["size"],
            ))

        variant_entries = []
        for variant in group["variants"]:
            vert_offset, vert_size = add_blob(variant["vert"])
            frag_offset, frag_size = add_blob(variant["frag"])
            v_key_offset, v_key_length = strings.add(variant["key"])

            binding_entries = []
            for binding in variant["bindings"]:
                b_name_offset, b_name_length = strings.add(binding["name"])
                binding_entries.append((
                    b_name_offset,
                    b_name_length,
                    binding["set"],
                    binding["binding"],
                    binding["descriptor_type"],
                    binding["stage_flags"],
                    binding["descriptor_count"],
                ))

            push_entries = []
            for push in variant["push_constants"]:
                push_entries.append((
                    push["offset"],
                    push["size"],
                    push["stage_flags"],
                ))

            variant_entries.append({
                "key_offset": v_key_offset,
                "key_length": v_key_length,
                "vert_offset": vert_offset,
                "vert_size": vert_size,
                "frag_offset": frag_offset,
                "frag_size": frag_size,
                "binding_entries": binding_entries,
                "push_entries": push_entries,
            })

        first_variant = group["variants"][0] if group["variants"] else {}
        vert_entry = first_variant.get("vert_entry", "main")
        frag_entry = first_variant.get("frag_entry", "main")
        vert_entry_offset, vert_entry_length = strings.add(vert_entry)
        frag_entry_offset, frag_entry_length = strings.add(frag_entry)

        shader_records.append({
            "key_offset": key_offset,
            "key_length": key_length,
            "lit": group["lit"],
            "source_hash": group["source_hash"],
            "param_block_size": param_block_size,
            "param_block_binding": param_block_binding,
            "param_entries": param_entries,
            "variant_entries": variant_entries,
            "vert_entry_offset": vert_entry_offset,
            "vert_entry_length": vert_entry_length,
            "frag_entry_offset": frag_entry_offset,
            "frag_entry_length": frag_entry_length,
        })

    manifest_offset = HEADER_SIZE
    shader_table_offset = align_up(manifest_offset + len(manifest), 4)
    shader_table_size = SHADER_ENTRY_SIZE * len(shader_records)

    param_table_offset = shader_table_offset + shader_table_size
    next_offset = param_table_offset
    for record in shader_records:
        record["param_offset"] = next_offset
        next_offset += PARAM_ENTRY_SIZE * len(record["param_entries"])

    binding_table_offset = next_offset
    for record in shader_records:
        for variant in record["variant_entries"]:
            variant["binding_offset"] = next_offset
            variant["binding_count"] = len(variant["binding_entries"])
            next_offset += BINDING_ENTRY_SIZE * len(variant["binding_entries"])

    push_table_offset = next_offset
    for record in shader_records:
        for variant in record["variant_entries"]:
            variant["push_offset"] = next_offset
            variant["push_count"] = len(variant["push_entries"])
            next_offset += PUSH_ENTRY_SIZE * len(variant["push_entries"])

    variant_table_offset = next_offset
    for record in shader_records:
        record["variant_offset"] = next_offset
        next_offset += VARIANT_ENTRY_SIZE * len(record["variant_entries"])

    string_table_offset = next_offset
    blob_offset = align_up(string_table_offset + len(strings.data), 4)

    body = bytearray()
    for record in shader_records:
        for (name_offset, name_length, type_id, offset, size) in \
                record["param_entries"]:
            body.extend(struct.pack(
                "<IHBBII", name_offset, name_length, type_id, 0, offset, size))
    for record in shader_records:
        for variant in record["variant_entries"]:
            for (name_offset, name_length, set_index, binding_index,
                 desc_type, stage_flags, desc_count) in \
                    variant["binding_entries"]:
                body.extend(BINDING_STRUCT.pack(
                    name_offset, name_length, set_index, binding_index,
                    desc_type, stage_flags, 0, desc_count, 0))
    for record in shader_records:
        for variant in record["variant_entries"]:
            for (offset, size, stage_flags) in variant["push_entries"]:
                body.extend(PUSH_STRUCT.pack(offset, size, stage_flags))
    for record in shader_records:
        for variant in record["variant_entries"]:
            body.extend(VARIANT_STRUCT.pack(
                variant["key_offset"],
                variant["key_length"],
                0,
                variant["vert_offset"],
                variant["vert_size"],
                variant["frag_offset"],
                variant["frag_size"],
                variant["binding_offset"],
                variant["binding_count"],
                variant["push_offset"],
                variant["push_count"],
            ))
    body.extend(strings.data)

    shader_table = bytearray()
    for record in shader_records:
        flags = 0
        if record["lit"]:
            flags |= FLAG_LIT | FLAG_HAS_ENV
        flags |= FLAG_VERTEX_STAGE | FLAG_FRAGMENT_STAGE
        shader_table.extend(SHADER_STRUCT.pack(
            record["key_offset"],
            record["key_length"],
            flags,
            len(record["param_entries"]),
            record["param_block_size"],
            len(record["variant_entries"]),
            record["param_offset"],
            record["variant_offset"],
            record["source_hash"],
            record["vert_entry_offset"],
            record["vert_entry_length"],
            record["frag_entry_offset"],
            record["frag_entry_length"],
            record["param_block_binding"],
        ))

    full_body = bytearray(
        manifest
        + b"\x00" * (shader_table_offset - (manifest_offset + len(manifest)))
        + shader_table
    ) + body
    full_body.extend(
        b"\x00" * (blob_offset - (string_table_offset + len(strings.data))))
    full_body.extend(blob)

    checksum = zlib.crc32(bytes(full_body)) & 0xFFFFFFFF
    header = HEADER_STRUCT.pack(
        MAGIC,
        FORMAT_VERSION,
        HEADER_SIZE,
        HEADER_FLAG_BINDING_METADATA,
        len(manifest_entries),
        manifest_offset,
        len(manifest),
        len(shader_records),
        shader_table_offset,
        string_table_offset,
        len(strings.data),
        blob_offset,
        len(blob),
        checksum,
        0,
        0,
        0,
    )
    assert len(header) == HEADER_SIZE
    return bytes(header) + bytes(full_body)


def compile_package(material_paths, shader_root: Path, output_path: Path,
                    glslc: str, template_vert: str, template_frag: str) -> bool:
    include_dirs = [shader_root / "material", shader_root]

    materials = []
    for material_path in material_paths:
        try:
            entries = load_material_entries(material_path)
        except (OSError, ValueError, json.JSONDecodeError) as error:
            print(f"ERROR: {material_path}: {error}")
            return False
        for index, entry in enumerate(entries):
            try:
                materials.append(prepare_material(
                    entry, material_path, index, shader_root,
                    template_vert, template_frag))
            except (KeyError, OSError, ValueError) as error:
                print(f"ERROR: {material_path}: {error}")
                return False

    groups_by_hash = {}
    for material in materials:
        group = groups_by_hash.get(material["source_hash"])
        if group is None:
            group = {
                "source_hash": material["source_hash"],
                "lit": material["lit"],
                "vert_source": material["vert_source"],
                "frag_source": material["frag_source"],
                "layout": material["layout"],
                "shader_key": material["shader_key"],
                "aliases": set(),
                "variants": None,
            }
            groups_by_hash[material["source_hash"]] = group
        group["aliases"].add(material["shader_key"])
        if material["shader_key"] < group["shader_key"]:
            group["shader_key"] = material["shader_key"]

    groups = [groups_by_hash[key] for key in sorted(groups_by_hash)]

    with tempfile.TemporaryDirectory(prefix="zmat_") as tmp_dir:
        tmp_path = Path(tmp_dir)
        for group in groups:
            try:
                variants = compile_variants(group, glslc, include_dirs, tmp_path)
            except ValueError as error:
                print(f"ERROR: binding metadata extraction failed: {error}")
                return False
            if variants is None:
                return False
            group["variants"] = variants

    manifest_entries = []
    for material in materials:
        entry = material["entry"]
        entry["name"] = material["name"]
        entry["shaderKey"] = material["shader_key"]
        entry["lit"] = material["lit"]
        entry.pop("compiledShaderDir", None)
        entry.pop("shaderPackage", None)
        if "shaderMode" not in entry:
            entry["shaderMode"] = "custom"
        manifest_entries.append(entry)

    # Materials grouped by source must use the canonical shader key.
    canonical_by_hash = {group["source_hash"]: group["shader_key"] for group in groups}
    for entry, material in zip(manifest_entries, materials):
        entry["shaderKey"] = canonical_by_hash[material["source_hash"]]

    try:
        data = pack_package(groups, manifest_entries)
    except (ValueError, struct.error) as error:
        print(f"ERROR: failed to pack package: {error}")
        return False

    output_path.parent.mkdir(parents=True, exist_ok=True)
    with output_path.open("wb") as package_file:
        package_file.write(data)

    binding_count = sum(
        len(variant["bindings"])
        for group in groups for variant in group["variants"])
    print(
        f"OK: {output_path} ({len(manifest_entries)} materials, "
        f"{len(groups)} shaders, {sum(len(g['variants']) for g in groups)} variants, "
        f"{binding_count} binding records, {len(data)} bytes)"
    )
    return True


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Compile material shaders into a single .zmat package."
    )
    parser.add_argument("materials", type=Path, nargs="+",
                        help="Material .mat files")
    parser.add_argument("--shader-root", type=Path, required=True,
                        help="Shader root containing material/ and materials/")
    parser.add_argument("--output", type=Path, required=True,
                        help="Output .zmat package path")
    parser.add_argument("--glslc", default=None,
                        help="glslc path (default: auto-detect)")
    parser.add_argument("--stamp", type=Path, default=None,
                        help="Optional stamp file touched on success")
    args = parser.parse_args()

    try:
        glslc = args.glslc or find_glslc()
    except FileNotFoundError as error:
        print(f"ERROR: {error}")
        return 1

    template_dir = args.shader_root / "material"
    template_vert = (template_dir / "material.vert").read_text(encoding="utf-8")
    template_frag = (template_dir / "material.frag").read_text(encoding="utf-8")

    ok = compile_package(
        sorted(path.resolve() for path in args.materials),
        args.shader_root.resolve(),
        args.output.resolve(),
        glslc,
        template_vert,
        template_frag,
    )

    if ok and args.stamp:
        args.stamp.parent.mkdir(parents=True, exist_ok=True)
        args.stamp.touch()

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
