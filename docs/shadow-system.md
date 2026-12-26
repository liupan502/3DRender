# 阴影系统（Shadow System）

本文档说明当前阴影渲染管线的数据流、配置接口、资源预算、绑定预留规则、调试方式、测试与已知限制。默认渲染输出保持未启用阴影的原路径不变（`ShadowSettings::enabled` 默认 `false`，`ShadowQuality` 默认 `Pcf`）。

## 1. 架构与数据流

```text
Scene（Light / Material / Mesh / Skin / Transform）
        │  RenderWorldExtractor::extract()
        ▼
RenderWorld（只读快照）
  - DirectionalShadowSnapshot（级联矩阵、split、参数、debug_mode）
  - SpotShadowSnapshot[3] / PointShadowSnapshot[3]（槽位、矩阵、参数）
  - shadow_casters（共享投射者列表）
  - cascade_shadow_caster_indices[4]（方向光逐级联视锥裁剪结果）
        │
        ├── ShadowRenderer（depth-only pass）
        │     - Directional：4 个 pass 写入同一个 4 层 D32 Texture2DArray
        │     - Spot：3 个 pass 写入 3 层 D32 Texture2DArray
        │     - Point：3 个 cube 槽 × 6 面 = 18 个 pass，写入 18 层 D32 TextureCubeArray
        │     - 顶点着色器：world transform 折叠进 light_view_proj；支持 VC/Skinning 变体
        │     - 像素着色器：alpha cutout（texture alpha × baseColor alpha × vertex color alpha）
        │
        └── make_shadow_globals() → ShadowGlobals UBO（std140，880 bytes）
              │
              ▼
        LightRenderer / 材质管线
          - 通过反射名称绑定描述符：
            shadow_map / spot_shadow_map / point_shadow_map（比较采样器）
            shadow_map_raw / spot_shadow_map_raw / point_shadow_map_raw（PCSS blocker 搜索）
            shadow_globals（UBO）
          - material/shadow.frag：
              * 方向光：CSM 级联选择 + 级联混合 + PCF 3×3 或 PCSS（Vogel disk）
              * 聚光：透视阴影 + PCF 或 PCSS
              * 点光：cube array 采样 + PCF 或 PCSS
          - material.frag 中只有受光材质才会采样阴影；receive_shadow 控制是否接收
        │
        └── ShadowDebugRenderer（仅在 AtlasPreview 模式启用）
              - 将方向光 4 层级联阴影图以 2×2 网格输出到屏幕
              - CascadeTint 在 material.frag 中按级联着色
```

关键代码位置：

- `code/include/renderer/core/shadow_data.h`：阴影常量、快照结构、`ShadowGlobalsData`、绑定预留区间、质量/调试模式归一化。
- `code/include/renderer/core/shadow_map.h` / `code/renderer/src/core/shadow_map.cpp`：级联切分、光源正交/透视拟合、视锥裁剪、阴影槽位分配、`ShadowGlobals` 打包。
- `code/renderer/src/core/render_world.cpp`：每帧提取阴影快照、投射者选择、方向光逐级联裁剪、skinned AABB 保守扩展。
- `code/renderer/src/core/renderers/shadow_renderer.cpp`：depth-only 阴影 pass。
- `code/renderer/src/core/renderers/shadow_debug_renderer.cpp` + `code/shaders/shadow_debug.frag`：Atlas 预览。
- `code/shaders/material/shadow.frag`：材质侧采样、PCF/PCSS、alpha cutout（投射 pass 的 cutout 在 `code/shaders/shadow.frag`）。
- `code/shaders/shadow.vert` / `shadow.frag`（以及 `*_vc` / `*_skin` SPIR-V 变体）：阴影投射着色器。

## 2. 功能范围

当前已实现：

