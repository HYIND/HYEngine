#include "Systems/CameraFollowSystem.h"
#include "ECSCore/World.h"
#include "CommonComponent.h"

namespace
{
	constexpr glm::vec3 kDefaultWorldUp(0.0f, 1.0f, 0.0f);

	// 相机的 worldUp 只在相机实体挂了 CameraComponent 时才有；没有就用世界默认上方向。
	glm::vec3 ResolveWorldUp(Entity& cameraEntity)
	{
		if (auto cameraComponent = cameraEntity.tryGetComponent<CameraComponent>())
			return cameraComponent->worldUp;
		return kDefaultWorldUp;
	}
}

void CameraFollowSystem::postUpdate(float deltaTime)
{
	auto& world = getWorld();

	auto entities = world.getEntitiesWith<Transform, CameraFollow>();
	for (auto entity : entities)
	{
		auto& cameraFollow = entity.getComponent<CameraFollow>();
		if (!cameraFollow.target || !cameraFollow.target.hasComponent<Transform>())
			continue;
		ProcessCameraFollow(entity, cameraFollow.target);
	}
}

void CameraFollowSystem::ProcessCameraFollow(Entity& cameraEntity, Entity& targetEntity)
{
	auto& cameraTrans = cameraEntity.getComponent<Transform>();
	auto& cameraFollow = cameraEntity.getComponent<CameraFollow>();

	auto& trans = targetEntity.getComponent<Transform>();

	if (targetEntity.hasComponent<TagFreeCamera>())
	{
		ProcessFreeCmaeraFollow(cameraEntity, targetEntity);
		return;
	}

	if (cameraFollow.firstPersonControl)
	{

		if (auto controller = targetEntity.tryGetComponent<Controller>())
		{
			const glm::vec3 worldUp = ResolveWorldUp(cameraEntity);
			CameraFrontData data(controller->yaw, controller->pitch, worldUp);

			auto& cameraDircetion = data.cameraFront;

			cameraTrans.position = trans.position + trans.rotation * cameraFollow.offset;
			cameraTrans.rotation = glm::quatLookAt(-glm::normalize(glm::vec3(cameraDircetion.x, cameraDircetion.y, cameraDircetion.z)), worldUp);

			trans.rotation = glm::quatLookAt(-glm::normalize(glm::vec3(cameraDircetion.x, 0.f, cameraDircetion.z)), worldUp);
		}
	}
}

void CameraFollowSystem::ProcessFreeCmaeraFollow(Entity& cameraEntity, Entity& targetEntity)
{
	if (!targetEntity.hasComponent<Controller>())
		return;

	auto& cameraTrans = cameraEntity.getComponent<Transform>();

	auto& trans = targetEntity.getComponent<Transform>();
	auto& controller = targetEntity.getComponent<Controller>();

	const glm::vec3 worldUp = ResolveWorldUp(cameraEntity);
	CameraFrontData data(controller.yaw, controller.pitch, worldUp);

	float velocity = std::max(0.05f, targetEntity.getComponent<TagFreeCamera>().velocity);
	if (controller.getWantToForWard())
		cameraTrans.position += data.cameraFront * velocity;
	else if (controller.getWantToBackWard())
		cameraTrans.position -= data.cameraFront * velocity;
	if (controller.getWantToLeft())
		cameraTrans.position -= data.cameraRight * velocity;
	else if (controller.getWantToRight())
		cameraTrans.position += data.cameraRight * velocity;
	if (controller.getWantToUp())
		cameraTrans.position += data.cameraUp * velocity;
	else if (controller.getWantToDown())
		cameraTrans.position -= data.cameraUp * velocity;

	auto& cameraDircetion = data.cameraFront;
	cameraTrans.rotation = glm::quatLookAt(-glm::normalize(glm::vec3(cameraDircetion.x, cameraDircetion.y, cameraDircetion.z)), worldUp);

	trans.position = cameraTrans.position;
	trans.rotation = cameraTrans.rotation;
}
