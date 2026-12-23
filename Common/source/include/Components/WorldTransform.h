#pragma once

#include "EngineExport.h"
#define GLM_ENABLE_EXPERIMENTAL
#include "glm/glm.hpp"
#include "glm/gtc/matrix_transform.hpp"
#include "ECSCore/IComponent.h"
#include "ECSCore/Entity.h"
#include "ECSCore/World.h"
#include "Components/Transform.h"
#include "Components/Parent.h"

// 场景树的世界矩阵缓存：由 TransformSystem 按 Parent 链求值写回。
struct HY_ENGINE_API WorldTransform : public IComponent
{
	glm::mat4 matrix = glm::mat4(1.0f);
};

HY_DECLARE_ECS_TYPE(WorldTransform, "engine.world_transform");

// 沿 Parent 链现算世界矩阵（不依赖 WorldTransform 缓存）。
inline glm::mat4 ComputeWorldMatrix(const Entity& entity)
{
	if (!entity)
		return glm::mat4(1.0f);
	glm::mat4 result(1.0f);
	Entity current = entity;
	// 限深防御：数据成环时不会死循环
	for (uint32_t depth = 0; depth < MAX_ENTITIES; ++depth)
	{
		auto* transform = current.tryGetComponent<Transform>();
		if (!transform)
			break;
		result = transform->GetMatrix() * result;
		auto* parentComp = current.tryGetComponent<Parent>();
		if (!parentComp || !parentComp->parent)
			break;
		current = parentComp->parent;
	}
	return result;
}
