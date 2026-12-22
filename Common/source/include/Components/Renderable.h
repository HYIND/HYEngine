#pragma once

#include "ECSCore/IComponent.h"
#include "CommonData/RenderOverlay.h"

struct Renderable : public IComponent
{
	bool visible = true;
	RenderOverlay overlayTarget = RenderOverlayDef::SceneView; //仅3D生效

	// true：模型的 Transform 按相机局部空间解释（位置 x=右 / y=上 / z=前，旋转叠加在相机朝向之后），
	// 渲染时每帧由主相机换算出世界矩阵再套 overlayTarget 的第一人称变形。用于第一人称枪械 / 手臂：
	// 它们没有场景层级，靠这个开关跟随相机。组件里的 Transform 本身不改写（编辑器 Gizmo 仍在局部位置）。
	bool attachToCamera = false; //仅3D模型生效
};