- 方向光 CSM：最多 4 级联（默认 4，可通过 `RendererConfig::shadow_max_cascades` 和每灯光 `ShadowSettings::cascade_count` 限制），对数/线性混合切分、级联间混合、最大距离裁剪、阴影图重复稳定化（texel snap）。
- 聚光透视阴影：3 个固定槽位（`kMaxShadowedSpotLights = 3`），透视拟合覆盖完整光锥与范围。
- 点光 cube-array 阴影：3 个固定槽位（`kMaxShadowedPointLights = 3`），每个 cube 6 面，共 18 层，依赖 `VkPhysicalDeviceFeatures::imageCubeArray`。
- 过滤质量：`ShadowQuality::Pcf`（默认，3×3 固定半径 PCF）与 `ShadowQuality::Pcss`（blocker 搜索 + 可变半影 PCF，Vogel disk，每阶段 12 采样，无时间噪声）。每灯光可通过 `ShadowSettings::use_quality_override/quality` 覆盖全局预设。
- 阴影 pass 支持顶点色与蒙皮（`SKINNING` / `VERTEX_COLOR` 变体），动态网格与静态网格均可用。
- Alpha cutout：`Material::alpha_mask` / `alpha_cutoff`，支持基础色 alpha、漫反射纹理 alpha、顶点色 alpha；glTF `MASK` 材质映射为透明 + 非混合 + `alpha_mask` + `alphaCutoff`，因此可投射镂空阴影；glTF `BLEND` 透明材质默认不投射阴影。
- 方向光逐级联投射者视锥裁剪（共享投射者列表保留给聚光/点光）；蒙皮网格与无有效 AABB 的网格保守地保留在所有级联中。
- 阴影调试：`ShadowDebugMode::Off`（默认）、`CascadeTint`、`AtlasPreview`。
- 阴影相关配置归一化与防御：超大分辨率钳制、0 分辨率安全关闭、非法 cascade/quality/debug mode 回退、引擎绑定范围冲突检测。

当前不包含（非目标，见第 8 节）：静态阴影缓存、SSCS、光线追踪/时序阴影、每灯光独立分辨率/纹理、聚光/点光逐级联裁剪。

## 3. 公共配置与 API

### 3.1 `RendererConfig`（`code/include/renderer/renderer.h`）

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `shadow_map_size` | `2048` | 方向光每级联阴影图边长；`0` 表示禁用方向光阴影拟合；`> 8192` 会被钳制到 `kMaxShadowMapResolution = 8192` 并输出警告 |
| `spot_shadow_map_size` | `1024` | 聚光每槽层阴影图边长；同样支持 `0` 与上限钳制 |
| `point_shadow_map_size` | `512` | 点光 cube 每面边长；同样支持 `0` 与上限钳制 |
| `shadow_max_cascades` | `4`（`kMaxShadowCascades`） | 方向光级联数量上限；`0` 归一化为 4，`> 4` 钳制为 4 |
| `shadow_quality` | `ShadowQuality::Pcf` | 全局过滤预设；非法值归一化为 `Pcf` 并警告 |
| `shadow_debug_mode` | `ShadowDebugMode::Off` | 调试模式；非法值归一化为 `Off` 并警告 |

`Renderer::init` 会检查 `rhi->supports_image_cube_array()`。不支持时输出警告，禁用点光阴影 pass（不创建 18 个 point shadow pass）、关闭提取器点光阴影快照，并将 `PipelineProfileConfig::enable_point_shadows` 设为 `false`。

### 3.2 每灯光 `ShadowSettings`（`code/include/renderer/scenegraph/components/light.h`）

| 字段 | 默认值 | 说明 |
| --- | --- | --- |
| `enabled` | `false` | 默认关闭，保持旧场景无阴影路径 |
| `resolution` | `2048` | 预留的每灯光分辨率字段；当前阴影图分辨率由 `RendererConfig` 全局控制，尚未按灯光生效 |
| `cascade_count` | `4` | 方向光级联数量，钳制到 `1..min(shadow_max_cascades, 4)` |
| `bias` | `0.0015` | 深度偏移（PCF/PCSS 参考深度偏移） |
| `normal_bias` | `0.02` | 法线偏移（世界单位） |
| `softness` | `1.0` | PCF 采样半径（texel）或 PCSS 半影缩放 |
| `max_distance` | `100.0` | 阴影最大距离；方向光限制最后级联与剔除距离；聚光/点光在 `range_inverse <= 0` 时作为范围回退 |
| `light_size` | `1.0`（`kDefaultShadowLightSize`） | PCSS 面光源半径（世界单位）；PCF 模式忽略；负值/NaN 在打包时归零 |
| `quality` | `ShadowQuality::Pcf` | 每灯光覆盖质量；仅 `use_quality_override == true` 时生效 |
| `use_quality_override` | `false` | 是否启用每灯光质量覆盖 |

