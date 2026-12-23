#pragma once

#include "glm/glm.hpp"
#include "ECSCore/IComponent.h"

// 2D 变换：屏幕/设计分辨率空间坐标，独立组件，不参与 3D 场景树（无 Parent、不进 TransformSystem）。
struct Transform2D :public IComponent
{
	glm::vec2 position;
	float rotation;
	glm::vec2 scale;

	Transform2D(glm::vec2 pos = glm::vec2(0, 0), float rot = 0.f, glm::vec2 scl = glm::vec2(1, 1))
		: position(pos), rotation(rot), scale(scl) {
	}
};

HY_DECLARE_ECS_TYPE(Transform2D, "engine.transform2D");
