#!/usr/bin/env python3
"""Generate deterministic, offline IBL assets for the demo environment profiles.

The generator is stdlib-only (no PIL/numpy, no network access) and produces:

  code/shaders/environment/dfg.png
  code/shaders/environment/<profile>/prefiltered_{0..4}.png   (indoor/city/portrait)
  code/shaders/environment/profiles.json

Engine conventions implemented here
-----------------------------------

Cube maps
    EnvironmentLight loads the prefiltered images through
    SingleLayerTexture(vector<string>, TextureCube). RenderResourceRegistry
    uploads each 4x3 cross face using get_cube_face_offset(), which places the
    Vulkan cube array layers (layer order +X, -X, +Y, -Y, +Z, -Z) as:

        layer 0 (+X) -> row 1, col 2
        layer 1 (-X) -> row 1, col 0
        layer 2 (+Y) -> row 0, col 1
        layer 3 (-Y) -> row 2, col 1
        layer 4 (+Z) -> row 1, col 1
        layer 5 (-Z) -> row 1, col 3

    Note: get_cube_face_offset()'s inline comments label case 4 as z- and
    case 5 as z+, but it uploads `case` directly as the Vulkan array layer,
    and Vulkan layer 4 is +Z / layer 5 is -Z. That discrepancy was verified
    on the GPU by rendering a mirror rect facing +Z (see the local harness).

    Rows are copied top-to-bottom with no vertical flip (stb_image default),
    and Vulkan cubemap sampling treats image row 0 as t = 0 (top). The face
    lookup below follows the Vulkan cube-map face selection table (same as
    OpenGL's, with t=0 at the top row):

        +X: ( 1, -tc, -sc)      -X: (-1, -tc,  sc)
        +Y: ( sc,  1,  tc)      -Y: ( sc, -1, -tc)
        +Z: ( sc, -tc,  1)      -Z: (-sc, -tc, -1)

    where sc = 2*u - 1, tc = 2*v - 1 for texel centers (u,v) in [0,1].

Color encoding
    Textures are created as R8G8B8A8_SRGB, so PNG values are sRGB-encoded
    linear radiance. The generator quantizes with the exact sRGB transfer
    function (12.92*x below 0.0031308, otherwise 1.055*x^(1/2.4)-0.055).

DFG LUT
    light_indirect.frag samples dfg at vec2(nov*0.99, roughness) and computes
        e = mix(dfg.xxx, dfg.yyy, f0) = (1 - f0) * R + f0 * G.
    We store the split-sum GGX result (f0 * A + B) as
        R = B            (bias)
        G = A + B        (scale + bias)
        B = 0
    so mix(B, A+B, f0) == f0 * A + B for each channel. DFG pixels:
    column -> NoV, row -> roughness (row 0 is the top of the PNG, v = 0 in
    Vulkan, i.e. roughness 0). Values are clamped to [0,1] and sRGB-encoded.

Spherical harmonics
    light_indirect.frag evaluates the 9 vec4 sh_params as
        F(u) = c0 + c1*u.y + c2*u.z + c3*u.x + c4*u.y*u.x + c5*u.y*u.z
             + c6*(3*u.z*u.z - 1) + c7*u.z*u.x + c8*(u.x*u.x - u.y*u.y)
    at u = -n and treats the result as irradiance E(n). EnvironmentLight's
    set_params() multiplies each input triple by A[i] (the constants in
    light.cpp), so the manifest stores raw (pre-A) coefficients.

    Take the orthonormal basis phi_i(u) = A[i] * B_i(u). In that basis the
    clamped-cosine irradiance convolution is diagonal by l-band with factors
    kappa_0 = pi, kappa_1 = 2*pi/3, kappa_2 = pi/4. Because the shader
    evaluates the polynomial at u = -n, odd-degree terms (l = 1) pick up an
    extra minus sign. Therefore

        raw_i = s_i * kappa_l * integral_{S^2} L(w) * phi_i(w) dw

    where s_i = -1 for l = 1 and +1 for l = 0, 2. Substituting u = -n into
    the shader polynomial then reconstructs E(n) exactly (up to projection
    error). For a uniform environment L = C the only non-zero input is
    raw[0] = 2 * pi^(3/2) * C, which reconstructs E(n) = pi * C for all n.
    The generator validates this numerically before writing any assets.

Environment coordinates are right-handed with +Y up and +Z front (the demo's
default camera sits around yaw 35 deg, on the +X/+Z side, so the key lights
are placed upper-left on the camera-facing hemisphere).
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import sys
import time
import zlib
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUTPUT_DIR = REPO_ROOT / "code" / "shaders" / "environment"

FACE_SIZES = (64, 32, 16, 8, 4)
DFG_SIZE = 64
MIP_LEVELS = 5

# The shader maps lod = 4 * roughness * (2 - roughness). Invert it so mip k
# represents the roughness the shader will associate with that lod.
def lod_to_roughness(lod: float) -> float:
    value = 1.0 - lod / 4.0
    if value < 0.0:
        value = 0.0
    return 1.0 - math.sqrt(value)


LEVEL_ROUGHNESS = tuple(lod_to_roughness(float(level)) for level in range(MIP_LEVELS))
PREFILTER_SAMPLES = (0, 256, 384, 768, 2048)

# ---------------------------------------------------------------------------
# sRGB and PNG I/O (stdlib only)
# ---------------------------------------------------------------------------

def srgb_encode(value: float) -> float:
    if value <= 0.0:
        return 0.0
    if value >= 1.0:
        return 1.0
    if value <= 0.0031308:
        return 12.92 * value
    return 1.055 * (value ** (1.0 / 2.4)) - 0.055


def srgb_decode(value: float) -> float:
    if value <= 0.0:
        return 0.0
    if value <= 0.04045:
        return value / 12.92
    return ((value + 0.055) / 1.055) ** 2.4


def linear_to_u8(value: float) -> int:
    encoded = srgb_encode(value)
    if encoded <= 0.0:
        return 0
    if encoded >= 1.0:
        return 255
    return int(encoded * 255.0 + 0.5)


def u8_to_linear(value: int) -> float:
    return srgb_decode(value / 255.0)


def _png_chunk(tag: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(tag + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)


def write_png_rgb(path: Path, width: int, height: int, rgb: bytes | bytearray) -> None:
    """Write an 8-bit RGB PNG deterministically (filter 0, fixed zlib level)."""
    stride = width * 3
    if len(rgb) != stride * height:
        raise ValueError("RGB buffer size does not match dimensions")
    raw = bytearray()
    for row in range(height):
        raw.append(0)  # filter type None
        start = row * stride
        raw.extend(rgb[start:start + stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n"
    png += _png_chunk(b"IHDR", ihdr)
    png += _png_chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += _png_chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


# ---------------------------------------------------------------------------
# Vector helpers
# ---------------------------------------------------------------------------

def normalize3(x: float, y: float, z: float):
    inv = 1.0 / math.sqrt(x * x + y * y + z * z)
    return x * inv, y * inv, z * inv


def smoothstep(edge0: float, edge1: float, x: float) -> float:
    if edge0 == edge1:
        return 0.0 if x < edge0 else 1.0
    t = (x - edge0) / (edge1 - edge0)
    if t <= 0.0:
        return 0.0
    if t >= 1.0:
        return 1.0
    return t * t * (3.0 - 2.0 * t)


def clamp01(value: float) -> float:
    if value < 0.0:
        return 0.0
    if value > 1.0:
        return 1.0
    return value


def make_rect_basis(cx: float, cy: float, cz: float):
    """Return (center, right, up) for a camera-front-facing soft panel."""
    k = normalize3(cx, cy, cz)
    # right = normalize(cross(world_up, k)) = normalize((kz, 0, -kx))
    r = normalize3(k[2], 0.0, -k[0])
    # up = cross(k, right)
    ux = k[1] * r[2] - k[2] * r[1]
    uy = k[2] * r[0] - k[0] * r[2]
    uz = k[0] * r[1] - k[1] * r[0]
    return k, r, (ux, uy, uz)


def rect_lobe(dx: float, dy: float, dz: float, basis, sigma_u: float, sigma_v: float) -> float:
    """Smooth rectangular emitter in gnomonic coordinates around its center."""
    (kx, ky, kz), (ux, uy, uz), (vx, vy, vz) = basis
    c = dx * kx + dy * ky + dz * kz
    if c <= 0.001:
        return 0.0
    inv_c = 1.0 / c
    pu = (dx * ux + dy * uy + dz * uz) * inv_c / sigma_u
    pv = (dx * vx + dy * vy + dz * vz) * inv_c / sigma_v
    exponent = -(pu * pu + pv * pv)
    if exponent < -40.0:
        return 0.0
    return math.exp(exponent)


# ---------------------------------------------------------------------------
# Procedural environment profiles. Each function maps a unit direction to
# linear RGB radiance in [0, 1].
# ---------------------------------------------------------------------------

def make_indoor_environment():
    window_basis = make_rect_basis(-0.45, 0.36, 0.82)
    (kx, ky, kz), _, _ = window_basis
    exp = math.exp
    sqrt = math.sqrt

    def environment(dx: float, dy: float, dz: float):
        # Cool ambient walls/ceiling and dim warm floor.
        if dy >= 0.0:
            t = smoothstep(0.0, 0.75, dy)
            r = 0.112 + (0.160 - 0.112) * t
            g = 0.124 + (0.185 - 0.124) * t
            b = 0.148 + (0.222 - 0.148) * t
        else:
            t = smoothstep(0.0, -0.65, dy)
            r = 0.125 + (0.102 - 0.125) * t
            g = 0.135 + (0.076 - 0.135) * t
            b = 0.155 + (0.050 - 0.155) * t

        # Warm window / soft daylight panel upper-left front.
        wl = rect_lobe(dx, dy, dz, window_basis, 0.34, 0.43)
        r += 0.60 * wl
        g += 0.54 * wl
        b += 0.43 * wl

        # Broad warm halo spilling from the window.
        dot_k = dx * kx + dy * ky + dz * kz
        if dot_k > 0.0:
            halo = exp(-3.2 * (1.0 - dot_k))
            r += 0.115 * halo
            g += 0.098 * halo
            b += 0.076 * halo

        # Dim warm floor bounce from below/front.
        dot_f = -0.75 * dy + 0.66 * dz
        if dot_f > 0.0:
            bounce = dot_f * dot_f
            r += 0.055 * bounce
            g += 0.040 * bounce
            b += 0.024 * bounce

        return clamp01(r), clamp01(g), clamp01(b)

    return environment, "Warm window daylight upper-left front, cool ambient, dim warm floor bounce"


def make_city_environment():
    sx, sy, sz = normalize3(-0.45, 0.30, 0.84)
    exp = math.exp

    def environment(dx: float, dy: float, dz: float):
        # Blue zenith, warm horizon, neutral-gray ground bounce.
        if dy >= 0.0:
            t = smoothstep(0.0, 0.85, dy)
            r = 0.780 + (0.200 - 0.780) * t
            g = 0.700 + (0.400 - 0.700) * t
            b = 0.560 + (0.860 - 0.560) * t
        else:
            t = smoothstep(0.0, -0.35, dy)
            r = 0.780 + (0.285 - 0.780) * t
            g = 0.700 + (0.280 - 0.700) * t
            b = 0.560 + (0.270 - 0.560) * t

        # Warm sun glow: wide halo plus tighter core.
        dot_s = dx * sx + dy * sy + dz * sz
        if dot_s > -0.1:
            glow = 0.10 * exp(-4.0 * (1.0 - dot_s)) + 0.17 * exp(-90.0 * (1.0 - dot_s))
            r += 1.00 * glow
            g += 0.80 * glow
            b += 0.52 * glow

        return clamp01(r), clamp01(g), clamp01(b)

    return environment, "Blue daylight zenith, warm horizon/sun glow, neutral-gray ground bounce"


def make_portrait_environment():
    softbox_basis = make_rect_basis(-0.48, 0.55, 0.68)
    (skx, sky, skz), _, _ = softbox_basis
    fx, fy, fz = normalize3(0.78, 0.14, 0.35)
    rx, ry, rz = normalize3(0.22, 0.30, -0.93)
    exp = math.exp

    def environment(dx: float, dy: float, dz: float):
        # Gray wrap-around studio dome with a dark floor.
        if dy >= 0.0:
            t = smoothstep(0.0, 0.80, dy)
            r = 0.205 + (0.245 - 0.205) * t
            g = 0.205 + (0.245 - 0.205) * t
            b = 0.212 + (0.250 - 0.212) * t
        else:
            t = smoothstep(0.0, -0.55, dy)
            r = 0.205 + (0.072 - 0.205) * t
            g = 0.205 + (0.069 - 0.205) * t
            b = 0.212 + (0.067 - 0.212) * t

        # Large softbox upper-left front.
        box = rect_lobe(dx, dy, dz, softbox_basis, 0.50, 0.55)
        r += 0.58 * box
        g += 0.565 * box
        b += 0.525 * box
        dot_s = dx * skx + dy * sky + dz * skz
        if dot_s > 0.0:
            halo = exp(-3.4 * (1.0 - dot_s))
            r += 0.095 * halo
            g += 0.092 * halo
            b += 0.085 * halo

        # Low fill on the right.
        dot_f = dx * fx + dy * fy + dz * fz
        if dot_f > 0.0:
            fill = exp(-3.2 * (1.0 - dot_f))
            r += 0.105 * fill
            g += 0.111 * fill
            b += 0.120 * fill

        # Subtle cool rim / back panel.
        dot_r = dx * rx + dy * ry + dz * rz
        if dot_r > 0.0:
            rim = exp(-8.0 * (1.0 - dot_r))
            r += 0.180 * rim
            g += 0.192 * rim
            b += 0.212 * rim

        return clamp01(r), clamp01(g), clamp01(b)

    return environment, "Neutral studio dome, large upper-left softbox, low right fill, subtle back rim"


# ---------------------------------------------------------------------------
# Cube faces / cross layout
# ---------------------------------------------------------------------------

def face_direction_sc_tc(face: int, sc: float, tc: float):
    """Map face-local (sc, tc) in [-1, 1] to a world direction (Vulkan table)."""
    if face == 0:      # +X
        x, y, z = 1.0, -tc, -sc
    elif face == 1:    # -X
        x, y, z = -1.0, -tc, sc
    elif face == 2:    # +Y
        x, y, z = sc, 1.0, tc
    elif face == 3:    # -Y
        x, y, z = sc, -1.0, -tc
    elif face == 4:    # +Z (Vulkan cube layer 4)
        x, y, z = sc, -tc, 1.0
    else:              # -Z (Vulkan cube layer 5)
        x, y, z = -sc, -tc, -1.0
    return normalize3(x, y, z)


def face_offset(face: int, size: int):
    """Pixel (row, col) of a face in the 4x3 cross.

    Mirrors get_cube_face_offset() in render_resource_registry.cpp. Face
    indices follow the Vulkan layer order: 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z.
    """
    if face == 0:      # +X
        return size, size * 2
    if face == 1:      # -X
        return size, 0
    if face == 2:      # +Y
        return 0, size
    if face == 3:      # -Y
        return size * 2, size
    if face == 4:      # +Z (center cell)
        return size, size
    if face == 5:      # -Z (right cell)
        return size, size * 3
    raise ValueError(f"invalid cube face {face}")


# ---------------------------------------------------------------------------
# Spherical harmonics (engine basis)
# ---------------------------------------------------------------------------

SQRT_PI = math.sqrt(math.pi)
SQRT_3 = math.sqrt(3.0)
SQRT_5 = math.sqrt(5.0)
SQRT_15 = math.sqrt(15.0)

# Same constants as EnvironmentLight::set_params() in light.cpp.
SH_ENGINE_A = (
    1.0 / (2.0 * SQRT_PI),
    -SQRT_3 / (2.0 * SQRT_PI),
    SQRT_3 / (2.0 * SQRT_PI),
    -SQRT_3 / (2.0 * SQRT_PI),
    SQRT_15 / (2.0 * SQRT_PI),
    -SQRT_15 / (2.0 * SQRT_PI),
    SQRT_5 / (4.0 * SQRT_PI),
    -SQRT_15 / (2.0 * SQRT_PI),
    SQRT_15 / (4.0 * SQRT_PI),
)
SH_DEGREE = (0, 1, 1, 1, 2, 2, 2, 2, 2)
SH_CONVOLUTION = tuple(
    math.pi if degree == 0 else (2.0 * math.pi / 3.0 if degree == 1 else math.pi / 4.0)
    for degree in SH_DEGREE
)
# The shader evaluates the polynomial at u = -n, which flips odd-degree terms.
SH_EVAL_SIGN = tuple(-1.0 if degree == 1 else 1.0 for degree in SH_DEGREE)


def sh_basis_phi(x: float, y: float, z: float):
    """Engine's orthonormal SH basis phi_i(u) = A[i] * B_i(u)."""
    return (
        1.0 / (2.0 * SQRT_PI),
        -SQRT_3 / (2.0 * SQRT_PI) * y,
        SQRT_3 / (2.0 * SQRT_PI) * z,
        -SQRT_3 / (2.0 * SQRT_PI) * x,
        SQRT_15 / (2.0 * SQRT_PI) * (y * x),
        -SQRT_15 / (2.0 * SQRT_PI) * (y * z),
        SQRT_5 / (4.0 * SQRT_PI) * (3.0 * z * z - 1.0),
        -SQRT_15 / (2.0 * SQRT_PI) * (z * x),
        SQRT_15 / (4.0 * SQRT_PI) * (x * x - y * y),
    )