灯光与阴影匹配规则：

- 方向光：按灯光顺序选择**第一个**启用阴影的方向光作为 primary shadow light（CSM），其余启用阴影的方向光不会创建第二套 CSM；若第一个启用者拟合失败或关闭，则顺序尝试/回退。
- 聚光/点光：只看灯光索引前 3 个（`kMaxShadowedSpotLights` / `kMaxShadowedPointLights`，与材质灯光上限一致）。启用阴影的灯光按灯光顺序确定性紧凑分配到槽位 `0..N-1`，超出容量的灯光回退为无阴影渲染（`kInvalidShadowSlot`）。禁用或溢出不会占槽。
- 当场景没有任何阴影投射者时，方向光阴影快照 `enabled` 置为 `false`；阴影 pass 不绘制任何内容，清空后的阴影图采样结果为全亮。

### 3.3 材质标志（`Material` / glTF）

| 字段/接口 | 默认值 | JSON 字段 | 说明 |
| --- | --- | --- | --- |
| `cast_shadow` | `true` | `castShadow` | 是否进入阴影投射者列表（透明非 mask 材质除外） |
| `receive_shadow` | `true` | `receiveShadow` | 是否在主 pass 采样阴影；写入 `frag_uni_buf.shadow_params.x` |
| `alpha_mask` | `false` | `alphaMask` | 是否在阴影 pass 执行 alpha cutout；也决定透明材质是否可投射阴影 |
| `alpha_cutoff` | `0.5` | `alphaCutoff` | cutout 阈值（`alpha < cutoff` 丢弃） |

glTF 约定：

- `alphaMode = MASK`：`transparent = true`、`blend = false`、`alpha_mask = true`、`alpha_cutoff = material.alphaCutoff`，参与阴影投射与主 pass cutout。
- `alphaMode = BLEND`：`transparent = true`、`blend = true`、`alpha_mask` 默认 `false`，默认不投射阴影（避免整块透明面产生实体阴影）。
- 其他材质由 `.mat` JSON 控制；阴影标志同样支持序列化。

## 4. 资源预算与内存

固定容量：

| 阴影类型 | 纹理 | 层数 | 默认尺寸 | D32 显存（单帧） |
| --- | --- | --- | --- | --- |
| 方向光 | `D32_SFLOAT Texture2DArray` | 4（级联） | 2048² | `4 × 2048² × 4 = 64 MiB` |
| 聚光 | `D32_SFLOAT Texture2DArray` | 3（槽位） | 1024² | `3 × 1024² × 4 = 12 MiB` |
| 点光 | `D32_SFLOAT TextureCubeArray` | 18（3 cube × 6 面） | 512² | `18 × 512² × 4 = 18 MiB` |
| 合计 | | | | 约 `94 MiB` |

注意：

- 阴影贴图由 RenderGraph 资源池按 `frames_in_flight`（默认 2）复用分配，实际显存约为上述数值乘以 `frames_in_flight`（默认约 `188 MiB`，未计对齐与驱动开销）。
- 阴影 pass UBO 槽位：`4 + 3 + 3×6 = 25`（`kMaxShadowUboSlots`），每个投射者的阴影 pass 参数 UBO 通过 descriptor set variant（`slot + 1`）隔离。
- `ShadowGlobalsData` 固定 `880 bytes` std140，每帧每材质 descriptor set 更新。
- 降低显存的方式：在 `RendererConfig` 中降低 `shadow_map_size` / `spot_shadow_map_size` / `point_shadow_map_size`，或减少 `shadow_max_cascades`；不需要点光阴影时确保设备不支持检测生效或关闭点光 `ShadowSettings::enabled`（注意当前 profile 仍会声明点光 pass，显存节省主要来自降低 `point_shadow_map_size`/禁用整个特性配置的后续工作）。
- 超大分辨率在进入配置/extractor/profile/ShadowRenderer 时统一钳制到 `kMaxShadowMapResolution = 8192`，避免异常配置导致巨额分配；`0` 表示禁用对应类型的阴影拟合（ShadowRenderer 自身仍会用 1×1 占位避免 0 尺寸纹理创建）。

