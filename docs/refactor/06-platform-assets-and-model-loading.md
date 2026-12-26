# 06 平台、资产运行时与模型加载

本篇说明如何把窗口/Surface 创建、文件访问和资产加载从全局静态状态中拆出，引入 `PlatformContext`、`VirtualFileSystem`、`AssetManager`，并同步完善 glTF 模型加载与渲染兼容性。

## 重构前的问题分析

| 旧现象 | 根因 | 实际影响 |
| --- | --- | --- |
| `FileHelper` 使用静态全局 `assert_base_dir` 和 Android `AAssetManager` | 文件系统依赖进程级全局变量 | 多上下文、测试隔离和平台切换困难 |
| `NativeWindowHandle` 同时有 `window` 和 `asset_manager`，但 RHI 初始化只拿到 `window` 裸指针 | 平台差异散落在 `#ifdef PLATFORM_ANDROID` / `PLATFORM_GLFW` 分支中 | Android asset manager 不能统一传入；RHI/Context 被平台细节污染 |
| `MaterialPackage` 使用进程级静态缓存 | 缓存不与 VFS、引擎实例或资产上下文绑定 | 不同资源根目录、测试或多实例之间可能互相污染 |
| `GltfNode` 构造时同步解析模型；纹理用 stb 同步解码 | 没有资产句柄、加载状态、异步任务和取消机制 | 首帧/场景切换卡顿；无法做加载进度、取消或热重载 |
| 资产没有稳定 ID/handle | 资源身份依赖 `shared_ptr` 场景对象或路径 | 依赖关系、引用计数、reload 和 GPU 上传状态难管理 |
| glTF 加载路径对真实模型兼容性有限 | 需要处理更多属性、材质、动画、纹理与文件布局 | 复杂模型容易加载失败或渲染异常 |

目标不是简单“把文件读写包一层”，而是建立一条可演进的资产链路：

```text
平台窗口/AssetManager → VFS → AssetManager → RenderResourceRegistry → UploadManager → GPU
```

## 引入的新概念

### 1. PlatformContext 与 Surface

- `platform::Surface`：平台窗口/surface 抽象，提供有效性、native handle 和平台类型。
- `platform::GlfwSurface` / `platform::AndroidSurface`：桌面 GLFW 与 Android `ANativeWindow` 实现。
- `platform::PlatformContext`：RHI/Context 启动所需信息：
  - `shared_ptr<Surface>`
  - Android asset manager（桌面为空）
  - 桌面 asset root
- 平台辅助函数集中处理：
  - 所需实例扩展
  - 创建 `VkSurfaceKHR`
  - 首选 swapchain 格式
  - 平台类型判断

`RenderContext` 和 `VulkanRHI::init` 接收 `PlatformContext`；原来散落在 RHI 中的平台 `#ifdef` 被移到 `platform/` 实现。

### 2. VirtualFileSystem

`VirtualFileSystem` 提供统一文件访问接口：

| 实现 | 适用场景 |
| --- | --- |
| `DirectoryFS` | Windows/桌面目录文件系统 |
| `AndroidAssetFS` | Android `AAssetManager` |

支持路径解析、内容读取、目录判断、目录创建、文件列表等操作。`FileHelper` 保留为兼容 façade，底层委托给当前默认/活跃 VFS，使旧调用方逐步迁移。

此外提供 `VirtualFileSystem::Scope`，便于在加载/测试期间显式建立当前 VFS 上下文；`MaterialPackage` 的缓存也从全局静态状态改为按 VFS 作用域管理。

### 3. AssetManager

`AssetManager` 是资产运行时：

- 稳定 `AssetId` 和 `AssetHandle`。
- 注册类型化 `Loader` 和 `Uploader`：
  - loader：从 VFS 读取并返回 CPU `AssetBlob`（字节 + 依赖路径）。
  - uploader：把 CPU 数据通过 RHI 上传为 GPU 状态。
- 异步 worker 任务队列，支持 `load_async`。
- 同步兼容路径 `load_sync`。
- 取消 `cancel`、显式 `reload`。
- 依赖声明和引用计数：
  - 外部引用 `external_refs`
  - 依赖引用 `dependency_refs`
  - 释放最后一个引用时确定性回收记录和 GPU 状态。
- `ensure_ready` / `wait_ready`：首次使用就绪保证。
- `pump_uploads`：对版本变化且未上传的资产执行 uploader，走 RHI 批量上传路径。
- `release_all_gpu` / `shutdown`：在 RHI 存活时按顺序释放 GPU/Cpu 资产。

### 4. 模型加载兼容性改进

同期对 glTF 加载做了较大兼容性增强，涉及：

- `GltfNode` 的 glTF 解析、节点/场景构建、mesh 与材质绑定流程。
- 顶点属性、索引格式、动画通道、纹理加载与缓存路径。
- 与 VFS/FileHelper/Asset 标识的衔接，为后续资产化加载留接口。
- 这些改进支撑了模型视觉回归测试（静态模型、非蒙皮动画、蒙皮动画）。

## 解决方案

![平台、VFS 与资产运行时](diagrams/platform-assets.svg)

### 启动与平台链路

