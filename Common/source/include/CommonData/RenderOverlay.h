#pragma once

#include <cstdint>

// 渲染叠加层位掩码：相机 enableOverlay 与图元 overlayTarget 按位与，置位才进入对应层的绘制。
// 目前两位：
//   SceneView       : 世界几何，不乘 firstPersonTransform，常规世界空间渲染
//   FirstPersonView : 第一人称叠加层，顶点阶段乘相机 firstPersonTransform（UE Morph 方案）

using RenderOverlay = uint32_t;

namespace RenderOverlayDef
{
	constexpr RenderOverlay SceneView = 1u << 0;
	constexpr RenderOverlay FirstPersonView = 1u << 1;
	constexpr RenderOverlay AllViews = SceneView | FirstPersonView;
}
