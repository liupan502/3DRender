#!/usr/bin/env python3
"""Offline material package compiler.

Combines the engine material shader templates with every material's vertex and
fragment hook source, compiles the fixed variant matrix with glslc, and packs
the material manifest, parameter layouts and every SPIR-V variant into a
single .zmat package.

Package layout (little-endian), matching MaterialPackage in the engine:

    header        (64 bytes)
    manifest      (UTF-8 JSON)
    shader table  (48 bytes * shader_count)
    param table   (16 bytes * param_count, all shaders)
    variant table (32 bytes * variant_count, all shaders)
    string table  (UTF-8 names / keys)
    blob data     (all SPIR-V blobs, each padded to 4 bytes)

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
FORMAT_VERSION = 1
HEADER_SIZE = 64
SHADER_ENTRY_SIZE = 48
PARAM_ENTRY_SIZE = 16
VARIANT_ENTRY_SIZE = 32
FLAG_LIT = 1 << 0
FLAG_HAS_ENV = 1 << 1

STD140_TYPES = {
    "float": (4, 4),
    "int": (4, 4),
    "vec2": (8, 8),
    "vec3": (16, 12),
    "vec4": (16, 16),
    "mat4": (16, 64),
}

PARAM_TYPE_ID = {
    "float": 0,
    "int": 1,
    "vec2": 2,
    "vec3": 3,
    "vec4": 4,
    "mat4": 5,
}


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


def parse_material_layout(fragment_source: str):
    match = re.search(
        r"layout\s*\(\s*binding\s*=\s*20\b[^)]*\)\s*uniform\s+MaterialParams\s*"
        r"\{(.*?)\}\s*[A-Za-z_]\w*\s*;",
        fragment_source,
        re.DOTALL,
    )
    if not match:
        return {"paramBlockSize": 0, "params": []}

    block = match.group(1)
    block = re.sub(r"/\*.*?\*/", "", block, flags=re.DOTALL)
    block = re.sub(r"//.*", "", block)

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
    return {"paramBlockSize": block_size, "params": params}


def build_source(template: str, user_source: str) -> str:
    if MARKER not in template:
        raise ValueError(f"template is missing marker {MARKER}")
    return template.replace(MARKER, user_source)


def variant_key(lit: bool, skin: bool, env: bool, vertex_color: bool) -> str:
    return (
        f"lit{int(lit)}_sk{int(skin)}_env{int(env)}"
        f"_vc{int(vertex_color)}"
    )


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


def compile_variants(group, glslc, include_dirs, tmp_path):
    lit = group["lit"]
    variants = []
    ok = True
    for skin in (False, True):
        for vertex_color in (False, True):
            env_values = (False, True) if lit else (False,)
            for env in env_values:
                key = variant_key(lit, skin, env, vertex_color)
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
            variant_entries.append((
                v_key_offset,
                v_key_length,
                vert_offset,
                vert_size,
                frag_offset,
                frag_size,
            ))

        shader_records.append({
            "key_offset": key_offset,
            "key_length": key_length,
            "lit": group["lit"],
            "source_hash": group["source_hash"],
            "param_block_size": param_block_size,
            "param_entries": param_entries,
            "variant_entries": variant_entries,
        })

    manifest_offset = HEADER_SIZE
    shader_table_offset = align_up(manifest_offset + len(manifest), 4)
    shader_table_size = SHADER_ENTRY_SIZE * len(shader_records)

    param_table_offset = shader_table_offset + shader_table_size
    next_offset = param_table_offset
    for record in shader_records:
        record["param_offset"] = next_offset
        next_offset += PARAM_ENTRY_SIZE * len(record["param_entries"])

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
        for (v_key_offset, v_key_length, vert_offset, vert_size,
             frag_offset, frag_size) in record["variant_entries"]:
            body.extend(struct.pack(
                "<IHHIIIIII", v_key_offset, v_key_length, 0,
                vert_offset, vert_size, frag_offset, frag_size, 0, 0))
    body.extend(strings.data)

    # Build the shader table now that all offsets are known.
    shader_table = bytearray()
    for record in shader_records:
        flags = 0
        if record["lit"]:
            flags |= FLAG_LIT | FLAG_HAS_ENV
        shader_table.extend(struct.pack(
            "<IHHIIIIIQ12s",
            record["key_offset"],
            record["key_length"],
            flags,
            len(record["param_entries"]),
            record["param_block_size"],
            len(record["variant_entries"]),
            record["param_offset"],
            record["variant_offset"],
            record["source_hash"],
            b"",
        ))

    # Layout: header, manifest, shader table, param table, variant table,
    # string table, padding, blob.
    header_size = HEADER_SIZE
    body = bytearray(
        manifest
        + b"\x00" * (shader_table_offset - (manifest_offset + len(manifest)))
        + shader_table
    ) + body
    body.extend(b"\x00" * (blob_offset - (string_table_offset + len(strings.data))))
    body.extend(blob)

    checksum = zlib.crc32(bytes(body)) & 0xFFFFFFFF
    header = struct.pack(
        "<4sHH" + "I" * 14,
        MAGIC,
        FORMAT_VERSION,
        header_size,
        0,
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
    return bytes(header) + bytes(body)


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
            variants = compile_variants(group, glslc, include_dirs, tmp_path)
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

    print(
        f"OK: {output_path} ({len(manifest_entries)} materials, "
        f"{len(groups)} shaders, {sum(len(g['variants']) for g in groups)} variants, "
        f"{len(data)} bytes)"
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