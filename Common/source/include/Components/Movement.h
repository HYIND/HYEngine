#pragma once

#include "EngineExport.h"
#include "Components/Transform.h"
#include "ECSCore/IComponent.h"
#include "glm/glm.hpp"

struct HY_ENGINE_API Movement :public IComponent
{
	glm::vec3 currentMoveDirection = glm::vec3(0.f);

	bool currentWantJump = false;
	bool canJump = true;

	// 运行时 locomotion 状态（不参与场景序列化，engine.movement codec 只存 canJump）
	float speedScale = 1.0f;	// 相对 Physics::walkSpeed 的速度比例：走 <1，跑 =1
	bool isSprinting = false;	// 当前是否处于跑动状态，供枪械摆动等表现层读取

	Movement() {}

	void setCurrentMoveDirection(const glm::vec3& dir)
	{
		if (dir.x != 0 || dir.y != 0 || dir.z != 0)
			currentMoveDirection = glm::normalize(dir);
		else
			currentMoveDirection = dir;
	}
	void SetCurrentJump(bool value)
	{
		if (canJump)
			currentWantJump = value;
		else
			currentWantJump = false;
	}
};

HY_DECLARE_ECS_TYPE(Movement, "engine.movement");
