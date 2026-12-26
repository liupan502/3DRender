import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const outDir = path.dirname(fileURLToPath(import.meta.url));

const colors = {
  bg: '#f8fafc',
  ink: '#0f172a',
  muted: '#475569',
  blue: { fill: '#eff6ff', stroke: '#2563eb', text: '#1e3a8a' },
  teal: { fill: '#f0fdfa', stroke: '#0f766e', text: '#134e4a' },
  purple: { fill: '#f5f3ff', stroke: '#7c3aed', text: '#4c1d95' },
  amber: { fill: '#fffbeb', stroke: '#d97706', text: '#78350f' },
  green: { fill: '#f0fdf4', stroke: '#16a34a', text: '#14532d' },
  slate: { fill: '#ffffff', stroke: '#64748b', text: '#1e293b' },
  red: { fill: '#fef2f2', stroke: '#dc2626', text: '#7f1d1d' },
};

const markerColors = {
  '#475569': 'arrow-slate',
  '#2563eb': 'arrow-blue',
  '#0f766e': 'arrow-teal',
  '#7c3aed': 'arrow-purple',
  '#b45309': 'arrow-amber',
  '#16a34a': 'arrow-green',
  '#dc2626': 'arrow-red',
};

function esc(value) {
  return String(value)
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

function markers() {
  return Object.entries(markerColors).map(([color, id]) => `
    <marker id="${id}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">
      <path d="M 0 0 L 10 5 L 0 10 z" fill="${color}"/>
    </marker>`).join('');
}

function svg(width, height, title, subtitle, body) {
  return `<?xml version="1.0" encoding="UTF-8"?>
<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}" viewBox="0 0 ${width} ${height}" role="img" aria-label="${esc(title)}">
  <defs>
    ${markers()}
    <filter id="shadow" x="-10%" y="-10%" width="120%" height="130%">
      <feDropShadow dx="0" dy="3" stdDeviation="4" flood-color="#0f172a" flood-opacity="0.10"/>
    </filter>
  </defs>
  <rect width="${width}" height="${height}" fill="${colors.bg}"/>
  <text x="48" y="48" font-family="Segoe UI, Microsoft YaHei, Noto Sans SC, sans-serif" font-size="25" font-weight="700" fill="${colors.ink}">${esc(title)}</text>
  <text x="48" y="76" font-family="Segoe UI, Microsoft YaHei, Noto Sans SC, sans-serif" font-size="14" fill="${colors.muted}">${esc(subtitle)}</text>
  <g font-family="Segoe UI, Microsoft YaHei, Noto Sans SC, sans-serif">
    ${body}
  </g>
</svg>
`;
}

function box({ x, y, w, h, title, lines = [], tone = 'blue', dashed = false, muted = false }) {
  const c = colors[tone] || colors.blue;
  const dash = dashed ? ' stroke-dasharray="7 5"' : '';
  const opacity = muted ? ' opacity="0.72"' : '';
  const titleFill = muted ? colors.muted : c.text;
  const lineFill = muted ? colors.muted : colors.ink;
  const titleY = y + 27;
  const lineY = y + 48;
  const renderedLines = lines.map((line, i) =>
    `<text x="${x + 14}" y="${lineY + i * 18}" font-size="13" fill="${lineFill}">${esc(line)}</text>`
  ).join('');
  return `<g filter="url(#shadow)"${opacity}>
    <rect x="${x}" y="${y}" width="${w}" height="${h}" rx="12" fill="${c.fill}" stroke="${c.stroke}" stroke-width="1.8"${dash}/>
    <text x="${x + 14}" y="${titleY}" font-size="15" font-weight="700" fill="${titleFill}">${esc(title)}</text>
    ${renderedLines}
  </g>`;
}

function note({ x, y, w, h, text, tone = 'slate' }) {
  const c = colors[tone] || colors.slate;
  return `<g>
    <rect x="${x}" y="${y}" width="${w}" height="${h}" rx="10" fill="${c.fill}" stroke="${c.stroke}" stroke-width="1.3" stroke-dasharray="5 4"/>
    <text x="${x + 12}" y="${y + 24}" font-size="12.5" fill="${c.text}">${esc(text)}</text>
  </g>`;
}

function arrow(x1, y1, x2, y2, { color = '#475569', label = '', dashed = false, labelDx = 0, labelDy = -7, width = 2 } = {}) {
  const marker = markerColors[color] || 'arrow-slate';
  const dash = dashed ? ' stroke-dasharray="7 5"' : '';
  const mx = (x1 + x2) / 2 + labelDx;
  const my = (y1 + y2) / 2 + labelDy;
  const labelMarkup = label
    ? `<text x="${mx}" y="${my}" font-size="12" fill="${color}" text-anchor="middle" paint-order="stroke" stroke="#f8fafc" stroke-width="5" stroke-linejoin="round">${esc(label)}</text>`
    : '';
  return `<line x1="${x1}" y1="${y1}" x2="${x2}" y2="${y2}" stroke="${color}" stroke-width="${width}" marker-end="url(#${marker})"${dash}/>
    ${labelMarkup}`;
}

function writeSvg(name, content) {
  fs.writeFileSync(path.join(outDir, name), content, 'utf8');
}

// 1. Overall architecture
writeSvg('architecture-overview.svg', svg(1200, 780, '引擎整体架构（重构后）', '渲染数据流与资源所有权：Scene → RenderWorld → Passes → RenderGraph → RHI', `
  ${box({ x: 70, y: 112, w: 245, h: 86, title: 'Scene / engine::View', lines: ['节点、组件、动画、相机', 'camera / viewport / render target'], tone: 'blue' })}
  ${arrow(315, 155, 430, 155, { color: '#2563eb', label: 'update / extract' })}
  ${box({ x: 430, y: 112, w: 270, h: 86, title: 'RenderWorld', lines: ['每帧/每 View 只读快照', 'DrawItem、灯光、材质与资源 ID'], tone: 'teal' })}
  ${arrow(700, 155, 815, 155, { color: '#0f766e', label: '消费快照' })}
  ${box({ x: 815, y: 112, w: 315, h: 86, title: 'RenderPassModule + PipelineProfile', lines: ['声明 pass 输入/输出与配置', 'Renderer 只选择 profile'], tone: 'purple' })}

  ${box({ x: 70, y: 286, w: 270, h: 104, title: 'RenderResourceRegistry', lines: ['场景对象 GPU 资源', '稳定 ID + version', 'descriptor / UBO / buffer / texture'], tone: 'blue' })}
  ${box({ x: 390, y: 286, w: 300, h: 104, title: 'RenderGraph', lines: ['pass 编译、裁剪、布局规划', '瞬态纹理池与 RenderTarget 所有权', 'pass GPU state'], tone: 'purple' })}
  ${box({ x: 740, y: 286, w: 320, h: 104, title: 'PipelineCache', lines: ['PipelineKey / DescriptorLayout 去重', '消费 .zmat v2 反射元数据', '可选持久化 VkPipelineCache'], tone: 'green' })}

  ${box({ x: 70, y: 468, w: 270, h: 104, title: 'Platform / VFS / Assets', lines: ['Surface、PlatformContext', 'DirectoryFS / AndroidAssetFS', 'AssetManager：异步、取消、reload'], tone: 'amber' })}
  ${box({ x: 390, y: 468, w: 300, h: 104, title: 'rhi::RHI', lines: ['帧调度 / 2 frames in flight', '统一资源、draw、present 接口', 'UploadManager 批量上传入口'], tone: 'slate' })}
  ${box({ x: 740, y: 468, w: 320, h: 104, title: 'VulkanUploadManager', lines: ['staging ring + 批量 copy/blit', 'transfer queue（回退 graphics）', 'flush / fence / retire'], tone: 'teal' })}

  ${box({ x: 390, y: 640, w: 670, h: 90, title: 'Vulkan Backend', lines: ['Device / Queue / Swapchain / RenderTarget', '2 frames in flight 同步 · deferred retire · 批量上传 · PipelineCache'], tone: 'red' })}
  ${note({ x: 70, y: 640, w: 270, h: 90, text: '资源所有权：Renderer 持有 RHI、VFS、AssetManager、PipelineCache、Registry；RenderGraph 持有 pass 资源与 RenderTarget。', tone: 'slate' })}

  ${arrow(520, 198, 280, 286, { color: '#0f766e', label: 'prepare / commit_frame', labelDx: 10, labelDy: -4 })}
  ${arrow(970, 198, 970, 286, { color: '#7c3aed', label: 'pass 声明 / 执行', labelDx: 68 })}
  ${arrow(205, 468, 205, 390, { color: '#b45309', label: 'asset / VFS', labelDx: 48 })}
  ${arrow(690, 338, 740, 338, { color: '#16a34a', label: '管线', labelDy: -10 })}
  ${arrow(800, 390, 630, 468, { color: '#16a34a', label: 'pipeline', labelDx: 34, labelDy: -4 })}
  ${arrow(260, 390, 470, 468, { color: '#2563eb', label: 'GPU 资源', labelDx: -36, labelDy: 8 })}
  ${arrow(540, 390, 540, 468, { color: '#7c3aed', label: 'draw / RT' })}
  ${arrow(740, 520, 690, 520, { color: '#0f766e', label: '批量上传', labelDx: -52, labelDy: -10 })}
  ${arrow(540, 572, 540, 640, { color: '#475569', label: '提交命令', labelDx: 52 })}
  ${arrow(900, 572, 900, 640, { color: '#475569', label: '上传 / 提交', labelDx: 48 })}
`));

// 2. Frame lifecycle
writeSvg('frame-lifecycle.svg', svg(1200, 740, '帧生命周期：2 帧 in-flight 与延迟释放', 'CPU 录制、GPU 执行、swapchain 重建与资源退休的时间关系', `
  <text x="40" y="120" font-size="14" font-weight="700" fill="${colors.muted}">CPU 帧循环</text>
  ${box({ x: 90, y: 130, w: 235, h: 108, title: 'Frame N · slot 0', lines: ['等待 fence(slot 0)', '重置并录制命令', 'end_frame → submit'], tone: 'blue' })}
  ${arrow(325, 184, 365, 184, { color: '#2563eb' })}
  ${box({ x: 365, y: 130, w: 235, h: 108, title: 'Frame N+1 · slot 1', lines: ['等待 fence(slot 1)', '录制并提交', '两个帧槽并行'], tone: 'blue' })}
  ${arrow(600, 184, 640, 184, { color: '#2563eb' })}
  ${box({ x: 640, y: 130, w: 235, h: 108, title: 'Frame N+2 · slot 0', lines: ['等待 fence(slot 0)', '复用上一 slot 0 资源', '记录新的帧序列'], tone: 'blue' })}
  ${arrow(875, 184, 915, 184, { color: '#2563eb' })}
  ${box({ x: 915, y: 130, w: 225, h: 108, title: 'present()', lines: ['acquire / present', 'OUT_OF_DATE → 重建', 'SUBOPTIMAL 处理'], tone: 'purple' })}

  <text x="40" y="315" font-size="14" font-weight="700" fill="${colors.muted}">帧槽与 GPU 侧状态</text>
  ${box({ x: 90, y: 330, w: 340, h: 108, title: 'slot 0：持久化对象', lines: ['command buffer + in-flight fence', 'image_available semaphore', 'per-frame UBO / descriptor / dynamic buffer'], tone: 'teal' })}
  ${box({ x: 470, y: 330, w: 340, h: 108, title: 'slot 1：持久化对象', lines: ['command buffer + in-flight fence', '独立 per-frame 资源', '与 slot 0 互不覆盖'], tone: 'teal' })}
  ${box({ x: 850, y: 330, w: 290, h: 108, title: 'swapchain 状态', lines: ['extent / generation / image index', 'render target 由 RenderGraph 持有', '重建前等待 idle 并清理图'], tone: 'purple' })}
  ${arrow(185, 238, 185, 330, { color: '#0f766e', dashed: true, label: '绑定 slot', labelDx: 45 })}
  ${arrow(520, 238, 520, 330, { color: '#0f766e', dashed: true, label: '绑定 slot', labelDx: 45 })}
  ${arrow(940, 238, 940, 330, { color: '#7c3aed', dashed: true, label: '重建触发', labelDx: 48 })}

  <text x="40" y="500" font-size="14" font-weight="700" fill="${colors.muted}">资源退休</text>
  ${box({ x: 90, y: 515, w: 420, h: 112, title: 'deferred retire queue', lines: ['资源析构时 defer_release(...)', '至少等待两个帧序列后回收', '避免在途命令仍引用已销毁资源'], tone: 'amber' })}
  ${arrow(510, 571, 640, 571, { color: '#b45309', label: 'collect_retired' })}
  ${box({ x: 640, y: 515, w: 500, h: 112, title: 'swapchain 重建路径', lines: ['request_resize / OUT_OF_DATE_KHR', 'wait_idle → flush_retired → 释放旧图资源', '重建旧 swapchain → 新 generation → 重建 extent 相关资源'], tone: 'red' })}
  ${note({ x: 90, y: 660, w: 1050, h: 50, text: '核心约束：CPU 可以领先 GPU 一帧；资源销毁必须晚于最后一个引用它的帧完成，swapchain 重建必须发生在图资源释放之后。', tone: 'slate' })}
`));

// 3. Pipeline modules
writeSvg('pipeline-modules.svg', svg(1200, 700, '声明式渲染管线与 Pass 模块', '从 Renderer 硬编码 pass 到 Profile 选择、Pass 声明、RenderGraph 统一执行的边界', `
  ${box({ x: 450, y: 108, w: 300, h: 72, title: 'RendererConfig::profile', lines: ['"default" / 未来可扩展 profile'], tone: 'slate' })}
  ${arrow(600, 180, 600, 225, { color: '#475569' })}
  ${box({ x: 390, y: 225, w: 420, h: 86, title: 'PipelineProfile', lines: ['选择 pass 组合、采样与尺寸配置', '创建 RenderPassModule 并挂载到 RenderGraph'], tone: 'purple' })}

  ${arrow(470, 311, 175, 395, { color: '#7c3aed', label: 'main pass' })}
  ${arrow(560, 311, 435, 395, { color: '#7c3aed', label: 'bloom' })}
  ${arrow(640, 311, 695, 395, { color: '#7c3aed', label: 'grading' })}
  ${arrow(730, 311, 955, 395, { color: '#7c3aed', label: 'output' })}

  ${box({ x: 70, y: 395, w: 220, h: 104, title: 'LightRenderer', lines: ['主渲染 pass', '声明颜色/速度/深度附件', '消费 RenderWorld'], tone: 'blue' })}
  ${box({ x: 320, y: 395, w: 230, h: 104, title: 'Bloom Down / Up', lines: ['4 级 downsample', '4 级 upsample', '声明纹理采样与输出'], tone: 'teal' })}
  ${box({ x: 580, y: 395, w: 230, h: 104, title: 'ColorGradingRenderer', lines: ['颜色分级 pass', '采样 main / bloom', '输出 grading 纹理'], tone: 'amber' })}
  ${box({ x: 840, y: 395, w: 230, h: 104, title: 'QuadRenderer', lines: ['最终输出 pass', '写入 swapchain / 离屏 target'], tone: 'green' })}

  ${arrow(180, 499, 430, 560, { color: '#2563eb', label: '声明资源' })}
  ${arrow(435, 499, 530, 560, { color: '#0f766e', label: '声明资源' })}
  ${arrow(695, 499, 640, 560, { color: '#b45309', label: '声明资源' })}
  ${arrow(955, 499, 765, 560, { color: '#16a34a', label: '声明资源' })}

  ${box({ x: 390, y: 560, w: 420, h: 86, title: 'RenderGraph', lines: ['编译/裁剪/布局规划/瞬态池', '执行 pass；持有 RenderTarget 与 pass GPU State'], tone: 'purple' })}
  ${box({ x: 70, y: 560, w: 250, h: 86, title: 'FgRenderPass GPU State', lines: ['Pipeline / DescriptorSet / Sampler'], tone: 'blue' })}
  ${box({ x: 860, y: 560, w: 270, h: 86, title: '已移除的旧结构', lines: ['RendererInterface 字符串路由', 'RenderPass / Framebuffer / ImageView'], tone: 'red', dashed: true, muted: true })}
  ${arrow(320, 603, 390, 603, { color: '#2563eb', label: '拥有' })}
  ${note({ x: 70, y: 665, w: 1060, h: 24, text: '默认 profile 保持 main + bloom + color grading + output；TAA / shadow 仅作为可扩展模块保留，不改变默认输出。', tone: 'slate' })}
`));

// 4. RenderWorld flow
writeSvg('render-world-flow.svg', svg(1200, 700, 'RenderWorld：场景到渲染数据的单向快照', 'Scene 是引擎状态，RenderWorld 是渲染层只读输入，RenderResourceRegistry 是 GPU 资源缓存', `
  ${box({ x: 60, y: 112, w: 245, h: 90, title: 'Scene', lines: ['节点/组件/动画状态', 'update() → pre_frame()'], tone: 'blue' })}
  ${box({ x: 60, y: 245, w: 245, h: 86, title: 'engine::View', lines: ['camera / viewport', '可选 render target'], tone: 'blue' })}
  ${arrow(305, 157, 395, 157, { color: '#2563eb', label: 'update + extract' })}
  ${arrow(305, 288, 395, 220, { color: '#2563eb', label: 'view 覆盖' })}
  ${box({ x: 395, y: 112, w: 265, h: 150, title: 'RenderWorldExtractor', lines: ['每帧 / 每 View 提取', '稳定对象 ID + version', '相机、灯光、draw items', 'mesh/material/skin/texture'], tone: 'teal' })}
  ${arrow(660, 187, 760, 187, { color: '#0f766e', label: 'snapshot' })}
  ${box({ x: 760, y: 100, w: 380, h: 176, title: 'RenderWorld（只读快照）', lines: ['CameraSnapshot / LightSnapshot', 'DrawItem（node/mesh/material/skin ID）', 'opaque / transparent 分组', 'Mesh/Material/Skin/TextureSnapshot', 'active ID 集合与查找表'], tone: 'teal' })}

  ${arrow(900, 276, 900, 355, { color: '#0f766e', label: 'execute' })}
  ${box({ x: 760, y: 355, w: 380, h: 92, title: 'Pass Modules', lines: ['Light / Bloom / Color Grading / Output', '从 snapshot 读取 ID 与参数'], tone: 'purple' })}

  ${arrow(800, 276, 360, 400, { color: '#b45309', label: 'prepare / commit_frame', labelDx: -55, labelDy: 18 })}
  ${box({ x: 60, y: 355, w: 300, h: 132, title: 'RenderResourceRegistry', lines: ['按 ID 管理 GPU 资源', 'mesh buffer / texture / UBO', 'descriptor / skin palette', '动态 mesh 每帧 slot 状态'], tone: 'blue' })}
  ${arrow(360, 430, 760, 400, { color: '#2563eb', label: 'get_mesh / get_texture / get_descriptor', labelDy: -8 })}
  ${box({ x: 760, y: 520, w: 380, h: 88, title: 'rhi::RHI / RenderGraph', lines: ['draw / render pass / 资源提交', '2 frames in flight'], tone: 'slate' })}
  ${arrow(950, 447, 950, 520, { color: '#475569', label: 'draw calls' })}
  ${note({ x: 60, y: 560, w: 300, h: 70, text: 'Scene 不被渲染器写回：动态 mesh 上传标记、skin 上一帧矩阵等状态移入 RenderResourceRegistry。', tone: 'green' })}
`));

// 5. Upload pipeline
writeSvg('upload-pipeline.svg', svg(1200, 780, 'GPU 内存与批量上传管线', '统一 VMA 分配，staging ring 复用，transfer/graphics queue 同步，移除逐次上传等待', `
  ${box({ x: 70, y: 110, w: 255, h: 86, title: 'RenderResourceRegistry', lines: ['mesh/texture 首次使用或版本变化'], tone: 'blue' })}
  ${box({ x: 375, y: 110, w: 245, h: 86, title: 'AssetManager', lines: ['异步加载结果 → uploader'], tone: 'amber' })}
  ${box({ x: 670, y: 110, w: 290, h: 86, title: 'UniformBuffer / 动态数据', lines: ['逐帧更新内容'], tone: 'slate' })}
  ${arrow(197, 196, 420, 260, { color: '#2563eb', label: 'queue_update_buffer / texture' })}
  ${arrow(497, 196, 575, 260, { color: '#b45309', label: 'queue_update_buffer / texture' })}
  ${arrow(815, 196, 690, 260, { color: '#475569', label: 'queue_update' })}

  ${box({ x: 300, y: 260, w: 600, h: 74, title: 'rhi::RHI 上传接口', lines: ['queue_update_buffer(...)   /   queue_update_texture(...)'], tone: 'slate' })}
  ${arrow(600, 334, 600, 390, { color: '#475569' })}
  ${box({ x: 220, y: 390, w: 760, h: 142, title: 'VulkanUploadManager', lines: ['pending upload 记录（buffer copy / image copy / mip blit / layout barrier）', 'per-frame staging ring；同步路径可复用独立 staging ring', 'flush_uploads(wait)：按帧提交、等待 fence 或 semaphore', 'staging buffer 与旧资源进入 retire queue'], tone: 'teal' })}

  ${arrow(420, 532, 310, 605, { color: '#0f766e', label: 'copy-only batch' })}
  ${arrow(780, 532, 760, 605, { color: '#b45309', label: 'blit / 回退 batch' })}
  ${arrow(930, 532, 1005, 605, { color: '#7c3aed', label: '延迟回收' })}

  ${box({ x: 120, y: 605, w: 330, h: 93, title: 'Transfer Queue', lines: ['仅 copy 的安全批次', 'semaphore 与 graphics 帧同步'], tone: 'teal' })}
  ${box({ x: 560, y: 605, w: 390, h: 93, title: 'Graphics Frame Cmd Buffer', lines: ['包含 blit 或已入队资源的更新', '合并到当前帧，保证可见性'], tone: 'amber' })}
  ${box({ x: 960, y: 605, w: 230, h: 93, title: 'Retire Queue', lines: ['等待在途帧完成', '释放 staging / 旧资源'], tone: 'purple' })}
  ${box({ x: 560, y: 725, w: 390, h: 40, title: 'GPU Resource (VMA)', lines: [], tone: 'slate' })}
  ${arrow(700, 698, 700, 725, { color: '#475569' })}
  ${note({ x: 70, y: 705, w: 380, h: 60, text: '旧路径已移除：每次上传独立分配 staging，再 execute_single_cmd，最后 vkQueueWaitIdle 阻塞设备。', tone: 'red' })}
`));

// 6. Material pipeline
writeSvg('material-pipeline.svg', svg(1200, 720, '材质绑定元数据与 Pipeline 缓存', '编译期反射驱动的 .zmat v2 + 显式 PipelineKey + 集中式 PipelineCache', `
  ${box({ x: 70, y: 110, w: 260, h: 86, title: 'Shader 模板 / 材质源', lines: ['vertex / fragment / material.json'], tone: 'blue' })}
  ${arrow(330, 153, 390, 153, { color: '#2563eb' })}
  ${box({ x: 390, y: 110, w: 300, h: 86, title: 'tools/compile_material.py', lines: ['离线编译 .zmat v2', '提取 descriptor/binding/stage', '提取参数块与 push constant'], tone: 'slate' })}
  ${arrow(690, 153, 750, 153, { color: '#475569' })}
  ${box({ x: 750, y: 100, w: 390, h: 108, title: 'materials.zmat（v2）', lines: ['manifest（JSON）+ SPIR-V 变体', 'descriptor set/binding 名称与类型', '参数布局 / push constant 范围'], tone: 'teal' })}

  ${arrow(945, 208, 945, 275, { color: '#0f766e' })}
  ${box({ x: 750, y: 275, w: 390, h: 86, title: 'MaterialPackage', lines: ['解析 v2；兼容旧 v1 包', '绑定与布局按 VFS 作用域缓存'], tone: 'teal' })}

  ${box({ x: 390, y: 275, w: 300, h: 86, title: 'Material / Mesh / Pass 状态', lines: ['材质参数、顶点布局、混合/深度状态', '采样数、附件格式'], tone: 'blue' })}
  ${arrow(690, 318, 750, 318, { color: '#2563eb', label: '名称/反射信息' })}
  ${arrow(740, 361, 620, 430, { color: '#0f766e', label: '绑定元数据' })}
  ${arrow(540, 361, 540, 430, { color: '#2563eb', label: '状态' })}

  ${box({ x: 410, y: 430, w: 380, h: 100, title: 'PipelineKey', lines: ['shader key / variant / 入口点', 'vertex layout、depth/raster/blend', 'sample count、渲染目标格式', '参与稳定哈希与相等判断'], tone: 'purple' })}
  ${arrow(790, 480, 850, 480, { color: '#7c3aed', label: 'key' })}
  ${box({ x: 850, y: 430, w: 290, h: 100, title: 'PipelineCache', lines: ['PipelineKey → Pipeline 去重', 'DescriptorLayout 去重', '持久化 VkPipelineCache 可选'], tone: 'green' })}
  ${arrow(995, 530, 995, 585, { color: '#16a34a' })}
  ${box({ x: 850, y: 585, w: 290, h: 86, title: 'Pipeline / Descriptor', lines: ['RHI GraphicsPipeline', '绑定时按元数据更新描述符'], tone: 'slate' })}
  ${arrow(850, 628, 790, 628, { color: '#475569', label: 'draw' })}
  ${box({ x: 410, y: 585, w: 380, h: 86, title: 'RHI Draw', lines: ['绑定 pipeline / descriptor / push constant', '默认渲染输出不变'], tone: 'slate' })}
  ${note({ x: 70, y: 480, w: 280, h: 85, text: '已退出主路径：PipelineFeature / MaterialAbility 位域作为缓存身份、手写 binding 数字、每个 pass 自建 PipelineManager、BaseDescriptorLayout 特判。', tone: 'red' })}
`));

// 7. Platform and assets
writeSvg('platform-assets.svg', svg(1200, 700, '平台、VFS 与资产运行时', '把窗口/Surface、文件系统、异步资产加载与渲染资源上传连接成一条可替换的链路', `
  ${box({ x: 60, y: 112, w: 320, h: 92, title: 'NativeWindowHandle / PlatformContext', lines: ['GLFW / ANativeWindow', 'asset manager + asset root'], tone: 'blue' })}
  ${arrow(380, 158, 440, 158, { color: '#2563eb', label: '创建' })}
  ${box({ x: 440, y: 112, w: 280, h: 92, title: 'platform::Surface', lines: ['GlfwSurface / AndroidSurface', '平台扩展与 VkSurface 创建'], tone: 'purple' })}
  ${arrow(720, 158, 790, 158, { color: '#7c3aed', label: 'PlatformContext' })}
  ${box({ x: 790, y: 112, w: 350, h: 92, title: 'rhi::RHI / RenderContext', lines: ['实例、VkSurface、swapchain', '平台相关分支收敛到 platform/'], tone: 'slate' })}

  ${arrow(220, 204, 220, 285, { color: '#2563eb', label: 'asset root / manager' })}
  ${box({ x: 60, y: 285, w: 320, h: 116, title: 'VirtualFileSystem', lines: ['DirectoryFS（桌面）', 'AndroidAssetFS（Android）', '路径解析、目录与内容读取', 'FileHelper 兼容 façade'], tone: 'amber' })}
  ${arrow(380, 343, 450, 343, { color: '#b45309', label: '打开文件' })}
  ${box({ x: 450, y: 285, w: 320, h: 116, title: 'AssetManager', lines: ['AssetHandle（稳定 ID + 引用计数）', 'loader / uploader 注册', 'async load / cancel / reload', '依赖追踪与确定性释放'], tone: 'teal' })}
  ${arrow(770, 343, 840, 343, { color: '#0f766e', label: 'GPU upload' })}
  ${box({ x: 840, y: 285, w: 300, h: 116, title: 'RenderResourceRegistry', lines: ['资产纹理/资源就绪保证', 'pump_uploads → queue_update', 'RenderWorld 使用稳定资源 ID'], tone: 'blue' })}
  ${arrow(990, 401, 990, 470, { color: '#2563eb' })}
  ${box({ x: 840, y: 470, w: 300, h: 86, title: 'UploadManager / RHI', lines: ['批量上传并 flush', '2 frames in flight 安全管理'], tone: 'slate' })}

  ${box({ x: 60, y: 470, w: 320, h: 86, title: 'MaterialPackageCache', lines: ['替代进程全局静态缓存', '按 VFS 作用域管理'], tone: 'amber' })}
  ${arrow(220, 401, 220, 470, { color: '#b45309', label: 'per-VFS 缓存' })}
  ${box({ x: 450, y: 470, w: 320, h: 86, title: 'RenderWorld / Scene Loaders', lines: ['模型、纹理、材质使用 VFS/资产句柄', '同步兼容路径仍保留'], tone: 'teal' })}
  ${arrow(610, 401, 610, 470, { color: '#0f766e', label: '消费 asset_id' })}

  ${note({ x: 60, y: 605, w: 1080, h: 56, text: '已知边界：Android 路径已做源码适配但本机无 NDK，未做编译验证；AssetManager 目前已具备基础设施与测试覆盖，生产场景加载器仍在逐步迁入。', tone: 'red' })}
`));
