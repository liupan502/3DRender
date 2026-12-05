#!/usr/bin/env python3
"""Convert legacy material files into per-material .mat sources.

Material sources are compiler input: tools/compile_material.py packs every
material definition and its compiled shaders into a single .zmat package.
Legacy files use a "mats" array that stores every material of a model in one
file; this tool can split those entries into <model>/materials/<name>.mat
while preserving all existing material fields.
"""

import argparse
import json
import re
import sys
from pathlib import Path

INVALID_FILENAME = re.compile(r'[<>:"/\\|?*\x00-\x1f]')


def sanitize_filename(name: str) -> str:
    name = INVALID_FILENAME.sub("_", name).strip().strip(".")
    return name or "material"


def load_entries(path: Path):
    with path.open("r", encoding="utf-8") as material_file:
        data = json.load(material_file)

    if isinstance(data, dict) and isinstance(data.get("mats"), list):
        return data["mats"], "legacy"
    if isinstance(data, dict):
        return [data], "single"
    raise ValueError(f"{path}: expected a JSON object")


def normalize_entry(entry, source: Path, default_name=None):
    if not isinstance(entry, dict):
        raise ValueError(f"{source}: material entry is not an object")

    name = entry.get("name") or default_name
    if not name:
        raise ValueError(f"{source}: material entry is missing 'name'")

    material = dict(entry)
    material["name"] = name
    has_custom_shader = (
        material.get("shaderMode") == "custom"
        or bool(material.get("vertexShader"))
        or bool(material.get("fragmentShader"))
    )

    if has_custom_shader:
        material["shaderMode"] = "custom"
        shader_key = material.get("shaderKey") or sanitize_filename(name)
        material["shaderKey"] = shader_key
        material.pop("compiledShaderDir", None)
        if not material.get("shaderPackage"):
            material["shaderPackage"] = "shaders/spv/material/materials.zmat"
        for key in ("vertexShader", "fragmentShader"):
            if not material.get(key):
                print(
                    f"WARNING: {source}: custom material '{name}' has no '{key}'",
                    file=sys.stderr,
                )
    else:
        # Engine built-in material: it is a custom material authored by the
        # engine, so point it at the built-in hook sources.
        lit = bool(material.get("lit", True))
        material["shaderMode"] = "custom"
        material["lit"] = lit
        material["vertexShader"] = "materials/builtin.vert"
        material["fragmentShader"] = "materials/builtin.frag"
        material["shaderKey"] = "builtin_lit" if lit else "builtin_unlit"
        material["shaderPackage"] = "shaders/spv/material/materials.zmat"

    return material


def load_gltf_nodes(gltf_path: Path):
    with gltf_path.open("r", encoding="utf-8") as gltf_file:
        gltf = json.load(gltf_file)
    return {node.get("name", "") for node in gltf.get("nodes", [])}


def write_material(output_dir: Path, material, force: bool, dry_run: bool):
    name = material["name"]
    output_path = output_dir / f"{sanitize_filename(name)}.mat"
    if output_path.exists() and not force:
        print(f"SKIP: {output_path} already exists (use --force)")
        return False, output_path

    content = json.dumps(material, indent=4, ensure_ascii=False) + "\n"
    if dry_run:
        print(f"DRY-RUN: {output_path}")
        return True, output_path

    output_dir.mkdir(parents=True, exist_ok=True)
    output_path.write_text(content, encoding="utf-8")
    print(f"WROTE: {output_path}")
    return True, output_path


def convert_file(material_path: Path, output_dir, gltf_nodes, force, dry_run):
    entries, source_format = load_entries(material_path)
    target_dir = output_dir if output_dir else material_path.parent / "materials"

    default_name = material_path.stem if source_format == "single" else None
    seen = set()
    written = 0
    for entry in entries:
        material = normalize_entry(entry, material_path, default_name)
        name = material["name"]
        if name in seen:
            raise ValueError(f"{material_path}: duplicate material name '{name}'")
        seen.add(name)

        if gltf_nodes is not None and name not in gltf_nodes:
            print(
                f"WARNING: {material_path}: material '{name}' has no matching glTF node",
                file=sys.stderr,
            )

        write_material(target_dir, material, force, dry_run)
        written += 1

    print(
        f"{material_path}: {source_format} input, {written} material(s), "
        f"output {target_dir}"
    )
    return True


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Split legacy material files into single-material .mat files."
    )
    parser.add_argument("materials", type=Path, nargs="+",
                        help="Legacy or single .mat files")
    parser.add_argument("--output-dir", type=Path, default=None,
                        help="Output directory (default: <input-dir>/materials)")
    parser.add_argument("--gltf", type=Path, default=None,
                        help="Optional glTF file used to validate node names")
    parser.add_argument("--force", action="store_true",
                        help="Overwrite existing output files")
    parser.add_argument("--dry-run", action="store_true",
                        help="Print output paths without writing files")
    args = parser.parse_args()

    gltf_nodes = load_gltf_nodes(args.gltf) if args.gltf else None

    ok = True
    for material_path in args.materials:
        try:
            convert_file(
                material_path.resolve(),
                args.output_dir.resolve() if args.output_dir else None,
                gltf_nodes,
                args.force,
                args.dry_run,
            )
        except (OSError, ValueError, json.JSONDecodeError) as error:
            print(f"ERROR: {error}", file=sys.stderr)
            ok = False

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