槽位溢出策略：

- 聚光/点光只取灯光索引前 3 个启用者；更多灯光不会占用槽位，也不会报错，只是无阴影。
- 方向光只支持一个 primary shadow light（带 4 级 CSM）；其余方向光即使启用阴影也按无阴影渲染。

`imageCubeArray` 要求：

- 点光 cube-array 阴影需要 `VkPhysicalDeviceFeatures::imageCubeArray`（创建 `TextureCubeArray` 视图与采样）。
- 不支持时：`RendererConfig` 初始化会记录警告；profile 不创建 18 个点光阴影 pass；extractor 不产生点光快照；材质不会采样点光阴影。
- 已知注意点：材质 SPIR-V 中仍静态声明 `samplerCubeArrayShadow` / `samplerCubeArray`（SPIR-V `ImageCubeArray` capability）。渲染器在不支持设备上不会绑定这些描述符也不会进入采样分支，但某些严格校验的驱动/验证层可能在创建 shader module 时对 capability 报错。详见第 8 节限制。

## 5. 材质描述符绑定与预留区间

### 5.1 引擎保留绑定（材质 descriptor set 0）

| Binding | 名称 | 类型 | 说明 |
| --- | --- | --- | --- |
| 0 | `ubo_arr` | UBO | 节点 MVP/变换 |
| 2 | `u_matrix_palettes` | UBO | 蒙皮矩阵（仅 skin 变体） |
| 8 | `shadow_map` | `sampler2DArrayShadow` | 方向光 CSM 阴影（比较采样器） |
| 9 | `shadow_globals` | UBO | `ShadowGlobalsData` |
| 10 | `tex_sampler` | sampler2D | 漫反射纹理 |
| 11 | `point_lights` | UBO | 点光数据 |
| 12 | `spot_lights` | UBO | 聚光数据 |
| 13 | `directional_light_infos` | UBO | 方向光数据（5 个） |
| 14 | `pbr_pixel_params` | UBO | PBR 参数 |
| 15 | `env_tex_sampler` | sampler2D | 环境预过滤纹理（env 变体） |
| 16 | `dfg_tex_sampler` | sampler2D | DFG LUT（env 变体） |
| 17 | `ibl` | UBO | 环境球谐（env 变体） |
| 18 | `frag_uni_buf` | UBO | 材质片元参数（含 shadow_params） |
| 19 | `light_globals` | UBO | 灯光计数/位置/相机位置 |
| 20 | `material_params` | UBO | 自定义材质参数块（有参数时） |
| 25 | `velocity_ubo_arr` | UBO | 运动向量 |
| 32 | `spot_shadow_map` | `sampler2DArrayShadow` | 聚光阴影比较采样器 |
| 33 | `point_shadow_map` | `samplerCubeArrayShadow` | 点光 cube-array 阴影比较采样器 |
| 34 | `shadow_map_raw` | `sampler2DArray` | 方向光原始深度（PCSS blocker 搜索） |
| 35 | `spot_shadow_map_raw` | `sampler2DArray` | 聚光原始深度（PCSS） |
| 36 | `point_shadow_map_raw` | `samplerCubeArray` | 点光原始深度（PCSS） |

预留规则：

- 自定义材质纹理绑定范围：`[21, 31]`（`kCustomMaterialTextureBindingMin..Max`），默认 binding 为 `21`（`kDefaultCustomMaterialTextureBinding`）。
- 阴影系统新增采样器统一放在高保留区间 `[32, 38]`（`kShadowMaterialBindingReservedMin..Max`），当前占用 `32..36`，避免与自定义纹理范围冲突。
- 在此范围内，binding `25` 已被引擎 `velocity_ubo_arr` 占用，属于引擎保留绑定，自定义材质纹理不得使用。
- 未来新增引擎绑定必须放入明确的保留区间，并同步更新 `shadow_data.h`、`material_package.cpp`、`material/shadow.frag`、`tools/compile_material.py` 校验/文档与单元测试。

防御性校验：