def compute_sh_params(env_fn, quadrature_n: int = 64):
    """Project env_fn(direction) to raw sh_params that reconstruct irradiance.

    raw_i = s_i * kappa_l * integral L(w) * phi_i(w) dw.
    """
    projections = [[0.0, 0.0, 0.0] for _ in range(9)]
    weight_sum = 0.0
    cell_scale = 4.0 / float(quadrature_n * quadrature_n)
    inv_n = 1.0 / float(quadrature_n)

    for face in range(6):
        for j in range(quadrature_n):
            tc = ((j + 0.5) * inv_n) * 2.0 - 1.0
            for i in range(quadrature_n):
                sc = ((i + 0.5) * inv_n) * 2.0 - 1.0
                x, y, z = face_direction_sc_tc(face, sc, tc)
                r, g, b = env_fn(x, y, z)
                denom = 1.0 + sc * sc + tc * tc
                weight = cell_scale / (denom * math.sqrt(denom))
                weight_sum += weight
                basis = sh_basis_phi(x, y, z)
                for k in range(9):
                    wk = weight * basis[k]
                    projections[k][0] += r * wk
                    projections[k][1] += g * wk
                    projections[k][2] += b * wk

    # Normalize the quadrature weights so a constant environment integrates to
    # exactly 4*pi even with the finite cube-face grid.
    correction = 4.0 * math.pi / weight_sum
    raw = []
    for k in range(9):
        scale = SH_EVAL_SIGN[k] * SH_CONVOLUTION[k] * correction
        raw.append(projections[k][0] * scale)
        raw.append(projections[k][1] * scale)
        raw.append(projections[k][2] * scale)
    return raw


