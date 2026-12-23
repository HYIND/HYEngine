#pragma once

#include "EngineExport.h"
#include "glm/glm.hpp"
#include "ECSCore/IComponent.h"
#include "ECSCore/Entity.h"

// Camera behavior shared by the editor and game, so it is an engine component.
struct HY_ENGINE_API CameraFollow : public IComponent
{
	Entity target;
	glm::vec3 offset = glm::vec3(-1.0f, 3.0f, -3.0f);
	float smoothSpeed = 5.0f;

	// 相机跟随模式：
	//   true  = 第一人称，相机贴到目标上并跟随 Controller 的 yaw/pitch 转向；
	//   false = 不接管相机朝向（第三人称 / 固定机位等）。
	bool firstPersonControl = true;
};

HY_DECLARE_ECS_TYPE(CameraFollow, "gameplay.camera_follow");
