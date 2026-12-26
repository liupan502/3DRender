# 引擎重构说明

这组文档整理了近期对渲染引擎进行的一轮集中重构。目标不是增加新渲染特性，而是把旧的隐式状态、全局缓存和双套资源路径收拢成清晰的层次，同时保持默认渲染输出不变。

- 默认 profile 仍是 main pass + bloom + color grading + output。
- 视觉回归 golden 没有随重构更新。
- 所有 `tests/` 下的本地验证改动仍按约定保留在工作区，不随生产代码提交。
- 最终 Debug / Release CTest 基线为 **48/48 通过**。

## 当前整体架构

![引擎整体架构](diagrams/architecture-overview.svg)

当前渲染主链路可以概括为：

```text
Scene / engine::View
        │  update / pre_frame / extract
        ▼
RenderWorld（只读快照）
        │
        ▼
RenderPassModule + PipelineProfile
        │  声明资源与执行 pass
        ▼
RenderGraph + RenderResourceRegistry + PipelineCache
        │  资源准备、绘制命令、管线与描述符
        ▼
rhi::RHI + VulkanUploadManager
        │
        ▼
Vulkan Backend（Device / Queue / Swapchain）
```

场景数据的真实状态仍由 `Scene` 持有；渲染器不再直接遍历或修改 Scene，而是消费 `RenderWorld`。GPU 资源由渲染器侧对象持有，RHI 负责设备资源与上传，平台和文件访问由 `PlatformContext` / `VirtualFileSystem` / `AssetManager` 负责。

## 资源所有权

| 对象 | 负责什么 | 不再负责什么 |
| --- | --- | --- |
| `zr::Renderer` | 生命周期、帧调度、持有各子系统与子系统之间的协作 | 不再硬编码每个 pass 的创建过程 |
| `RenderWorld` / `RenderWorldExtractor` | 每帧/每 View 的只读渲染输入快照 | 不持有 GPU 资源；不回写 Scene |
| `RenderPassModule` / `PipelineProfile` | 声明 pass 输入输出、附件和质量配置 | 不直接管理 render target 的创建与销毁 |
| `RenderGraph` | pass 编译、裁剪、布局规划、瞬态纹理池、RenderTarget 和 pass GPU state | 不再使用旧 `RenderPass` / `Framebuffer` / `ImageView` 包装 |
| `RenderResourceRegistry` | 场景对象 ID 到 GPU 资源的映射、每帧准备与提交 | 不再使用场景原始指针作为长期缓存 key |
| `PipelineCache` | `PipelineKey` 到 pipeline 的去重、DescriptorLayout 去重、持久化缓存 | 不再由每个 pass 自建一套 pipeline 管理逻辑 |
| `rhi::RHI` / `VulkanUploadManager` | 帧同步、资源接口、VMA 分配、批量上传 | 不再在上传热路径里每次 `vkQueueWaitIdle` |
| `PlatformContext` / `VirtualFileSystem` / `AssetManager` | 窗口/Surface、文件访问、资产句柄、异步加载与 GPU 上传泵 | 不再依赖散落的静态全局路径和进程级材质缓存 |

## 六篇方向文档

| 文档 | 主题 | 重构前的主要问题 |
| --- | --- | --- |
| [01 帧生命周期与 RenderGraph](01-frame-lifecycle-and-render-graph.md) | 2 帧 in-flight、swapchain 重建、延迟释放、RenderGraph 资源规划 | 帧生命周期隐式、swapchain 与在途资源竞争、资源立即销毁 |
| [02 渲染管线模块化与 RHI 边界](02-render-pipeline-and-rhi-boundary.md) | 声明式 Pass Module/Profile、pass 拥有 GPU state、RHI 收口 | Renderer 硬编码 pass 图、旧/新资源双栈并存 |
| [03 RenderWorld 与 GPU 资源](03-render-world-and-gpu-resources.md) | 只读快照、稳定 ID/version、资源 Registry、多 View/离屏输出 | 渲染器直接遍历并修改 Scene、原始指针缓存、View 参数未生效 |
| [04 GPU 内存与批量上传](04-gpu-memory-and-upload.md) | VMA 统一分配、staging ring、transfer queue、批量上传 | 每个 buffer 独立分配、每次上传同步阻塞 |
| [05 材质绑定与 Pipeline 缓存](05-material-pipeline-bindings.md) | `.zmat` v2 反射元数据、显式 PipelineKey、集中式缓存 | 手写 binding 号、位域 key、每个 pass 自建 PipelineManager |
| [06 平台、资产与模型加载](06-platform-assets-and-model-loading.md) | Surface/PlatformContext、VFS、AssetManager、glTF 兼容性 | 全局静态文件状态、平台分支散落、同步加载、无资产句柄 |

## 共同设计原则

1. **Scene 是数据源，渲染器只读**
   - Scene 负责节点、组件、动画和引擎状态更新。
   - RenderWorld 是渲染层输入；渲染器不回写 Scene 组件。

2. **资源生命周期晚于最后一个引用帧**
   - 使用 2 帧 in-flight。
   - GPU 资源析构进入 retire queue，至少等待两个帧序列后释放。
   - swapchain 重建前等待 idle、清退旧资源，再重建 extent 相关资源。

3. **默认行为不变**
   - 默认 profile 保持原有 pass 集合。
   - 所有方向都要求默认画面与视觉 golden 一致。
   - TAA/shadow 等模块保留扩展接口，但未默认启用。

4. **平台和内容边界显式化**
   - 平台窗口、Surface、Android asset manager 由 `PlatformContext` 传入。
   - 文件读取统一走 `VirtualFileSystem`。
   - 材质包和资产句柄按上下文作用域管理，不再依赖进程级静态缓存。

## 验证与当前边界

### 已完成的验证

- Debug / Release 最终 CTest：**48/48 通过**。
- 覆盖单元测试、GPU 集成测试、默认黄金图像和模型视觉回归。
- 关键 GPU 测试：`render_smoke`、`render_resize`、`render_views`、`render_uploads`、`render_pipeline_cache`、`render_assets`。
- 默认 Vulkan validation 通过；上传路径的独立 synchronization validation 已清理干净。
- Demo 在 Debug/Release 下均构建并短时运行通过。

### 仍需注意的边界

- Android 平台路径已做源码适配，但本机没有可用 NDK，未做 Android 编译验证。
- 全图 synchronization validation 仍有历史 render-pass dependency hazard，属于后续 RenderGraph 自动同步方向。
- `AssetManager` 目前具备基础设施和测试覆盖，但生产场景加载器还没有完全迁移到异步资产路径。
- TAA/shadow 等 pass 尚未默认启用。
- RenderGraph 目前仍以纹理资源和字符串资源名为主，尚未覆盖 buffer 资源和完整自动同步。
- RenderWorld 仍然是每帧/每 View 的完整快照，尚未做视锥剔除、排序和实例化批处理。

## 配图生成方式

所有 SVG 由纯 Node.js 脚本生成，不依赖第三方 npm 包：

```powershell
node docs/refactor/diagrams/generate.mjs
```

生成结果位于 `docs/refactor/diagrams/`，可以直接在 Markdown 中通过相对路径引用。
