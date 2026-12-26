# 02 渲染管线模块化与 RHI 边界收口

本篇说明如何移除渲染器内部硬编码的 pass 构建方式，引入声明式 pass module 和 pipeline profile，同时把新渲染路径从旧的 Vulkan 包装层统一迁移到 RHI 边界。

## 重构前的问题分析

| 旧现象 | 根因 | 实际影响 |
| --- | --- | --- |
| `Renderer::Impl` 直接硬编码 main、bloom、color grading、output 的创建流程 | 渲染图是命令式代码，而不是声明式模块 | 新增/删除/调整 pass 都要修改 Renderer 核心代码 |
| pass 通过 `map<string, vector<shared_ptr<RendererInterface>>>` 注册，再用 `dynamic_pointer_cast` 找具体 renderer | 缺少类型化的 pass module 边界 | 运行时查找脆弱，pass 依赖和生命周期不清晰 |
| 每个 pass 自己持有 pipeline manager、资源状态和部分渲染配置 | pass 既声明图资源，又管理 GPU 对象 | 资源所有权分散，多个 pass 之间难以复用缓存 |
| 新旧两套资源路径并存 | RenderGraph 已部分使用 RHI，但 pass 仍会拿 `RenderPass`、`Framebuffer`、`ImageView` 等旧包装 | 同一功能需要维护两套接口；公共头文件甚至暴露 Vulkan 类型 |
| `core::Pipeline` 同时保留旧 Vulkan 创建路径和新的 RHI 路径 | 历史迁移未清理 | 代码路径分叉，容易出现“看起来调用了 RHI，实际仍走旧路径”的问题 |
| `RendererInterface`/`RenderFrame` 等对象承担多重角色 | 没有区分“pass 描述”“pass 执行上下文”“GPU 资源状态” | 模块复用困难，单测也很难隔离 |

核心问题不是“缺少一个 pass 基类”，而是缺少明确的 pass 边界：谁声明输入输出、谁创建资源、谁拥有 GPU 状态、Renderer 如何只选择一组管线配置。

## 引入的新概念

### 1. RenderPassModule

`RenderPassModule` 表示一个可复用的渲染 pass 模块，职责是：

- 向 `FgRenderPass` 声明输出附件、采样输入和其他资源需求。
- 准备和录制具体绘制命令。
- 消费统一的 `RenderFrameContext`（RenderWorld、资源 registry、RHI、pipeline cache 等）。

它不再通过 `RendererInterface` 的隐式注册表被查找，也不再把旧 `RenderPass`/`Framebuffer`/`ImageView` 暴露给上层。

当前主要模块包括：

- `LightRenderer`：主场景渲染 pass，声明颜色、速度、深度附件和 MSAA resolve。
- `BloomDownSampleRenderer` / `BloomUpSampleRenderer`：4 级降采样和升采样。
- `ColorGradingRenderer`：颜色分级。
- `QuadRenderer`：最终输出到 swapchain 或离屏 target。
- `TaaRenderer`、`SkyRenderer` 等作为扩展模块保留编译，但默认 profile 不启用。

### 2. PipelineProfile

`PipelineProfile` 是“渲染器选择哪种渲染管线组合”的配置层：

- `RendererConfig::profile` 指定 profile 名称。
- `PipelineProfile` 根据配置和上下文创建 pass module，并把它们挂到 RenderGraph。
- 上下文包含 swapchain 信息、sample count 等构建参数。
- Renderer 不再自行拼装 main/bloom/grading/output 的函数调用链。

默认 profile 保持与旧结构相同的 pass 集合；未知 profile 会在初始化时失败，而不是静默退化。

### 3. Pass GPU State

`FgRenderPass` 持有 `PassGpuState`，用于存放该 pass 的：

- `Pipeline`
- `DescriptorSet`
- `Sampler`（如需要）

RenderGraph 持有 render target 和 pass 计划；pass 持有自己的 GPU 状态。这样资源创建、缓存和销毁都围绕图和 pass 的边界进行。

### 4. RHI-only pass 接口

`PassResources` 和 pass 执行上下文只暴露 RHI 资源类型，例如：

