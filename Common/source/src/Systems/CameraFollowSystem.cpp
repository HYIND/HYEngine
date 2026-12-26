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
		ProcessCameraFollow(entity, cameraFollow.target, deltaTime);
	}
}

void CameraFollowSystem::ProcessCameraFollow(Entity& cameraEntity, Entity& targetEntity, float deltaTime)
{
	World& world = getWorld();
	auto& cameraFollow = cameraEntity.getComponent<CameraFollow>();

	if (targetEntity.hasComponent<TagFreeCamera>())
	{
		ProcessFreeCmaeraFollow(cameraEntity, targetEntity, deltaTime);
		return;
	}

	if (cameraFollow.firstPersonControl)
	{
		if (auto controller = targetEntity.tryGetComponent<Controller>())
		{
			// 跟随目标和相机都可能挂在父节点下：统一按世界位姿读写（现算，不依赖上一帧缓存）
			glm::vec3 targetPosition;
			glm::quat targetRotation;
			glm::vec3 targetScale;
			if (!world.GetWorldTransformNow(targetEntity, targetPosition, targetRotation, targetScale))
				return;

			glm::vec3 cameraPosition;
			glm::quat cameraRotation;
			glm::vec3 cameraScale;
			if (!world.GetWorldTransformNow(cameraEntity, cameraPosition, cameraRotation, cameraScale))
				return;

			const glm::vec3 worldUp = ResolveWorldUp(cameraEntity);
			CameraFrontData data(controller->yaw, controller->pitch, worldUp);
			auto& cameraDircetion = data.cameraFront;

			cameraPosition = targetPosition + targetRotation * cameraFollow.offset;
			cameraRotation = glm::quatLookAt(-glm::normalize(glm::vec3(cameraDircetion.x, cameraDircetion.y, cameraDircetion.z)), worldUp);
			world.SetWorldTransform(cameraEntity, cameraPosition, cameraRotation, cameraScale);

			// 目标只改朝向（位置 / 缩放保持）
			targetRotation = glm::quatLookAt(-glm::normalize(glm::vec3(cameraDircetion.x, 0.f, cameraDircetion.z)), worldUp);
			world.SetWorldTransform(targetEntity, targetPosition, targetRotation, targetScale);
		}
	}
}

void CameraFollowSystem::ProcessFreeCmaeraFollow(Entity& cameraEntity, Entity& targetEntity, float deltaTime)
{
	if (!targetEntity.hasComponent<Controller>())
		return;

	World& world = getWorld();

	glm::vec3 cameraPosition;
	glm::quat cameraRotation;
	glm::vec3 cameraScale;
	if (!world.GetWorldTransformNow(cameraEntity, cameraPosition, cameraRotation, cameraScale))
		return;

	glm::vec3 targetPosition;
	glm::quat targetRotation;
	glm::vec3 targetScale;
	if (!world.GetWorldTransformNow(targetEntity, targetPosition, targetRotation, targetScale))
		return;

	auto& controller = targetEntity.getComponent<Controller>();

	const glm::vec3 worldUp = ResolveWorldUp(cameraEntity);
	CameraFrontData data(controller.yaw, controller.pitch, worldUp);

	constexpr float kReferenceLogicDeltaMs = 1000.0f / 60.0f;
	const float stepScale = std::max(0.0f, deltaTime) / kReferenceLogicDeltaMs;
	const float velocity = std::max(0.05f, targetEntity.getComponent<TagFreeCamera>().velocity) * stepScale;
	if (controller.getWantToForWard())
		cameraPosition += data.cameraFront * velocity;
	else if (controller.getWantToBackWard())
		cameraPosition -= data.cameraFront * velocity;
	if (controller.getWantToLeft())
		cameraPosition -= data.cameraRight * velocity;
	else if (controller.getWantToRight())
		cameraPosition += data.cameraRight * velocity;
	if (controller.getWantToUp())
		cameraPosition += data.cameraUp * velocity;
	else if (controller.getWantToDown())
		cameraPosition -= data.cameraUp * velocity;

	auto& cameraDircetion = data.cameraFront;
	cameraRotation = glm::quatLookAt(-glm::normalize(glm::vec3(cameraDircetion.x, cameraDircetion.y, cameraDircetion.z)), worldUp);

	world.SetWorldTransform(cameraEntity, cameraPosition, cameraRotation, cameraScale);
	world.SetWorldTransform(targetEntity, cameraPosition, cameraRotation, targetScale);
}