def engine_eval_sh(raw_params, nx: float, ny: float, nz: float):
    """Replicate light.cpp scaling plus light_indirect.frag evaluation at -n."""
    ux, uy, uz = -nx, -ny, -nz
    basis = (
        1.0,
        uy,
        uz,
        ux,
        uy * ux,
        uy * uz,
        3.0 * uz * uz - 1.0,
        uz * ux,
        ux * ux - uy * uy,
    )
    r = g = b = 0.0
    for k in range(9):
        a = SH_ENGINE_A[k]
        cr = raw_params[k * 3] * a
        cg = raw_params[k * 3 + 1] * a
        cb = raw_params[k * 3 + 2] * a
        bk = basis[k]
        r += cr * bk
        g += cg * bk
        b += cb * bk
    return r, g, b


def validate_uniform_sh(constant: float = 0.37) -> float:
    raw = compute_sh_params(lambda x, y, z: (constant, constant, constant), 32)
    expected_raw0 = 2.0 * (math.pi ** 1.5) * constant
    expected_irradiance = math.pi * constant
    max_error = abs(raw[0] - expected_raw0)
    for k in range(3, 27):
        max_error = max(max_error, abs(raw[k]))
    max_recon_error = 0.0
    # Fibonacci sphere sample of normals + axes.
    count = 96
    golden = math.pi * (3.0 - math.sqrt(5.0))
    normals = [(0.0, 1.0, 0.0), (0.0, -1.0, 0.0), (1.0, 0.0, 0.0), (-1.0, 0.0, 0.0),
               (0.0, 0.0, 1.0), (0.0, 0.0, -1.0)]
    for index in range(count):
        y = 1.0 - 2.0 * (index + 0.5) / count
        rad = math.sqrt(max(0.0, 1.0 - y * y))
        angle = golden * index
        normals.append((math.cos(angle) * rad, y, math.sin(angle) * rad))
    for nx, ny, nz in normals:
        er, eg, eb = engine_eval_sh(raw, nx, ny, nz)
        for value in (er, eg, eb):
            max_recon_error = max(max_recon_error, abs(value - expected_irradiance))
    if max_error > 1e-4 or max_recon_error > 1e-4:
        raise RuntimeError(
            "uniform SH validation failed: raw_error={:.3e} recon_error={:.3e}".format(
                max_error, max_recon_error))
    return max_recon_error


