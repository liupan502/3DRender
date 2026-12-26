# 05 材质绑定与 Pipeline 缓存

本篇说明如何用显式 `PipelineKey`、集中式 `PipelineCache` 和 `.zmat` v2 反射元数据，替代手写绑定号、位域变体 key 和每个 pass 自建 pipeline 管理器的旧模式。

## 重构前的问题分析

| 旧现象 | 根因 | 实际影响 |
| --- | --- | --- |
| `PipelineFeature` / `MaterialAbility` 用位域和布尔组合表达变体 | 管线状态没有显式结构 | key 难以哈希/调试，字段增加容易影响比较逻辑 |
| 绑定号硬编码在不同文件中（0、1、2、10…25） | shader、descriptor layout、renderer 各自维护一份约定 | 新增或调整绑定容易漏改，错误只能在 validation 或运行时发现 |
| `BaseDescriptorLayout` 针对 light/skin 等做特殊分支 | descriptor layout 不是由统一描述生成 | 特殊路径多，材质扩展困难 |
| 每个 renderer/pass 自己持有 `PipelineManager` | pipeline 缓存按 pass 分裂 | 相同管线无法复用，缓存统计和生命周期不统一 |
| `.zmat` 只携带有限的参数布局信息 | 编译期没有提取完整 binding/stage/push constant 元数据 | 运行时仍依赖手写 layout，包格式无法校验绑定变化 |
| 没有持久化 pipeline cache | 每次启动重新创建所有 `VkPipeline` | 启动耗时高，驱动优化的 pipeline cache 无法复用 |
| pipeline 创建与当前 render pass handle 强相关 | 旧 pipeline 在 render pass 变化时容易重建或需要额外管理 | 离屏/多 target 切换时产生不必要的 pipeline churn |

## 引入的新概念

### 1. PipelineKey

`PipelineKey` 是显式的管线状态描述，包含所有影响 pipeline 创建的关键字段：

- shader package、shader key、variant key、入口点
- descriptor layout id
- vertex input layout（binding/attribute）
- input assembly（topology、primitive restart）
- rasterizer（cull mode、front face、polygon mode 等）
- depth/stencil 状态
- blend 状态
- sample count
- render target 的 attachment 格式和数量
- subpass 编号
- push constant ranges

它提供稳定的相等判断和哈希，用于缓存查找与变体去重。

### 2. PipelineCache

`PipelineCache` 是渲染器作用域内的集中缓存：

- `PipelineKey → Pipeline` 去重。
- `DescriptorLayoutDesc → DescriptorLayout` 去重。
- 提供命中/未命中统计，便于测试和诊断。
- 可选的持久化 Vulkan pipeline cache blob：
  - `RendererConfig::pipeline_cache_path` 为空时关闭持久化。
  - 通过 RHI 的 `set_pipeline_cache_path` / `flush_pipeline_cache` 读写。
  - blob 缺失或损坏时自动回退，不影响启动。
- `PipelineManager` 缩减为兼容包装，不再承担独立的缓存职责。

### 3. 反射元数据与 `.zmat` v2

`tools/compile_material.py` 在离线编译时对每个材质变体做有效源码预处理，并提取：

- descriptor set / binding 名称、类型、stage、数量
- shader entry point 和 stage 元数据
- 材质参数块（`MaterialParams`）布局
- push constant ranges

这些信息与 manifest、SPIR-V 变体一起打包为 `.zmat` v2。运行时 `MaterialPackage` 负责：

- 解析 v2 元数据。
- 兼容旧 v1 package：如果缺少新元数据，可以合成旧版绑定表。
- 对参数布局/版本进行校验并返回明确错误。

### 4. 共享 shader layout 与统一 DescriptorLayout 构建

- 新增 `DescriptorLayoutDesc` / `DescriptorLayout`，由声明式描述生成 descriptor set layout。
- 新增 `shader_layouts` 集中描述引擎 pass 的共享布局（bloom、color grading、quad 等）。
- 渲染器通过名称/binding 元数据更新 descriptor，不再到处出现裸 binding 数字。
- Push constant 在 RHI 层得到统一支持，并用于 bloom 参数传递。

