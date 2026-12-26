# zr_demo scene viewer

Interactive viewer for the scene assets under `D:\3DRenderAssets\scenes`.

## Build

Existing build directory (`build/demo`):

```powershell
cmake --build build/demo --config Debug --target zr_demo
```

## Run

Defaults:

- scene root: `D:/3DRenderAssets/scenes`
- shader/engine asset root: `code/` in this repository (contains `shaders/`, `shaders/spv/`, `shaders/spv/material/materials.zmat`)
- manifest: `project/demo/scenes.json`

```powershell
# Start at the first playable scene
build\demo\Debug\zr_demo.exe

# Start at a specific scene
build\demo\Debug\zr_demo.exe --scene indoor/Sponza/glTF/Sponza.gltf

# List catalog entries and disabled reasons
build\demo\Debug\zr_demo.exe --list

# Override roots / manifest / include disabled entries
build\demo\Debug\zr_demo.exe `
  --scene-root D:/3DRenderAssets/scenes `
  --shader-root code `
  --manifest project/demo/scenes.json
```

## Controls

- Drag left mouse: orbit camera
- Drag right mouse: pan camera
- Scroll: zoom
- `[` / `]`: previous / next scene in the current category
- `Tab`: next category (`indoor`, `city`, `portrait`)
- `R`: reset camera
- `Space`: pause / resume animation
- `N`: next animation
- `S`: toggle shadows
- `Q`: toggle PCF / PCSS
- `C`: cycle cascade count 1–4
- `U`: toggle lit / unlit (restores original lit/unlit materials and IBL when off)
- `Esc`: quit

The window title shows the current category/scene name, vertex count, triangle count, FPS/frame time, shadow state/quality/cascade count, category profile / environment state (`env=indoor` or `env=off`), and animation state. The same scene, geometry counts, profile, and environment state are printed to the console when a scene loads.

## Category environment profiles

Each catalog category gets a built-in default environment profile:

- `indoor`: warm window-like key from upper-left/front, cool fill from right/up, subtle warm low rim; deep warm charcoal background (`exposure 1.10`); 3 cascades, PCF, medium-soft shadows (`softness 1.35`) with a shorter shadow distance; `indoor` IBL.
- `city`: warm-white sun key from upper-left/front, blue sky fill from right/up, cool rim/back; cool blue-gray background (`exposure 1.0`); 4 cascades, PCF, crisp-ish shadows with a longer shadow distance; `city` IBL.
- `portrait`: soft studio three-point rig (key camera-left/front, low fill camera-right, rim/back); neutral dark gray background (`exposure 1.0`); 2 cascades, PCSS soft shadows with a short shadow distance; `portrait` IBL.
- `other` (fallback): the previous default camera-relative key/fill/rim, white background, `exposure 1.0`, no IBL.

IBL profiles are read once from `shaders/environment/profiles.json` under the shader/engine asset root. If that manifest or a requested profile is missing/invalid, the demo logs a warning and disables IBL for that scene without failing. Environment lighting is enabled only on lit materials; glTF unlit materials stay unlit with environment disabled.

## Catalog and manifest

`SceneCatalog` scans `scene-root` recursively for `.gltf` / `.glb` files and groups them into `indoor` / `city` / `portrait` from the top-level folder. `project/demo/scenes.json` can disable broken entries (with reasons) and override display names, camera presets, lights, animation start settings, environment settings, and shadow distance per scene id (path relative to `scene-root`).

Optional top-level `"categories"` entries partially override the built-in category profiles (`indoor`, `city`, `portrait`, `other`). Supported override fields (all optional, malformed values are ignored):

- `background` (or `clear_color`): pre-color-grading linear clear color `[r, g, b]` or `[r, g, b, a]`
- `exposure`: positive exposure multiplier
- `ibl`: IBL profile id string, or `false` to disable IBL
- `shadow`: `{ "pcss": bool, "cascade_count": 1-4, "softness": float, "light_size_factor": float, "max_distance_factor": float, "max_distance_min": float, "max_distance_max": float }`
- `lights`: camera-relative directional rig entries with `azimuth_deg`, `elevation_deg`, `color` `[r, g, b, intensity]`, optional `cast_shadow`, `cascade_count`, `max_distance`, `softness`, `light_size` (or `camera_relative: false` with a raw `direction`). Azimuth 0 points from the scene toward the camera, positive turns screen right; positive elevation points up. `color.w` is intensity and the direction is the surface-to-light vector.

An entry can include:

```json
{
  "scenes": {
    "indoor/Sponza/glTF/Sponza.gltf": {
      "display_name": "Sponza Atrium",
      "camera": {
        "target": [0.0, 0.0, 0.0],
        "yaw_deg": 35.0,
        "pitch_deg": 12.0,
        "radius": 0.0,
        "fov_deg": 45.0
      },
      "lights": [
        {
          "type": "directional",
          "direction": [-0.4, -0.8, -0.4],
          "color": [1.0, 0.95, 0.9, 1.0],
          "cast_shadow": true,
          "cascade_count": 4,
          "max_distance": 100.0,
          "softness": 1.0,
          "light_size": 0.1
        }
      ],
      "animation_index": 0,
      "animation_time": 0.0,
      "shadow_max_distance": 0.0,
      "environment": {
        "exposure": 1.05,
        "ibl": "indoor"
      }
    }
  },
  "categories": {
    "indoor": {
      "background": [0.036, 0.031, 0.027],
      "exposure": 1.10,
      "ibl": "indoor",
      "shadow": {
        "pcss": false,
        "cascade_count": 3,
        "softness": 1.35,
        "light_size_factor": 0.03,
        "max_distance_factor": 3.0
      },
      "lights": [
        {
          "azimuth_deg": -32.0,
          "elevation_deg": 42.0,
          "color": [1.0, 0.89, 0.74, 2.2],
          "cast_shadow": true
        }
      ]
    }
  }
}
```

A per-scene `"environment"` object accepts the same partial override fields and is merged on top of the scene's category profile. Per-scene `"lights"` remain the highest-priority light rig and replace the category rig for that scene.
