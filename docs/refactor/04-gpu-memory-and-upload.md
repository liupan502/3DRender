# 04 GPU 内存与批量上传

本篇说明如何将资源分配统一到 VMA，把逐次同步的 staging + 单命令上传改为可复用 staging ring 和批量提交，并将上传与 2 帧 in-flight、延迟释放、transfer queue 整合。

## 重构前的问题分析

| 旧现象 | 根因 | 实际影响 |
| --- | --- | --- |
| 每个 buffer 单独调用 `vkAllocateMemory` | buffer 没有接入 VMA，且统一申请 host-visible/coherent 内存 | 大量小分配、显存碎片、设备本地内存利用不足 |
| 纹理上传每次新建 staging buffer | `update_data` 每次调用独立创建临时 buffer | 上传频繁时产生大量临时分配和释放 |
| 上传通过 `execute_single_cmd` 提交 | 单次命令录制后立即提交 | 每个 layer/face 或资源更新都有命令提交开销 |
| `Queue::submit_cmd` 内部调用 `vkQueueWaitIdle` | 上传完成依赖整队列空转 | 上传阻塞 GPU，打断正在执行的帧，破坏 2 帧 in-flight 的并发收益 |
| 资源上传发生在 `Renderer::render` 帧内 | Registry/场景资源准备直接同步上传 | 首帧和加载新模型时容易出现明显卡顿 |
| 上传、资源状态、swapchain 重建分散处理 | 没有统一上传调度与同步边界 | 容易遗漏 barrier、layout 或资源退休时机 |

整体目标是：**上传不再是“一个资源一次同步操作”，而是“在正确的帧和队列上批量完成的工作”。**

## 引入的新概念

### 1. VMA 统一分配

Buffer 和 image 都通过 VMA 分配：

- `Static` 资源优先 device-local。
- `Dynamic` / `UniformBuffer` / `HostVisible` / 需要 CPU 写入的资源使用 host-accessible 内存。
- `Readback` / `Staging` 使用对应的 staging/读回用途标志。
- Buffer 保留映射语义，但通过 VMA map/unmap/flush 管理。

`VulkanBuffer` 不再维护自己的 `VkDeviceMemory`，而是持有 VMA allocation；析构时进入现有 retire queue。

### 2. UploadManager

`VulkanUploadManager` 负责把资源上传请求攒批并提交：

- **staging ring**：按帧槽维护可复用的 staging buffer；同步路径也有独立 ring。
- **pending upload 列表**：记录 buffer copy、image copy、mip blit、layout transition 和 barrier。
- **批次类型**：纯 copy 可以走 transfer queue；需要 blit 或更新已入队资源的请求回退到 graphics frame command buffer。
- **同步对象**：使用 fence/semaphore 协调 transfer queue 与 graphics queue。
- **flush**：`flush_uploads(wait)` 将当前批次提交；必要时等待完成。
- **退休**：被替换的 staging ring 和旧资源延迟释放。

相关 RHI 接口下沉为：

- `queue_update_buffer(...)`
- `queue_update_texture(...)`
- `flush_uploads(...)`

旧的 `update_buffer` / `update_texture` 保留为兼容同步包装，但生产渲染热路径使用队列接口。

### 3. Transfer Queue 与 Graphics Queue 协作

`PhysicalDevice` / `Device` 发现并创建独立 transfer queue（如果设备支持）：

- 纯 copy 批次提交到 transfer queue，并用 semaphore 让 graphics 帧等待。
- 包含 blit/mip 生成、或更新当前在途资源的批次，回退到 graphics frame command buffer。
- 混合了 copy-only 和 blit 的批次目前整体回退 graphics queue，以保证正确性（保守实现）。
- 资源创建时在队列族之间使用 concurrent sharing（支持时），简化跨队列所有权转移。

### 4. 上传与帧生命周期的关系

```text
Registry 准备 / AssetManager pump
        │
        ▼
queue_update_buffer / queue_update_texture
        │
        ▼
VulkanUploadManager（staging ring + pending records）
        │
        ├── copy-only → Transfer Queue ──semaphore──┐
        │                                           │
        └── blit/回退 → Graphics Frame Cmd Buffer ◄─┘
                        │
                        ▼
                  GPU Resource (VMA)
```

