#include "Systems/MovementSystem.h"
#include "CommonComponent.h"
#include "Components/WeaponAimState.h"
#include "GamePlayComponents.h"
#include "ECSCore/World.h"
#include "UiRouter.h"

#define _USE_MATH_DEFINES
#include <math.h>

namespace
{
	// 走路是跑步速度的 55%：Physics::walkSpeed 作为跑动基准速度，按住 Shift 时全速，否则按比例缩放。
	constexpr float kWalkSpeedScale = 0.55f;
}

void handleCharacterMove(Transform& trans, Controller& controller, Movement& movement, bool aiming)
{
	// 跑动状态由 Shift 决定，即使原地按住也只影响移动速度，不会自己产生位移；
	// 机瞄模式下只能走动：按住 Shift 也不进入跑动，保持走路速度。
	movement.isSprinting = controller.getWantToSprint() && !aiming;
	movement.speedScale = movement.isSprinting ? 1.0f : kWalkSpeedScale;

	glm::vec3 direction = glm::vec3(0.f);

	if (controller.getWantToForWard())
		direction.z += 1;
	else if (controller.getWantToBackWard())
		direction.z -= 1;

	if (controller.getWantToLeft())
		direction.x += 1;
	else if (controller.getWantToRight())
		direction.x -= 1;

	if (direction.x != 0 || direction.y != 0 || direction.z != 0)
		direction = glm::normalize(direction);

	movement.setCurrentMoveDirection(direction);
	movement.SetCurrentJump(controller.getWantToJump());
}

void MovementSystem::update(float deltaTime)
{
	auto& world = getWorld();
	std::vector<Entity> entities = world.getEntitiesWith<Transform, Controller, Movement>();

	// 非玩法阶段（过场 / 暂停 / 设置 / 菜单 / 结算）玩法输入被阻塞：
	// 清空移动意图，避免暂停菜单里的点击/按键或过场残留状态让角色继续前进或起跳。
	if (GetUiRouter().GameplayInputBlocked())
	{
		for (auto& entity : entities)
		{
			auto& movement = world.getComponent<Movement>(entity);
			movement.setCurrentMoveDirection(glm::vec3(0.f));
			movement.SetCurrentJump(false);
			movement.isSprinting = false;
			movement.speedScale = 1.0f;
		}
		return;
	}

	for (auto& entity : entities)
	{
		auto& transform = world.getComponent<Transform>(entity);
		auto& movement = world.getComponent<Movement>(entity);
		auto& contoller = world.getComponent<Controller>(entity);

		// 当前武器正在机瞄（进度 > 0 视为进入机瞄，含过渡）→ 禁止跑动
		bool aiming = false;
		if (auto* owner = entity.tryGetComponent<WeaponOwner>())
		{
			Entity weapon = owner->getCurrentWeapon();
			if (weapon && weapon.isValid())
			{
				if (const auto* aim = weapon.tryGetComponent<WeaponAimState>())
					aiming = aim->aimProgress > 0.01f;
			}
		}
		handleCharacterMove(transform, contoller, movement, aiming);
	}
}
