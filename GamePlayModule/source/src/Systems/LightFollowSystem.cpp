#include "Systems/LightFollowSystem.h"
#include "ECSCore/World.h"
#include "GamePlayComponents.h"
#include "CommonComponent.h"

void LightFollowSystem::postUpdate(float deltaTime)
{
	auto& world = getWorld();

	auto entities = world.getEntitiesWith<Transform, LightFollow>();
	for (auto entity : entities)
	{
		auto& lightFollow = entity.getComponent<LightFollow>();
		if (!lightFollow.target || !lightFollow.target.hasComponent<Transform>())
			continue;
		processLightFollow(entity, lightFollow.target);
	}
}

void LightFollowSystem::processLightFollow(Entity& lightEntity, Entity& targetEntity)
{
	World& world = getWorld();

	// 灯光跟随目标的世界位姿（两者都可能挂在父节点下）
	glm::vec3 position;
	glm::quat rotation;
	glm::vec3 scale;
	if (!world.GetWorldTransformNow(targetEntity, position, rotation, scale))
		return;
	world.SetWorldTransform(lightEntity, position, rotation, scale);
}