1. 应用构造 `NativeWindowHandle`（window + asset_manager），或直接构造 `platform::PlatformContext`。
2. `Renderer::init` 通过 `make_platform_context(...)` 构造有效平台上下文。
3. Renderer 创建：
   - RHI，并把 `PlatformContext` 传给 `VulkanRHI::init` / `RenderContext`。
   - 基于上下文 asset root 或兼容 base dir 的 `VirtualFileSystem`。
   - 绑定该 VFS 的 `AssetManager`。
4. Vulkan 创建实例扩展、surface、swapchain 格式时调用平台辅助函数，不再在 RHI 内散落平台分支。

Demo 把 asset 根目录通过 `RendererConfig::asset_base_dir` 或平台上下文提供；Android `application.cpp` 构造包含 `AAssetManager*` 和 `ANativeWindow*` 的平台上下文。

### 文件访问迁移

- glTF/OBJ/纹理/材质/shader/引擎管线/code generator 等路径读取改为通过 VFS。
- 材质包加载支持 VFS-aware 路径；`MaterialPackage` 缓存由 `MaterialPackageCache` 管理，可 clear/erase/reload 和按 VFS 隔离。
- `FileHelper` 仍保留：
  - `set_assert_base_dir`、`set_asset_manager` 等旧 API 经默认/活跃 VFS 工作。
  - 旧场景加载器可以逐步迁移，不需要一次性重写所有调用方。
- 对多上下文或非主线程加载，推荐直接使用 `AssetManager` 或 VFS-aware 的 `MaterialPackage::load(vfs, path)`，避免依赖活跃 VFS 全局 façade。

### 资产加载与 GPU 上传

```text
AssetManager::load_async(path, type)
        │
        ▼
worker 线程执行 loader(VFS, path) → AssetBlob + dependency_paths
        │
        ▼
record Ready / version / revision
        │
        ▼
Renderer / RenderResourceRegistry 首次使用
        │  ensure_ready + pump_uploads
        ▼
uploader(RHI, id, version, blob) → GPU state
        │  内部使用 queue_update_buffer / queue_update_texture
        ▼
RHI UploadManager → 批量提交
```

- 纹理等资产把资产身份（如 `asset_id`）带入 `TextureSnapshot`/资源路径，registry 可在首次使用前确保对应资产就绪。
- `Renderer` 在帧内准备阶段泵送 pending uploads；关闭时先 `wait_idle`，再 `release_all_gpu`，最后关闭 RHI。
- AssetManager 的异步能力与方向 3 的批量上传管线衔接，避免 CPU 解码和 GPU 上传各自形成同步阻塞。

### 模型加载兼容性

- glTF 加载路径支持更多真实模型属性，并修复了网格/纹理/动画与文件访问相关问题。
- 测试资产从 Android assets 目录同步到测试环境，作为模型视觉回归单一来源。
- 已知当前渲染限制（见 `tests/visual/README.md`）：
  - glTF `alphaMode=BLEND` 和 metallic/roughness 纹理尚未接入当前渲染路径。
  - `SimpleSkin` 无 normal/纹理时使用合成默认 normal 和中性漫反射纹理。
  - 人物蒙皮基线反映当前蒙皮/节点变换行为；如后续修复蒙皮逻辑，需要重新生成相关 golden。
  - 不支持的压缩/纹理扩展（如 Draco/meshopt/KTX2/BasisU/WebP）在加载兼容性检查中被识别并报告。

## 迁移与兼容

- `NativeWindowHandle` 和 `Renderer::init(NativeWindowHandle, config)` 保持兼容；新增 `Renderer::init(PlatformContext, config)` 路径。
- `FileHelper` 保留为兼容 façade，旧调用方不强制一次性迁移。
- Demo 与 Android 应用调用点已适配平台上下文/asset base dir。
- 资产缓存从进程全局改为 VFS 作用域，避免多目录/多实例污染。

## 验证结果

- 本地新增测试覆盖：
  - VFS 路径解析、目录/内容读取。
  - `AssetManager` 句柄、引用计数、依赖、异步加载、取消、显式 reload、同步回退。
  - `render_assets`：资产加载到 GPU 上传路径集成。
- `render_smoke`、`render_resize`、`render_views`、`render_uploads`、`render_pipeline_cache`、`render_assets` 通过默认 Vulkan validation。
- 全量 Debug / Release CTest 通过（最终基线 48/48），视觉 golden 不变。
- Demo 构建并短时运行通过；资产校验脚本通过。

## 已知边界

- **Android 未编译验证**：本机没有可用的 Android NDK/SDK 工具链；`AndroidSurface`、`AndroidAssetFS` 和 Android application 调用点仅做了源码适配，未进行 Android 编译。
- **AssetManager 尚未完全接管生产加载器**：目前基础设施和测试已具备，部分旧场景加载器仍通过兼容 VFS façade 同步加载；后续可把 GltfNode/Texture/Material 加载进一步迁移到 `AssetManager` 的异步 loader/uploader 路径。
- **Reload 的 GPU 资源退休**：reloaded/retired 的旧 GPU 资产状态目前在 `release_all_gpu()`/shutdown（`wait_idle` 后）统一释放，而不是逐帧回收；对 2 帧 in-flight 是安全的，但会延迟释放被替换资源。
- **多上下文/线程注意**：旧加载器仍依赖活跃 VFS façade；非主线程或多上下文中建议显式持有 VFS/AssetManager。
- **热重载**：提供显式 reload API；自动文件监听/热重载未作为本轮默认能力实现。