# ---------------------------------------------------------------------------
# DFG LUT (split-sum GGX BRDF)
# ---------------------------------------------------------------------------

def radical_inverse_vdc(index: int) -> float:
    result = 0.0
    inv = 0.5
    n = index
    while n:
        if n & 1:
            result += inv
        n >>= 1
        inv *= 0.5
    return result


_HAMMERSLEY_CACHE = {}


def hammersley(count: int):
    cached = _HAMMERSLEY_CACHE.get(count)
    if cached is None:
        inv = 1.0 / float(count)
        cached = tuple((i * inv, radical_inverse_vdc(i)) for i in range(count))
        _HAMMERSLEY_CACHE[count] = cached
    return cached


def integrate_brdf(nov: float, roughness: float, samples, sample_count: int):
    """Return (A scale, B bias) for f0*A + B with GGX split-sum sampling."""
    if nov < 1e-4:
        nov = 1e-4
    alpha = roughness * roughness
    alpha2 = alpha * alpha
    k = alpha * 0.5
    one_minus_k = 1.0 - k
    sin_v = math.sqrt(max(0.0, 1.0 - nov * nov))
    g1v = nov / (nov * one_minus_k + k) if k > 0.0 else 1.0
    a_accum = 0.0
    b_accum = 0.0
    two_pi = 2.0 * math.pi
    sqrt = math.sqrt

    for xi_x, xi_y in samples:
        phi = two_pi * xi_x
        cos_theta = sqrt((1.0 - xi_y) / (1.0 + (alpha2 - 1.0) * xi_y))
        if cos_theta > 1.0:
            cos_theta = 1.0
        sin_theta = sqrt(max(0.0, 1.0 - cos_theta * cos_theta))
        hx = sin_theta * math.cos(phi)
        hz = cos_theta
        vdot_h = sin_v * hx + nov * hz
        if vdot_h <= 0.0:
            continue
        ndotl = 2.0 * vdot_h * hz - nov
        if ndotl <= 0.0:
            continue
        ndoth = hz
        g1l = ndotl / (ndotl * one_minus_k + k) if k > 0.0 else 1.0
        g_vis = g1v * g1l * vdot_h / (ndoth * nov)
        fc = (1.0 - vdot_h) ** 5
        a_accum += (1.0 - fc) * g_vis
        b_accum += fc * g_vis

    inv_count = 1.0 / float(sample_count)
    return a_accum * inv_count, b_accum * inv_count


