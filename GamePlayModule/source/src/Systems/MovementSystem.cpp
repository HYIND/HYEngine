#include "Systems/MovementSystem.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "ECSCore/World.h"
#include "UiRouter.h"

#define _USE_MATH_DEFINES
#include <math.h>

void handleCharacterMove(Transform& trans, Controller& controller, Movement& movement)
{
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

	// 过场期间玩法输入被冻结：强制清空移动意图，防止残留的按键状态让角色继续前进。
	if (GetUiRouter().InCutscene())
	{
		for (auto& entity : entities)
		{
			auto& movement = world.getComponent<Movement>(entity);
			movement.setCurrentMoveDirection(glm::vec3(0.f));
			movement.SetCurrentJump(false);
		}
		return;
	}

	for (auto& entity : entities)
	{
		auto& transform = world.getComponent<Transform>(entity);
		auto& movement = world.getComponent<Movement>(entity);
		auto& contoller = world.getComponent<Controller>(entity);
		handleCharacterMove(transform, contoller, movement);
	}
}