## 解决方案

![材质绑定与 Pipeline 缓存](diagrams/material-pipeline.svg)

### 编译期：从 shader 到 `.zmat` v2

```text
Shader 模板 / 材质源
        │
        ▼
tools/compile_material.py
  - 生成每个变体的有效源码
  - 调用 glslc 编译 SPIR-V
  - 提取 descriptor/binding/stage、参数布局、push constant
        │
        ▼
materials.zmat（v2）
  - manifest JSON
  - shader 表 / 参数表 / variant 表
  - 反射后的 binding / push constant 元数据
  - SPIR-V blob
```

编译脚本会针对 `lit / skin / env / vertex color` 等变体矩阵生成并被测试/回归使用；重复生成的结果保持确定性。

### 运行时：材质包到 PipelineCache

1. `MaterialPackage::load` 按 VFS 作用域加载和缓存 `.zmat`。
2. 材质加载时从包中读取 shader entry、variant 元数据和参数布局。
3. 绘制请求根据：
   - 材质状态（是否 lit、skin、env、transparent、cull mode 等）
   - 顶点布局
   - 当前 RenderTarget 的格式/数量/采样
   - pass 的 descriptor layout / push constant 范围
   组装 `PipelineKey`。
4. `PipelineCache::get_or_create` 按 key 查找；未命中时创建 RHI GraphicsPipeline。
5. Pipeline 创建时根据反射元数据生成/获取对应 DescriptorLayout，并绑定 RHI 管线。
6. 绘制时通过命名/binding 元数据更新 descriptor 和 push constant。

### 旧绑定路径的收口

- 主路径不再依赖 `PipelineFeature` 作为缓存身份，而是将其降为“输入状态 → PipelineKey”的转换层。
- 移除旧的 `get_pipeline_creator` / `QuadPipeline` / `BasePipeline` / `BaseDescriptorLayout` 主路径逻辑。
- 材质、LightRenderer、Bloom、ColorGrading、Sky、Quad 等统一走反射元数据和命名 binding 更新。
- Bloom downsample/upsample 的常量参数改为 push constant，shader 与 SPIR-V 同步重新生成。
- 旧的 v1 `.zmat` 仍可解析：运行时合成 legacy layout，保证已有测试夹具和旧包不被破坏。

## 迁移与兼容

- 重新生成并更新 `code/shaders/spv/material/materials.zmat`（v2）以及 bloom 相关 SPIR-V。
- `tests/asset_validation.py` 同步适配新包结构；新增本地单元测试覆盖：
  - `PipelineKey` 相等/哈希/稳定性。
  - `MaterialPackage` 新旧格式解析与非法布局。
  - pipeline cache 去重、统计与持久化 round-trip（本地 `render_pipeline_cache`）。
- 公共接口保持：Renderer 仍通过 `RendererConfig` 控制是否持久化 cache；MaterialPackage 的旧 API 保持可用。

## 验证结果

- 材质编译脚本重复生成结果一致，资产校验通过。
- `render_smoke`、`render_resize`、`render_views`、`render_uploads`、`render_pipeline_cache`、`render_assets` 通过默认 Vulkan validation。
- 全量 Debug / Release CTest 通过（最终基线 48/48）。
- 默认画面无变化，视觉 golden 未更新。

## 已知边界

- `PipelineKey` 目前包含格式、数量、sample count、subpass，但尚未包含 render pass 的 load/store/final layout 完整状态；当 render pass handle 变化时，底层 Vulkan pipeline 仍可能重建。
- 材质 shader 使用 `.zmat` 反射元数据；引擎内置 pass shader 使用集中的 `shader_layouts` 元数据，而不是生成到 `.zmat` 中。
- v1 package 仍通过合成的 legacy binding 表兼容；新材质应使用 v2 模板和编译脚本。
- 持久化 pipeline cache 默认关闭，需要显式设置 `pipeline_cache_path`。