def generate_dfg_image(size: int = DFG_SIZE, sample_count: int = 384):
    samples = hammersley(sample_count)
    rgb = bytearray(size * size * 3)
    a_values = []
    b_values = []
    for j in range(size):
        roughness = (j + 0.5) / float(size)
        for i in range(size):
            nov = (i + 0.5) / float(size)
            a, b = integrate_brdf(nov, roughness, samples, sample_count)
            a = clamp01(a)
            b = clamp01(b)
            a_values.append(a)
            b_values.append(b)
            g = clamp01(a + b)
            offset = (j * size + i) * 3
            # R = bias (B), G = scale + bias (A + B), B = 0
            rgb[offset] = linear_to_u8(b)
            rgb[offset + 1] = linear_to_u8(g)
            rgb[offset + 2] = 0
    return rgb, a_values, b_values


# ---------------------------------------------------------------------------
# Prefiltered environment cube mips
# ---------------------------------------------------------------------------

def _tangent_frame(nx: float, ny: float, nz: float):
    if abs(ny) < 0.999:
        ux, uy, uz = nz, 0.0, -nx
        inv = 1.0 / math.sqrt(ux * ux + uz * uz)
        ux *= inv
        uz *= inv
    else:
        ux, uy, uz = 1.0, 0.0, 0.0
    vx = ny * uz - nz * uy
    vy = nz * ux - nx * uz
    vz = nx * uy - ny * ux
    return (ux, uy, uz), (vx, vy, vz)


