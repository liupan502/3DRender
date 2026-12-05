#!/usr/bin/env python3
"""
Offline custom-material compiler.

Combines the engine material shader templates with a material's vertex and
fragment hook source, compiles the fixed variant matrix with glslc, and emits
layout.json describing the std140 MaterialParams block.

Usage:
    python tools/compile_material.py --shader-root code/shaders \
        --output-root code code/shaders/materials/*.mat
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

MARKER = "//__MATERIAL_USER_SOURCE__"

STD140_TYPES = {
    "float": (4, 4),
    "int": (4, 4),
    "vec2": (8, 8),
    "vec3": (16, 12),
    "vec4": (16, 16),
    "mat4": (16, 64),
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
    d, p, s = (5, 3, 3) if lit else (0, 0, 0)
    return (
        f"d{d}_p{p}_s{s}_sk{int(skin)}_env{int(env)}"
        f"_vc{int(vertex_color)}"
    )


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


def compile_material(material_path: Path, shader_root: Path, output_root: Path,
                     glslc: str, template_vert: str, template_frag: str) -> bool:
    with material_path.open("r", encoding="utf-8") as material_file:
        material = json.load(material_file)

    if material.get("shaderMode") != "custom":
        return True

    shader_key = material.get("shaderKey") or material_path.stem
    lit = bool(material.get("lit", True))
    env_enabled = bool(material.get("isEnvironmentEnabled", False))

    vertex_path = shader_root / material["vertexShader"]
    fragment_path = shader_root / material["fragmentShader"]
    if not vertex_path.is_file():
        print(f"ERROR: vertex shader not found: {vertex_path}")
        return False
    if not fragment_path.is_file():
        print(f"ERROR: fragment shader not found: {fragment_path}")
        return False

    user_vert = vertex_path.read_text(encoding="utf-8")
    user_frag = fragment_path.read_text(encoding="utf-8")

    try:
        layout = parse_material_layout(user_frag)
    except ValueError as error:
        print(f"ERROR: {material_path}: {error}")
        return False

    vert_source = build_source(template_vert, user_vert)
    frag_source = build_source(template_frag, user_frag)

    shader_dir = Path(material.get("compiledShaderDir") or
                      f"shaders/spv/material/{shader_key}")
    output_dir = output_root / shader_dir
    output_dir.mkdir(parents=True, exist_ok=True)

    with (output_dir / "layout.json").open("w", encoding="utf-8") as layout_file:
        json.dump(layout, layout_file, indent=2)
        layout_file.write("\n")

    include_dirs = [shader_root / "material", shader_root]
    ok = True
    for skin in (False, True):
        for vertex_color in (False, True):
            env_values = (False, True) if lit and env_enabled else (False,)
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

                vert_output = output_dir / f"{shader_key}.vert.{key}.spv"
                frag_output = output_dir / f"{shader_key}.frag.{key}.spv"
                ok = compile_shader(
                    glslc, "vertex", vert_source, defines, include_dirs,
                    vert_output
                ) and ok
                ok = compile_shader(
                    glslc, "fragment", frag_source, defines, include_dirs,
                    frag_output
                ) and ok

    return ok


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Compile custom material shaders to SPIR-V."
    )
    parser.add_argument("materials", type=Path, nargs="+",
                        help="Material .mat files")
    parser.add_argument("--shader-root", type=Path, required=True,
                        help="Shader root containing material/ and materials/")
    parser.add_argument("--output-root", type=Path, required=True,
                        help="Root used to resolve compiledShaderDir")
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

    ok = True
    for material_path in args.materials:
        if not compile_material(
            material_path.resolve(), args.shader_root.resolve(),
            args.output_root.resolve(), glslc, template_vert, template_frag
        ):
            ok = False

    if ok and args.stamp:
        args.stamp.parent.mkdir(parents=True, exist_ok=True)
        args.stamp.touch()

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
