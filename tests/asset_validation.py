#!/usr/bin/env python3
"""Validate material assets and the shader variants they require.

This check intentionally operates on the current on-disk material format. It is
meant to be extended alongside the .mat format migration.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path


def variant_key(lit: bool, skin: bool, env: bool, vertex_color: bool) -> str:
    d, p, s = (5, 3, 3) if lit else (0, 0, 0)
    return (
        f"d{d}_p{p}_s{s}_sk{int(skin)}_env{int(env)}"
        f"_vc{int(vertex_color)}"
    )


def is_custom_material(mat: dict) -> bool:
    return (
        mat.get("shaderMode") == "custom"
        or bool(mat.get("vertexShader"))
        or bool(mat.get("fragmentShader"))
    )


def validate_custom_material(path: Path, shader_root: Path, errors: list[str]) -> None:
    with path.open("r", encoding="utf-8") as material_file:
        material = json.load(material_file)

    shader_key = material.get("shaderKey") or path.stem
    compiled_dir = material.get("compiledShaderDir") or f"shaders/spv/material/{shader_key}"
    compiled_path = shader_root / compiled_dir

    layout_path = compiled_path / "layout.json"
    if not layout_path.is_file():
        errors.append(f"{path}: missing {layout_path}")

    lit = bool(material.get("lit", True))
    env_enabled = bool(material.get("isEnvironmentEnabled", False))
    env_values = (False, True) if lit and env_enabled else (False,)

    for skin in (False, True):
        for vertex_color in (False, True):
            for env in env_values:
                key = variant_key(lit, skin, env, vertex_color)
                for stage in ("vert", "frag"):
                    spv = compiled_path / f"{shader_key}.{stage}.{key}.spv"
                    if not spv.is_file():
                        errors.append(f"{path}: missing shader variant {spv}")


def validate_builtin_base_shaders(shader_root: Path, errors: list[str]) -> None:
    required = (
        "shaders/spv/textured.vert.d0_p0_s0_sk0_env0_vc0.spv",
        "shaders/spv/textured.frag.d0_p0_s0_sk0_env0_vc0.spv",
        "shaders/spv/quad.vert.spv",
        "shaders/spv/quad.frag.spv",
        "shaders/spv/bloom_downsample.frag.spv",
        "shaders/spv/bloom_upsample.frag.spv",
        "shaders/spv/color_grading.frag.spv",
    )
    for relative in required:
        path = shader_root / relative
        if not path.is_file():
            errors.append(f"missing base shader: {path}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo-root", type=Path, required=True)
    args = parser.parse_args()

    repo_root = args.repo_root.resolve()
    shader_root = repo_root / 'code'
    errors: list[str] = []
    material_paths = sorted(
        list((repo_root / "code" / "shaders" / "materials").glob("*.mat"))
        + list((repo_root / "project" / "editor" / "assets").rglob("*.mat"))
    )

    if not material_paths:
        errors.append("no .mat files found")

    custom_count = 0
    builtin_count = 0
    for path in material_paths:
        try:
            with path.open("r", encoding="utf-8") as material_file:
                material = json.load(material_file)
        except (OSError, json.JSONDecodeError) as error:
            errors.append(f"{path}: {error}")
            continue

        if is_custom_material(material):
            custom_count += 1
            validate_custom_material(path, shader_root, errors)
        else:
            builtin_count += 1

    validate_builtin_base_shaders(shader_root, errors)

    print(f"materials: {len(material_paths)} total, {custom_count} custom, {builtin_count} builtin")
    if errors:
        for error in errors:
            print(f"ERROR: {error}", file=sys.stderr)
        return 1

    print("asset validation passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())