def _texel_rotation(face: int, i: int, j: int):
    """Deterministic per-texel Cranley-Patterson rotation for the sample set."""
    n = ((face * 73856093) ^ (i * 19349663) ^ (j * 83492791)) & 0xFFFFFFFF
    n = (n * 1664525 + 1013904223) & 0xFFFFFFFF
    u = n * (1.0 / 4294967296.0)
    n = (n * 1664525 + 1013904223) & 0xFFFFFFFF
    v = n * (1.0 / 4294967296.0)
    return u, v


def prefilter_texel(env_fn, nx: float, ny: float, nz: float,
                    roughness: float, samples, sample_count: int,
                    offset_u: float, offset_v: float):
    if roughness <= 1e-6:
        return env_fn(nx, ny, nz)
    alpha = roughness * roughness
    alpha2 = alpha * alpha
    (t1x, t1y, t1z), (t2x, t2y, t2z) = _tangent_frame(nx, ny, nz)
    r_accum = g_accum = b_accum = 0.0
    weight_accum = 0.0
    two_pi = 2.0 * math.pi
    sqrt = math.sqrt

    for xi_x, xi_y in samples:
        sx = xi_x + offset_u
        if sx >= 1.0:
            sx -= 1.0
        sy = xi_y + offset_v
        if sy >= 1.0:
            sy -= 1.0
        phi = two_pi * sx
        cos_theta = sqrt((1.0 - sy) / (1.0 + (alpha2 - 1.0) * sy))
        if cos_theta > 1.0:
            cos_theta = 1.0
        sin_theta = sqrt(max(0.0, 1.0 - cos_theta * cos_theta))
        hx_local = sin_theta * math.cos(phi)
        hy_local = sin_theta * math.sin(phi)
        hx = t1x * hx_local + t2x * hy_local + nx * cos_theta
        hy = t1y * hx_local + t2y * hy_local + ny * cos_theta
        hz = t1z * hx_local + t2z * hy_local + nz * cos_theta
        ndotl = 2.0 * cos_theta * cos_theta - 1.0
        if ndotl <= 0.0:
            continue
        # L = reflect(-V, H) with V = N = R.
        lx = 2.0 * cos_theta * hx - nx
        ly = 2.0 * cos_theta * hy - ny
        lz = 2.0 * cos_theta * hz - nz
        # Normalize for safety against accumulated float error.
        inv_len = 1.0 / sqrt(lx * lx + ly * ly + lz * lz)
        lx *= inv_len
        ly *= inv_len
        lz *= inv_len
        r, g, b = env_fn(lx, ly, lz)
        r_accum += r * ndotl
        g_accum += g * ndotl
        b_accum += b * ndotl
        weight_accum += ndotl

    if weight_accum <= 0.0:
        return env_fn(nx, ny, nz)
    inv_weight = 1.0 / weight_accum
    return r_accum * inv_weight, g_accum * inv_weight, b_accum * inv_weight