- `Material::set_custom_texture` / `Material::loadjson`：拒绝越界（`[21, 31]` 之外）或引擎保留绑定（如 `25`、`32..38`）并打印明确错误，不静默覆盖。
- `PipelineCache` 创建材质管线时通过 `validate_custom_texture_bindings` 校验 `.mat` 纹理槽与反射绑定的冲突（范围、保留绑定、与已反射 sampler/UBO 同名或异名冲突、重复 binding），冲突时记录 `LOGE` 并返回空管线，避免错误 descriptor。
- `tools/compile_material.py` 提取元数据时检测同一 binding 下不同名称/不同类型的冲突并报错。
- `tests/asset_validation.py` 检测同一变体内 binding 编号被不同名称占用的情况。

## 6. 调试方式

- `RendererConfig::shadow_debug_mode = ShadowDebugMode::CascadeTint`：
  - `material.frag` 对受光像素按所选级联加颜色（0 红、1 绿、2 蓝、3 黄；超出最大距离为灰色），便于确认 CSM 级联边界。
- `RendererConfig::shadow_debug_mode = ShadowDebugMode::AtlasPreview`：
  - 新增 `shadow_debug_pass`，将方向光 4 层级联深度以 2×2 网格输出到屏幕（黑=清空深度 1.0，亮=遮挡物更近）。
- 其他调试信息：
  - `RenderWorld` 快照（单元测试可直接检查）：`shadow.cascade_light_view_proj[]`、`split_depths[]`、`cascade_caster_indices[]`、`spot_shadows[]`、`point_shadows[]`、`shadow_casters`。
  - `make_shadow_globals(world)` 可检查打包后的 `ShadowGlobalsData`。
  - 阴影 GPU 测试使用 Vulkan screenshot layer 读取最终帧对比“开启/关闭阴影”的像素统计；由于 screenshot layer 偶发单像素 raster artifact，测试会跳过 `is_clear_artifact` 像素并使用统计阈值/语义不变量而非逐字节相等。
- 调试模式下非法枚举值会归一化为 `Off`，避免未定义行为。

## 7. 测试与运行方式

从 `tests/` 目录（构建目录 `build/verification`）：

```powershell
cmake --preset vs2022
cmake --build --preset vs2022-debug --parallel
ctest --preset vs2022-debug --output-on-failure
```

Release 同构建树：

```powershell
cmake --build ../build/verification --config Release --parallel
ctest --test-dir ../build/verification -C Release --output-on-failure
```

阴影相关测试：

- 单元测试（`zr_unit_tests`）：
  - `tests/unit/test_shadow.cpp`：AABB/网格边界、方向光拟合、投射者选择、alpha cutout、材质阴影标志。
  - `tests/unit/test_shadow_csm.cpp`：级联切分、级联拟合/texel snap、级联选择/混合、`ShadowGlobals` 打包、提取器级联钳制与回退。
  - `tests/unit/test_shadow_spot_point.cpp`：聚光/点光拟合与采样约定、槽位预算/溢出、`ShadowGlobals` std140 偏移、提取器快照/回退。
  - `tests/unit/test_shadow_g4.cpp`：PCSS 默认值/质量映射、PCSS 参数打包、视锥裁剪、逐级联裁剪、每灯光质量覆盖、蒙皮标志。
  - `tests/unit/test_shadow_edge_cases.cpp`：零/超大分辨率与级联、非法 quality/debug mode、退化相机 near/far、无阴影灯光、零投射者、多方向光确定性选择、skinned 边界保守处理、无 `imageCubeArray` 时 profile 不创建点光 pass。
  - `tests/unit/test_material_package.cpp` / `tests/unit/test_material.cpp`：自定义材质绑定范围/保留绑定冲突校验、新阴影绑定位于保留高区间、v1 package 合成绑定表兼容、binding 21 自定义纹理仍可用。
- GPU 集成测试：
  - `render_shadow_basic`（基础方向光阴影）
  - `render_shadow_alpha`（alpha cutout）
  - `render_shadow_csm`（4 级联 + resize）
  - `render_shadow_debug`（CascadeTint / AtlasPreview + resize）
  - `render_shadow_spot`（聚光阴影）
  - `render_shadow_point`（点光 cube-array 阴影；不支持设备自动 skip）
  - `render_shadow_multi`（方向光 + 聚光 + 点光同帧）
  - `render_shadow_pcss`（PCSS 半影对比、默认 PCF 语义、resize）
  - `render_shadow_skinned`（蒙皮网格投射阴影）
  - `render_shadow_culling`（逐级联裁剪与可见性）
