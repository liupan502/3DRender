# 03 RenderWorld 与 GPU 资源解耦

本篇说明如何把渲染器从“直接遍历并修改 Scene”改为“消费只读 RenderWorld”，并用 renderer 持有的 `RenderResourceRegistry` 管理 GPU 资源，同时让 `View` 的相机、视口和输出目标真正参与渲染。

## 重构前的问题分析

| 旧现象 | 根因 | 实际影响 |
| --- | --- | --- |
| pass 在录制时遍历 `Scene` / `LightManager` | Scene 和渲染执行强绑定 | 每个 pass 重复遍历场景，难以统一排序、剔除或复用 |
| GPU 缓存使用 `const sg::Node*/Material*/Texture*` 原始指针作为 key | 资源身份依赖对象地址 | 节点移动、删除、重建或复制时容易留下悬空/陈旧状态 |
| 渲染期间修改 Scene | 上传标记、动态 mesh 计数、skin 上一帧矩阵写回组件 | 渲染器改变场景状态，多 View、重复渲染和测试都不稳定 |
| `View` 的 camera / viewport / render target 基本未被使用 | 渲染器总是读取 Scene 的 active camera，并总是输出到 swapchain | 多相机、离屏渲染、编辑器视口无法支持 |
| 每次提取都直接共享场景组件 | 没有渲染快照边界 | 渲染线程/多 View 缺乏稳定输入，后续并行化困难 |
| 资源清理依赖“每帧手工对比场景数组” | 没有统一活跃 ID 集合和 registry | 删除对象后 GPU 资源生命周期容易失控 |

旧结构可以工作，但渲染数据流是“Scene → 各 pass 自行读取”，没有中间抽象。这会导致 pass 逻辑、GPU 资源缓存、场景状态三者互相耦合。

## 引入的新概念

### 1. RenderWorld

`RenderWorld` 是每帧、每个 View 的只读渲染快照，包含：

- `CameraSnapshot`：view 矩阵、投影矩阵、相机位置、是否有效。
- `LightSnapshot`：方向光、点光、聚光、环境光纹理和球谐参数。
- `DrawItem` 列表：每项的 node/mesh/material/skin/texture 稳定 ID、版本、世界矩阵、可见性、渲染侧和是否透明。
- 分组结果：`opaque_items`、`transparent_items`、`double_sided_transparent_items`。
- `MeshSnapshot`、`MaterialSnapshot`、`SkinSnapshot`、`TextureSnapshot`：渲染所需的参数快照和版本。
- 当前活跃对象 ID 集合及查找表。

它不负责创建 GPU 资源，也不修改 Scene。

### 2. RenderWorldExtractor

`RenderWorldExtractor` 负责从 `Scene` 和当前 View 提取快照：

- 相机优先使用 View 指定的相机，否则回退 Scene active camera。
- 按 View 的 viewport 计算相机 aspect。
- 一次遍历收集灯光、材质、skin、mesh、纹理和 draw item。
- 对每个对象记录稳定 ID、内容版本和每帧 hash，供后续判断变化。
- 同时生成 opaque/transparent 分组，降低 pass 重复遍历成本。

### 3. RenderResourceRegistry

`RenderResourceRegistry` 是 renderer-owned 的 GPU 资源缓存，核心身份从场景指针改为稳定 ID：

| 资源类型 | 对应 GPU 状态 |
| --- | --- |
| Mesh | vertex/index buffer、索引格式、顶点布局、动态 mesh per-slot 状态 |
| Texture | RHI texture、sampler、创建信息、版本 |
| Node | node UBO、descriptor set、上一帧世界矩阵 |
| Material | PBR UBO、fragment UBO、custom param UBO |
| Skin | palette UBO、上一帧 palette |
| Light | directional/point/spot/light globals/SH 缓冲 |
| Descriptor | 按 node + pipeline 管理的 descriptor set |

Registry 的接口分为：

- `prepare(world)`：清理已移除对象、上传变化资源、刷新 uniform 数据。
- `commit_frame(world)`：提交上一帧世界矩阵等 per-frame 历史状态。
- 查询接口：按 ID 获取 mesh draw info、texture、descriptor、UBO 等。

### 4. View-driven output

`engine::View` 不再只是场景容器：

- `set_camera(...)` 决定本次渲染使用的相机。
- `set_viewport(...)` 决定 aspect 和有效 viewport。
- `set_render_target(...)` 可将最终输出重定向到 RHI render target，而不是 swapchain。
- 没有显式 camera 时回退 Scene active camera。
- 没有显式 viewport 时，从输出目标或 swapchain 尺寸推导。