- `rhi::TextureRef`
- `rhi::RenderTargetRef`
- `rhi::RHI*`

公共渲染头不再直接包含 Vulkan 实现头，也不再暴露 `VkPipeline`。

## 解决方案

![声明式渲染管线与 Pass 模块](diagrams/pipeline-modules.svg)

### 从硬编码到声明式

重构后的构建流程：

```text
RendererConfig::profile
        │
        ▼
PipelineProfile
        │  创建模块、配置采样/尺寸
        ▼
RenderPassModule[]
        │  add_color_output / add_texture_sample / add_depth...
        ▼
FgRenderPass / RenderGraph
        │  编译排序、分配资源、缓存 pass GPU state
        ▼
Pass Module prepare / execute
```

具体变化：

1. **Renderer 只选择 profile**
   - `Renderer::init` 解析 `RendererConfig::profile`，创建对应 `PipelineProfile`。
   - `rebuild_graph` 只负责把 profile 应用到新 RenderGraph，不再调用一组 `add_main_pass()`、`add_bloom_pass()` 等硬编码辅助函数。

2. **Pass 模块显式声明资源**
   - 每个模块在声明阶段加入输出附件和采样输入。
   - 资源名只作为图内部标识；图编译阶段生成 pass 依赖、layout、池计划和 render target。
   - 默认 profile 的 pass 集合仍然完整保持旧行为。

3. **Pass 执行统一上下文**
   - `FgRenderPass::prepare` / `execute` 调用模块的对应接口。
   - 上下文提供 RenderWorld、RenderResourceRegistry、PipelineCache、CameraInfo、帧号和 RHI 指针。
   - pass 不再保存跨 pass 的场景遍历缓存或独立的旧渲染管理器。

4. **Pass 状态归图所有**
   - pipeline/descriptor/sampler 放在 `FgRenderPass` 的 GPU state 中。
   - RenderTarget 由 RenderGraph 按 frame slot / swapchain image 缓存。
   - 图重建时 pass GPU state 和 render target 随之清理。

### 清理旧 RHI 双栈

除了 pass 结构，重构同时收口旧的 Vulkan 包装路径：

- 删除 `Pipeline` 中未使用的 `vkCreateGraphicsPipelines` 旧路径，公共 `pipeline.h` 不再依赖 `rhi/vulkan/vulkan_pipeline.h`。
- 移除 `VkPipeline` 等原始 Vulkan 类型在公共渲染头的暴露。
- 从主路径删除旧 `RenderPass`、`Framebuffer`、`ImageView` 包装及 `RenderFrame`。
- 删除 `RendererInterface` 字符串注册/动态转型路由。
- 移除仅被旧路径使用的 `CreatePipelineFunc` 参数与 `RendererInterface` 注册逻辑。
- 保留平台、设备、上下文和 swapchain 的底层封装，因为 Vulkan 后端仍需要它们完成实例、队列和呈现管理。

### 默认行为保持不变

- 默认 profile 仍产生 main pass + 4 级 bloom down + 4 级 bloom up + color grading + output。
- 不默认启用 TAA/shadow。
- 默认画面没有变化，视觉 golden 没有更新。
- `TaaRenderer`、`SkyRenderer` 等保留新接口实现，但只作为扩展模块，不参与默认 profile。

## 验证结果

该方向验证了：

- `render_smoke`：默认 profile 连续帧渲染。
- `render_resize`：MSAA / resize 下图重建。
- 视觉/模型回归：默认输出无变化。
- 单元测试：pass 图编译、资源声明和 culling/layout 行为通过。
- 最终 Debug / Release CTest 均通过；Vulkan 默认 validation clean。

## 已知边界

- 当前公开 profile 仅支持默认配置；新增 profile 需要按 `PipelineProfile` 机制注册。
- TAA/shadow 等模块只是保留编译的扩展，未形成默认启用的完整特性。
- 旧 `core::RenderContext` / `Device` / swapchain 等后端对象仍存在，它们属于 Vulkan 后端支撑层，不在本方向的移除范围。
- RenderGraph 编译仍以纹理资源为主；buffer 资源和自动同步规划是后续方向。
