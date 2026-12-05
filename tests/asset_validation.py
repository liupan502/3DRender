#!/usr/bin/env python3
"""Validate material sources and the compiled .zmat package they produce.

A .zmat package contains a material manifest plus every compiled shader entry
referenced by that manifest. This check parses the package directly and
verifies that every material has its required shader variants.
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

ZMAT_MAGIC = b"ZMAT"
ZMAT_VERSION = 1
ZMAT_HEADER = struct.Struct("<4sHH" + "I" * 14)
ZMAT_SHADER = struct.Struct("<IHHIIIIIQ12s")
ZMAT_PARAM = struct.Struct("<IHBBII")
ZMAT_VARIANT = struct.Struct("<IHHIIIIII")

FLAG_LIT = 1 << 0


def expected_variants(lit: bool) -> set[str]:
    env_values = (False, True) if lit else (False,)
    variants = set()
    for skin in (False, True):
        for vertex_color in (False, True):
            for env in env_values:
                variants.add(
                    f"lit{int(lit)}_sk{int(skin)}_env{int(env)}"
                    f"_vc{int(vertex_color)}"
                )
    return variants


def read_package(path: Path) -> dict:
    data = path.read_bytes()
    if len(data) < ZMAT_HEADER.size:
        raise ValueError("file is smaller than the .zmat header")

    (magic, version, header_size, flags, material_count, manifest_offset,
     manifest_size, shader_count, shader_table_offset, string_offset,
     string_size, blob_offset, blob_size, _crc, _r0, _r1, _r2) = \
        ZMAT_HEADER.unpack_from(data, 0)

    if magic != ZMAT_MAGIC:
        raise ValueError(f"bad magic {magic!r}")
    if version != ZMAT_VERSION:
        raise ValueError(f"unsupported version {version}")
    if header_size < ZMAT_HEADER.size:
        raise ValueError("invalid header size")
    if manifest_offset < header_size or \
            manifest_offset + manifest_size > len(data):
        raise ValueError("manifest out of bounds")
    if shader_table_offset + shader_count * ZMAT_SHADER.size > len(data):
        raise ValueError("shader table out of bounds")
    if string_offset + string_size > len(data):
        raise ValueError("string table out of bounds")
    if blob_offset + blob_size > len(data):
        raise ValueError("blob out of bounds")

    manifest = json.loads(
        data[manifest_offset:manifest_offset + manifest_size].decode("utf-8"))
    if not isinstance(manifest, dict) or not isinstance(
            manifest.get("materials"), list):
        raise ValueError("manifest has no materials array")
    if len(manifest["materials"]) != material_count:
        raise ValueError("manifest material count mismatch")

    strings = data[string_offset:string_offset + string_size]

    def read_string(offset: int, length: int) -> str:
        chunk = strings[offset:offset + length]
        if len(chunk) != length:
            raise ValueError("string out of bounds")
        return chunk.decode("utf-8")

    shaders = {}
    for i in range(shader_count):
        (key_offset, key_length, entry_flags, param_count, param_block_size,
         variant_count, param_offset, variant_offset, source_hash,
         _reserved) = ZMAT_SHADER.unpack_from(
            data, shader_table_offset + i * ZMAT_SHADER.size)

        if param_offset + param_count * ZMAT_PARAM.size > len(data):
            raise ValueError("parameter table out of bounds")
        if variant_offset + variant_count * ZMAT_VARIANT.size > len(data):
            raise ValueError("variant table out of bounds")

        key = read_string(key_offset, key_length)
        if key in shaders:
            raise ValueError(f"duplicate shader key {key}")

        params = []
        for p in range(param_count):
            (name_offset, name_length, type_id, _res, offset, size) = \
                ZMAT_PARAM.unpack_from(data, param_offset + p * ZMAT_PARAM.size)
            params.append({
                "name": read_string(name_offset, name_length),
                "type": type_id,
                "offset": offset,
                "size": size,
            })

        variants = set()
        for v in range(variant_count):
            (v_key_offset, v_key_length, _res, vert_offset, vert_size,
             frag_offset, frag_size, _f0, _f1) = ZMAT_VARIANT.unpack_from(
                data, variant_offset + v * ZMAT_VARIANT.size)
            if vert_offset + vert_size > blob_size:
                raise ValueError("vertex blob out of bounds")
            if frag_offset + frag_size > blob_size:
                raise ValueError("fragment blob out of bounds")
            variants.add(read_string(v_key_offset, v_key_length))

        shaders[key] = {
            "lit": bool(entry_flags & FLAG_LIT),
            "param_block_size": param_block_size,
            "params": params,
            "variants": variants,
            "source_hash": source_hash,
        }

    return {
        "flags": flags,
        "materials": manifest["materials"],
        "shaders": shaders,
    }


def load_material_entries(path: Path):
    with path.open("r", encoding="utf-8") as material_file:
        data = json.load(material_file)
    if isinstance(data, dict) and isinstance(data.get("mats"), list):
        return data["mats"]
    if isinstance(data, dict):
        return [data]
    raise ValueError(f"{path}: expected a JSON object")


def validate_package(package_path: Path, material_dir: Path,
                     shader_root: Path, errors: list[str]) -> None:
    if not package_path.is_file():
        errors.append(f"missing compiled package: {package_path}")
        return

    try:
        package = read_package(package_path)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        errors.append(f"{package_path}: {error}")
        return

    manifest_by_name = {}
    for entry in package["materials"]:
        name = entry.get("name", "")
        if not name:
            errors.append(f"{package_path}: material with empty name")
            continue
        if name in manifest_by_name:
            errors.append(f"{package_path}: duplicate material name {name}")
        manifest_by_name[name] = entry

    source_materials = []
    for material_path in sorted(material_dir.glob("*.mat")):
        try:
            entries = load_material_entries(material_path)
        except (OSError, ValueError, json.JSONDecodeError) as error:
            errors.append(f"{material_path}: {error}")
            continue
        for entry in entries:
            source_materials.append((material_path, entry))

    for material_path, entry in source_materials:
        name = entry.get("name") or material_path.stem
        if name not in manifest_by_name:
            errors.append(f"{material_path}: material {name} missing from package")
            continue
        manifest_entry = manifest_by_name[name]
        shader_key = manifest_entry.get("shaderKey", "")
        if shader_key not in package["shaders"]:
            errors.append(
                f"{package_path}: material {name} references missing shader "
                f"{shader_key}")
            continue
        shader = package["shaders"][shader_key]
        if shader["lit"] != bool(manifest_entry.get("lit", True)):
            errors.append(
                f"{package_path}: material {name} lit flag does not match shader")
        required = expected_variants(shader["lit"])
        missing = sorted(required - shader["variants"])
        if missing:
            errors.append(
                f"{package_path}: shader {shader_key} missing variants {missing}")

        for field in ("vertexShader", "fragmentShader"):
            source = entry.get(field)
            if source and not (shader_root / source).is_file():
                errors.append(f"{material_path}: missing {field} {source}")


def validate_engine_builtin_shaders(repo_root: Path,
                                    errors: list[str]) -> None:
    shader_root = repo_root / "code"
    required = (
        "shaders/spv/quad.vert.spv",
        "shaders/spv/quad.frag.spv",
        "shaders/spv/bloom_downsample.frag.spv",
        "shaders/spv/bloom_upsample.frag.spv",
        "shaders/spv/color_grading.frag.spv",
        "shaders/spv/material/materials.zmat",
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
    errors: list[str] = []

    code_dir = repo_root / "code"
    validate_package(
        code_dir / "shaders/spv/material/materials.zmat",
        code_dir / "shaders/materials",
        code_dir / "shaders",
        errors,
    )

    fixtures_dir = repo_root / "tests/fixtures"
    validate_package(
        fixtures_dir / "shaders/spv/material/materials.zmat",
        fixtures_dir / "materials",
        code_dir / "shaders",
        errors,
    )

    validate_engine_builtin_shaders(repo_root, errors)

    if errors:
        for error in errors:
            print(f"ERROR: {error}", file=sys.stderr)
        return 1

    print("asset validation passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())