- 资源创建后可立即入队，首次绘制前通过 `flush_uploads` 和帧提交保证可见。
- swapchain 重建、shutdown 前先等待 idle、flush 并清退 staging/旧资源。
- 被替换的 staging buffer 通过 retire queue 延迟释放，避免在途命令引用。

## 解决方案

![GPU 内存与批量上传管线](diagrams/upload-pipeline.svg)

### 1. Buffer 分配迁移

`VulkanBuffer` 的主要变化：

- 用 `vmaCreateBuffer` 替代 `vkCreateBuffer` + 独立 `vkAllocateMemory` + `vkBindBufferMemory`。
- 按 usage 选择 VMA memory usage 和 flags，不再所有 buffer 都强制 host-visible。
- `get()` 仍返回 `VkBuffer`；映射/写入仍通过 VMA 管理。
- 析构回调改为通过 VMA 销毁，并进入延迟释放队列。

### 2. 纹理上传路径

`VulkanTexture` 的同步 `update_data` 逻辑被改写为可批量记录的 `record_upload`：

- 支持单层、多层、cubemap face 的 COPY。
- 支持 `generated_mip_map` 的多级 blit 和连续 layout transition。
- 正确处理 cube/array 的 extent、layer 计数和 subresource range。
- 上传时不再自行创建 staging buffer，而是从 UploadManager 的 staging ring 分配空间。
- 最终 layout 根据资源用途（颜色/深度/采样/传输）在录制阶段规划。

### 3. Registry / Renderer 集成

- 静态 mesh 的 vertex/index buffer 使用 `Static` usage 与 `queue_update_buffer`。
- 动态 mesh 每帧 slot 的 buffer 使用 host-visible VMA buffer 和队列更新。
- 纹理通过 `queue_update_texture` 批量入队。
- `Renderer::render` 在 registry prepare 后调用 `flush_uploads(false)`，确保首帧绘制前资源已按顺序提交。
- Pass 绘制前按需 flush pending uploads，避免读取尚未提交的资源。
- `UniformBuffer` 与 quad 等 pass 的临时 buffer 也使用新的上传接口。
- Swapchain 在无输出写入路径时增加 `Undefined → Present` 的同步处理，保证 present validation clean。

### 4. 兼容与淘汰

- `VulkanTexture::update_data` 不再走旧的 `execute_single_cmd` 同步路径（兼容 wrapper 最终也走新上传模型）。
- `Queue::submit_cmd` 不再位于渲染/上传热路径中。
- 旧的 `core::Buffer` 类仍保留其旧实现，但已不用于 RHI/renderer 热路径；保留仅为兼容旧引用。

## 验证结果

- `render_smoke`、`render_resize`、`render_views`：连续帧、resize、多 View 与离屏路径通过。
- `render_uploads`：覆盖同一帧多 buffer/texture 上传、mip 生成、cube/layer 上传、上传顺序与 staging ring 复用；默认 validation clean。
- `render_uploads` 在启用 synchronization validation 时也保持无上传路径 hazard。
- `render_smoke`、`render_resize`、`render_views`、`render_uploads`、`render_pipeline_cache`、`render_assets` 均通过默认 Vulkan validation。
- Debug / Release 全量 CTest 通过，视觉 golden 不变。
- Demo 构建并短时运行正常。

## 已知边界

- 混合 copy-only 与 blit-required 的批次目前整体走 graphics queue，而不是拆成 transfer + graphics 两个批次；这是正确性优先的保守策略。
- 全图 synchronization validation 仍会报告上传路径之外的既有 render-pass dependency hazard；上传路径本身已单独验证 sync-clean。
- `core::Buffer` 旧实现仍保留原始分配代码，但不在 RHI/renderer 主路径中使用。
- 上传批次合并策略、staging ring 大小和按资源类型分桶仍可进一步优化；当前优先保证正确性和确定性退休。