def generate_prefiltered_level(env_fn, size: int, level: int):
    """Return six faces; each face is a list of size*size linear RGB tuples."""
    faces = []
    roughness = LEVEL_ROUGHNESS[level]
    sample_count = PREFILTER_SAMPLES[level]
    samples = hammersley(sample_count) if sample_count > 0 else ()
    inv_size = 1.0 / float(size)

    for face in range(6):
        pixels = []
        for j in range(size):
            for i in range(size):
                if level == 0:
                    # 2x2 supersampling keeps the sharp mip anti-aliased.
                    r_sum = g_sum = b_sum = 0.0
                    sub_sc = []
                    sub_tc = []
                    for sj in (0.25, 0.75):
                        sub_tc.append(((j + sj) * inv_size) * 2.0 - 1.0)
                    for si in (0.25, 0.75):
                        sub_sc.append(((i + si) * inv_size) * 2.0 - 1.0)
                    for tc in sub_tc:
                        for sc in sub_sc:
                            dx, dy, dz = face_direction_sc_tc(face, sc, tc)
                            r, g, b = env_fn(dx, dy, dz)
                            r_sum += r
                            g_sum += g
                            b_sum += b
                    pixels.append((r_sum * 0.25, g_sum * 0.25, b_sum * 0.25))
                else:
                    sc = ((i + 0.5) * inv_size) * 2.0 - 1.0
                    tc = ((j + 0.5) * inv_size) * 2.0 - 1.0
                    nx, ny, nz = face_direction_sc_tc(face, sc, tc)
                    off_u, off_v = _texel_rotation(face, i, j)
                    pixels.append(prefilter_texel(
                        env_fn, nx, ny, nz, roughness, samples, sample_count,
                        off_u, off_v))
        faces.append(pixels)
    return faces


def build_cross_rgb(faces, size: int):
    width = size * 4
    height = size * 3
    rgb = bytearray(width * height * 3)
    for face, pixels in enumerate(faces):
        row0, col0 = face_offset(face, size)
        for j in range(size):
            row_offset = (row0 + j) * width
            for i in range(size):
                r, g, b = pixels[j * size + i]
                offset = (row_offset + col0 + i) * 3
                rgb[offset] = linear_to_u8(r)
                rgb[offset + 1] = linear_to_u8(g)
                rgb[offset + 2] = linear_to_u8(b)
    return width, height, rgb


# ---------------------------------------------------------------------------
# Manifest / main
# ---------------------------------------------------------------------------

