# 01 帧生命周期与 RenderGraph 基础重建

本篇说明渲染器如何从“隐式单帧、资源随手创建/销毁”的旧结构，演进为明确的 2 帧 in-flight、swapchain 代际管理、延迟释放，以及由 RenderGraph 统一规划和持有渲染资源的结构。

## 重构前的问题分析

旧结构里，帧流程和资源生命周期没有形成清晰边界，主要问题集中在下面几个方面。

| 旧现象 | 根因 | 实际影响 |
| --- | --- | --- |
| 渲染循环和 pass 执行耦合在渲染器内部 | 渲染器同时承担窗口、swapchain、帧同步、资源创建和多 pass 调度 | 修改任意 pass 或 resize 逻辑都容易影响整条链路 |
| 没有明确的 frame slot | command buffer、UBO、descriptor、动态 buffer 往往共享同一份状态 | 第 N+1 帧可能覆盖第 N 帧仍在 GPU 上使用的数据 |
| 资源析构立即销毁 Vulkan 句柄 | buffer、texture、pipeline、render target 没有退休队列 | 在途命令可能引用已释放的 image view、buffer 或 descriptor |
| swapchain 重建直接发生 | 旧 swapchain 的 image view、render target 仍被图资源或 pass 持有 | 容易在 resize 或 `OUT_OF_DATE_KHR` 时触发 validation error 或崩溃 |
| RenderGraph 只做简单资源表 | 缺少 pass 排序、裁剪、资源生命周期、瞬态纹理池和自动 layout 规划 | 资源冗余、pass 依赖不明确、手工 layout 转换容易出错 |
| MSAA resolve、深度纹理、顶点布局等边缘路径缺少统一验证 | 资源信息（sample count、usage、stride 等）在多个层级分散传递 | `SC_COUNT_8`、resize、矩形节点等路径出现 validation 报错 |

这些问题在单帧、固定分辨率、简单场景下不一定明显，但一旦引入 2 帧 in-flight、窗口 resize、MSAA resolve 或后续 shadow/TAA， hazard 会迅速放大。

## 引入的新概念

### 1. 公开的 Renderer 生命周期

`zr::Renderer` 成为应用唯一需要驱动的渲染入口：

- `init(...)`：初始化平台、RHI、资源系统和初始渲染图。
- `render(view)`：推进一次完整帧，返回 `Ok`、`Skipped` 或 `Failed`。
- `request_resize(...)`：登记目标尺寸，由帧循环在安全时点执行 swapchain 重建。
- `wait_idle()` / `shutdown()`：显式同步与关闭。

旧的多 pass 渲染器、AVM 渲染器和全局纹理缓存被移除，应用不再直接持有多个 renderer 实例或自己编排 pass。

### 2. Frame slot 与 2 帧 in-flight

渲染器维护固定数量的帧槽（当前为 2）。每个槽拥有独立的：

- command buffer
- `in-flight` fence
- `image_available` semaphore
- 当前帧索引
- 由资源层分配的 per-frame 数据（UBO、descriptor、动态 mesh buffer 等）

CPU 可以比 GPU 领先一帧录制，但同一槽在再次录制前必须等待它上一次提交完成。

### 3. Swapchain generation 与 resize 状态

swapchain 不再只是一组随时可变的 image：

- `request_resize` 只记录目标尺寸并设置 dirty 标志。
- `begin_frame` 在安全时点执行实际重建。
- 重建后递增 generation；Renderer 观察到 generation 或 extent 变化后，重新构建依赖尺寸的 RenderGraph 资源。
- 遇到 `OUT_OF_DATE_KHR` 时本帧跳过，下一帧再重建资源，而不是在旧资源仍被引用时强行继续。

### 4. Deferred retire queue

GPU 资源析构时不再立即调用 `vkDestroy*`，而是调用 `defer_release(...)` 进入退休队列：

```text
资源析构 → 记录 release 回调 + 当前帧序列
        → 等待至少 2 个帧序列完成
        → collect_retired() 执行真正的销毁
```

swapchain 重建和 shutdown 时会先 `wait_idle()` 并清退队列，确保“释放旧资源”发生在“重建/退出”之前。

### 5. RenderGraph 编译与资源规划

RenderGraph 从“pass 资源字典”升级为带编译阶段执行器：

- **pass 排序**：基于资源写入/读取关系建立 DAG，检测循环依赖。
- **pass 裁剪**：从输出 pass 反向遍历，去掉不贡献最终输出的 pass。
- **资源生命周期**：计算每张图资源的首次/最后使用 pass。
- **瞬态纹理池**：生命周期不重叠、创建参数相同的资源复用同一个纹理槽。
- **自动 layout 规划**：为每个 pass 的输入/输出计算初始和最终 layout。
- **RenderTarget 所有权**：graph 持有 per-pass render target；swapchain pass 的 target 按 acquired image index 缓存。

