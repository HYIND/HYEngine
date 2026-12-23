#pragma once

#include "EngineExport.h"
#define GLM_ENABLE_EXPERIMENTAL
#include "glm\glm.hpp"
#include "glm/gtc/quaternion.hpp"
#include "glm/gtx/quaternion.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include "ECSCore/IComponent.h"
#include "CommonData/Camera.h"
#include "CommonData/RenderOverlay.h"
#include "Transform.h"

struct HY_ENGINE_API CameraComponent : public IComponent
{
	glm::vec3 worldUp = glm::vec3(0, 1, 0);

	float fov = 75.0f;
	float nearPlane = 0.1f;
	float farPlane = 200.0f;

	// 第一人称叠加层（枪械 / 手臂），UE 的"顶点变形"方案：
	// 世界相机仍只用上面的 fov / nearPlane / farPlane；标记了 firstPerson 的模型在顶点阶段
	// 按 (firstPersonFov, firstPersonScale) 沿视线被缩小并拉近相机，写进同一张 GBuffer、走同一条管线。
	// firstPersonFov <= 0 表示沿用 fov；firstPersonScale ∈ (0,1]，1 = 不拉近（不防穿模）。
	float firstPersonFov = 50.0f;
	float firstPersonScale = 0.1f;

	RenderOverlay enableOverlay = RenderOverlayDef::AllViews;

	CameraComponent() {};
};

HY_DECLARE_ECS_TYPE(CameraComponent, "engine.camera");