PROFILE_BUILDERS = (
    ("indoor", make_indoor_environment),
    ("city", make_city_environment),
    ("portrait", make_portrait_environment),
)


def generate_all(output_dir: Path, verbose: bool = True):
    start_time = time.perf_counter()
    output_dir = output_dir.resolve()
    manifest = {
        "format": "zr-demo-environment-v1",
        "generator": "tools/generate_demo_environment.py",
        "coordinate_system": "right-handed, +Y up, +Z front",
        "encoding": "linear radiance sRGB-encoded into 8-bit RGB PNG",
        "dfg": "shaders/environment/dfg.png",
        "dfg_size": DFG_SIZE,
        "dfg_convention": (
            "split-sum GGX; column=NoV, row=roughness (row 0 = roughness 0); "
            "R=bias B, G=scale A + bias B, B=0; shader mix(B, A+B, f0)=f0*A+B"
        ),
        "prefiltered_mip_levels": MIP_LEVELS,
        "prefiltered_face_sizes": list(FACE_SIZES),
        "prefiltered_lod_roughness": [round(v, 9) for v in LEVEL_ROUGHNESS],
        "sh_convention": (
            "27 raw (pre-A) floats, 9 RGB triples in the light_indirect.frag basis; "
            "shader evaluates at -n as irradiance E(n); uniform L=C uses "
            "raw[0]=2*pi^(3/2)*C and reconstructs pi*C"
        ),
        "energy_note": (
            "Relative energy is baked into the prefiltered maps and SH; the "
            "shader applies its fixed 0.18 IBL scale."
        ),
        "profiles": {},
    }

    uniform_error = validate_uniform_sh()
    if verbose:
        print("uniform SH max reconstruction error: {:.3e}".format(uniform_error))

    # Shared DFG LUT.
    dfg_linear = time.perf_counter()
    dfg_rgb, dfg_a, dfg_b = generate_dfg_image()
    write_png_rgb(output_dir / "dfg.png", DFG_SIZE, DFG_SIZE, dfg_rgb)
    if verbose:
        print("dfg.png {}x{}: A in [{:.3f}, {:.3f}], B in [{:.3f}, {:.3f}] ({:.2f}s)".format(
            DFG_SIZE, DFG_SIZE, min(dfg_a), max(dfg_a), min(dfg_b), max(dfg_b),
            time.perf_counter() - dfg_linear))

    for name, builder in PROFILE_BUILDERS:
        profile_start = time.perf_counter()
        env_fn, description = builder()
        raw_sh = compute_sh_params(env_fn, quadrature_n=64)
        raw_sh = [round(value, 9) for value in raw_sh]

        paths = []
        max_linear = 0.0
        for level, size in enumerate(FACE_SIZES):
            faces = generate_prefiltered_level(env_fn, size, level)
            for face_pixels in faces:
                for r, g, b in face_pixels:
                    if r > max_linear:
                        max_linear = r
                    if g > max_linear:
                        max_linear = g
                    if b > max_linear:
                        max_linear = b
            width, height, rgb = build_cross_rgb(faces, size)
            filename = f"prefiltered_{level}.png"
            write_png_rgb(output_dir / name / filename, width, height, rgb)
            paths.append(f"shaders/environment/{name}/{filename}")

        manifest["profiles"][name] = {
            "description": description,
            "prefiltered": paths,
            "sh_params": raw_sh,
        }
        if verbose:
            mean_energy = (raw_sh[0] + raw_sh[1] + raw_sh[2]) / (
                3.0 * 2.0 * (math.pi ** 1.5))
            print("{}: {} mips, max linear {:.3f}, mean SH L0 {:.3f} ({:.2f}s)".format(
                name, len(paths), max_linear, mean_energy,
                time.perf_counter() - profile_start))

    manifest_path = output_dir / "profiles.json"
    manifest_path.write_text(
        json.dumps(manifest, indent=2, ensure_ascii=True) + "\n", encoding="utf-8")
    if verbose:
        print("wrote {} files under {} ({:.2f}s total)".format(
            1 + 1 + len(PROFILE_BUILDERS) * MIP_LEVELS, output_dir,
            time.perf_counter() - start_time))
    return manifest


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--output",
        type=Path,
        default=DEFAULT_OUTPUT_DIR,
        help="asset root (default: code/shaders/environment)")
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args(argv)
    generate_all(args.output, verbose=not args.quiet)
    return 0


if __name__ == "__main__":
    sys.exit(main())