## 解决方案

### 帧执行流程

![帧生命周期](diagrams/frame-lifecycle.svg)

每帧的核心顺序如下：

1. 如有未完成的 swapchain 重建请求，先处理重建并跳过当前帧，等待下一帧按新尺寸重建图资源。
2. 如果图尺寸或 swapchain generation 变化，重新构建并 bake RenderGraph。
3. 执行 Scene 的 `update()` 和 `pre_frame()`，再提取 `RenderWorld`。
4. `begin_frame()`：等待当前 slot 的 fence，收集退休资源，acquire swapchain image，重置并开始录制 command buffer。
5. Registry 准备本帧资源，flush 上传队列。
6. RenderGraph 执行 pass：
   - 准备资源输入和 render target。
   - 必要时执行纹理 layout transition。
   - 开始 render pass、执行 pass、结束 render pass。
7. `end_frame()`：提交 command buffer，更新 fence/semaphore 和帧序列。
8. `present()`：呈现图像；如果收到 `OUT_OF_DATE`/`SUBOPTIMAL`，标记 swapchain dirty。
9. 提交本帧的 per-node 历史状态（例如上一帧世界矩阵），推进帧计数。

### 2 帧资源隔离

渲染器确保同一帧内不同 slot 不会互相覆盖：

- **UBO**：按 `current_frame_index()` 分配物理 buffer，不再所有帧写同一块内存。
- **DescriptorSet**：为每个 slot 分配独立的物理 descriptor set，写描述符只影响当前帧。
- **动态 mesh**：按 slot 维护独立的 vertex/index buffer。
- **Pipeline / RenderTarget**：由 RenderGraph/pass 持有；swizzle 或 resize 时随图一起重建。
- **历史状态**：上一帧世界矩阵、skin palette 等由 registry 维护，而不是保存在 Scene 对象上。

### Swapchain 重建与清理顺序

resize 不是“立刻重建 swapchain”，而是遵循严格顺序：

```text
request_resize / OUT_OF_DATE
        │
        ▼
wait_idle（两帧都停止）
        │
        ▼
flush_retired（清退旧资源回调）
        │
        ▼
释放旧 swapchain 相关图资源 / image view
        │
        ▼
用 oldSwapchain 重建 swapchain
        │
        ▼
递增 generation，下一帧重建 extent 相关 RenderGraph 资源
```

这避免了旧 render target 持有已销毁的 swapchain image，也避免了重建后仍使用旧尺寸的中间纹理。

### 关键修复

重建过程中同步修复了几类边缘问题：

- 纹理创建参数正确携带 sample count，`SC_COUNT_8` 路径可用。
- 深度纹理只带深度 usage，不再错误附加 color attachment 标志。
- swapchain 重建时刷新最新的 surface capabilities，而不是复用旧能力。
- `RectNode` 补齐 normal 属性并使用正确顶点 stride，避免验证层报 descriptor/vertex input 错误。
- MSAA resolve attachment 由 RenderTarget 统一持有，不再依赖全局 framebuffer cache。

## 迁移与兼容

- 旧的 `MultiPassRenderer`、`AvmRenderer`、`TextureCache` 被删除。
- Demo、Android 应用和测试统一改为使用 `zr::Renderer`。
- 旧应用侧仍然可以通过 `NativeWindowHandle` 初始化；平台细节由后续的 PlatformContext 层承接。
- 帧 API 保持简单：应用只需要调用 `render(view)`，不需要直接操作 fence、swapchain 或 command buffer。

## 验证结果

该方向引入并持续验证了：

- `render_smoke`：验证连续帧渲染和 2 帧 in-flight。
- `render_resize`：覆盖 `SC_COUNT_8`、连续 resize、swapchain generation 变化。
- 帧图单元测试：pass 排序、裁剪、瞬态池、layout 规划、非法图拒绝。
- 最终 Debug / Release CTest 均通过；默认画面保持 golden 一致，Vulkan 默认验证层无错误。

## 已知边界

- 当前瞬态资源复用是纹理槽资源级复用，不是物理显存 aliasing。
- resize 仍会等待 idle 并重建整张图，适合当前场景规模；更高频 resize 可以进一步拆分按尺寸依赖的局部重建。
- RenderGraph 目前主要管理纹理资源，尚未统一管理 buffer 资源和完整自动同步；全图 synchronization validation 仍有历史 render-pass dependency hazard。