## 解决方案

![RenderWorld 数据流](diagrams/render-world-flow.svg)

### 数据流

```text
Scene（引擎状态）
   │  scene->update() / scene->pre_frame()
   ▼
RenderWorldExtractor（每帧 / 每 View）
   │  稳定 ID、version、快照
   ▼
RenderWorld（只读）
   ├──────────────► Pass Modules（录制 draw）
   │
   └──────────────► RenderResourceRegistry
                       prepare / commit_frame
                       │
                       ▼
                     rhi::RHI 资源与 draw
```

Scene 仍然是引擎数据源：层级变换、动画、材质参数由 Scene/组件维护。渲染器只读取这些数据并构建快照，不改写组件状态。

### 资源准备与提交

1. `Renderer::render(view)` 先执行 `scene->update()` 和 `scene->pre_frame()`。
2. 确定本次 View 的 camera 和 viewport，提取 `RenderWorld`。
3. `begin_frame()` 后调用 `registry->prepare(render_world)`：
   - 根据 active ID 集合清理已移除的 mesh/material/skin/texture。
   - 对静态 mesh 按版本检查是否需要重新上传。
   - 对动态 mesh 按当前 frame slot 更新 vertex/index buffer。
   - 刷新材质 UBO、light 数据、skin palette。
   - 通过 AssetManager 和 upload queue 准备资产纹理并 flush 上传。
4. RenderGraph 执行各个 pass，pass 通过 ID 从 registry 获取资源，而不是直接访问 Scene 组件。
5. 帧结束后调用 `registry->commit_frame(render_world)`，保存下一帧需要的上一帧状态。

### Scene 不再被渲染器修改

旧渲染器会在渲染路径中回写：

- 动态 mesh 的 `mark_uploaded()` / `set_indice_count()` / `set_index_format()`。
- `Skin` 的上一帧矩阵 `_pre_mats` 和 `_has_pre_joints`。

新结构把这些运行态迁移到 `RenderResourceRegistry`：

- 动态 mesh 的 slot 状态、容量和索引数量由 registry 持有。
- skin 的当前 palette 和上一帧 palette 由 registry 持有。
- Scene 只保留资源内容本身和库存在。
- `Skin::reset_pre_joints()` 为 API 兼容保留，但不再驱动 registry 的历史状态。

### View 相机、视口和离屏输出

- `render(view)` 使用 `view.get_camera()`，没有时回退 scene active camera。
- aspect 使用 View viewport；viewport 为空时根据输出目标或 swapchain 推导。
- `view.get_render_target()` 存在时，最终输出 pass 写入该 target。
- 使用离屏 target 时，会额外将 acquire 到的 swapchain 纹理通过 `Undefined → Present` 转换，保证 present 的 layout 合法。
- 渲染器可以在同一帧/多个调用中顺序渲染多个 View，分别使用不同相机、viewport 或 target。

## 迁移与兼容

- `RenderCache` 保留为兼容 typedef/别名，但实现已经由 `RenderResourceRegistry` 承担。
- Demo、Android 和现有测试仍可通过 `View::set_scene`、`Scene::get_active_camera` 使用。
- TAA/ColorGrading/Light 等 pass 改为消费 `RenderWorld` 和 `RenderFrameContext`。
- 新增本地测试覆盖：
  - RenderWorld 提取和版本变化。
  - Scene 不被渲染器修改。
  - View camera 选择和离屏 render target。
  - 顺序多 View 渲染与资源清理。

## 验证结果

- `render_smoke`、`render_resize`、`render_views`、`render_uploads` 等 GPU 测试通过。
- `render_views` 验证了 View 相机、离屏 target、多 View 和场景非修改语义，Vulkan validation clean。
- `RenderWorld` 单元测试通过（提取、版本、移除清理等）。
- 默认场景输出和视觉 golden 保持不变。

## 已知边界

- 当前每个 View 仍会完整提取一份 RenderWorld，尚未做增量 dirty 提取、视锥剔除或并行提取。
- `RenderWorld` 中的资源快照仍暂时持有 Scene 组件的 `shared_ptr` 作为“瞬时读取入口”，但资源身份和 GPU 缓存已经改为稳定 ID。
- 离屏 target 会复用 swapchain 尺寸的中间图资源；中间资源尺寸策略仍需后续按 target 尺寸重构。
- 在多个不同输出 target 之间频繁切换会导致 output pass 的 pipeline 因 render pass handle 变化而重建；当前已通过安全退休旧 pipeline 保证 validation clean。