- 静态/资产校验：`asset_validation`（材质包绑定元数据、内置 SPIR-V 存在性）、`no_qt_check`。
- 视觉回归：`visual_regression` 与 38 个 model golden 保持不变。

单独运行示例：

```powershell
ctest --preset vs2022-debug -R "render_shadow_(basic|alpha|csm|debug|spot|point|multi|pcss|skinned|culling)" --output-on-failure
# 直接运行单个可执行文件（从仓库根目录）
.\build\verification\Debug\render_shadow_csm.exe
```

### 材质/着色器重新生成流程

修改 `code/shaders/material/*.glsl`（例如 `shadow.frag`）或 `code/shaders/material.frag`、材质 `.mat` 后，需要重新生成并提交 `code/shaders/spv/material/materials.zmat`：

```powershell
# 从仓库根目录执行；glslc 来自 VULKAN_SDK 或 PATH
$mats = Get-ChildItem code/shaders/materials/*.mat | Sort-Object FullName | ForEach-Object { $_.FullName }
python tools/compile_material.py `
  --shader-root code/shaders `
  --output code/shaders/spv/material/materials.zmat `
  --glslc "$env:VULKAN_SDK\Bin\glslc.exe" @mats
```

然后重新配置 `tests/` 以刷新 `build/verification/test_assets`（CMake 在配置阶段复制 `code/shaders` 与 `tests/fixtures`）：

```powershell
cmake --preset vs2022
```

引擎内置 pass 单着色器（`shadow.vert`、`shadow_skin.vert`、`shadow_vc.vert`、`shadow_skin_vc.vert`、`shadow.frag`、`shadow_debug.frag` 等）可以用 `tools/gen_shader.py` + `glslc` 生成（skin/VC 变体分别加 `-D SKINNING` / `-D VERTEX_COLOR`），输出位于 `code/shaders/spv/`。`tests/fixtures/shaders/spv/material/materials.zmat` 是 v1 兼容夹具，**不要**用新的 v2 产物覆盖它。

## 8. 已知限制与非目标

- 不包含静态阴影缓存（static shadow cache）、屏幕空间接触阴影（SSCS）、光线追踪阴影、时序/降噪 PCSS。
- 方向光仅支持单个 primary shadow light 的 CSM；多个启用阴影的方向光只有第一个生效（按灯光顺序确定）。
- 聚光/点光不支持逐灯光视锥裁剪（共享完整投射者列表）；只有方向光按级联做投射者 AABB 视锥裁剪。
- 每灯光 `ShadowSettings::resolution` 目前是预留字段，尚未实现独立分辨率；实际分辨率来自 `RendererConfig` 全局配置。
- 点光 cube-array 阴影需要 `imageCubeArray`。在没有该 feature 的设备上：
  - 渲染器会警告并禁用点光阴影 pass 与提取，主 pass 不绑定点光阴影描述符；
  - 但当前材质 SPIR-V 是统一的，仍静态包含 `samplerCubeArrayShadow`/`samplerCubeArray` 声明（SPIR-V `ImageCubeArray` capability）。若某些驱动/验证层在 shader module 创建阶段强制检查该 capability，可能仍需要为无 cube-array 设备编译独立材质变体；这是已知后续工作。本仓库测试环境支持 `imageCubeArray`，相关 GPU 测试按正常路径验证。
- 阴影图分辨率上限钳制为 8192；`ShadowSettings::resolution` 等非有限/负值参数在打包时做安全归零，但极端的相机 near/far 组合只会得到安全的单级联回退，不会生成合理的高精度阴影。
- Android 平台路径/资产布局未在本轮做真机或 NDK 验证；仅保持代码可编译的跨平台结构。
- 透明材质仅在 `alpha_mask`（如 glTF `MASK`）时投射阴影；纯混合透明材质不投射阴影。
- 阴影调试模式当前只有 `Off` / `CascadeTint` / `AtlasPreview`；非法值会被归一化为 `Off`。
