#include "Systems/FallProtectionSystem.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "Systems/PhysicsSystem.h"

#include <algorithm>

void FallProtectionSystem::update(float deltaMilliseconds)
{
	World& world = getWorld();

	Entity player;
	for (Entity entity : world.getEntitiesWith<TagPlayer, Transform>())
	{
		player = entity;
		break;
	}

	if (!player)
	{
		m_trackedPlayer = Entity();
		m_hasSafePosition = false;
		m_sampleTimer = 0.0f;
		return;
	}

	if (m_trackedPlayer != player)
	{
		m_trackedPlayer = player;
		m_hasSafePosition = false;
		m_sampleTimer = 0.0f;
	}

	glm::vec3 position;
	glm::quat rotation;
	glm::vec3 scale;
	if (!world.GetWorldTransformNow(player, position, rotation, scale))
		return;

	// 掉出地图：回到最后记录的安全落脚点（没有记录时退回默认出生点）。
	if (position.y <= m_triggerHeight)
	{
		const glm::vec3 respawn = m_hasSafePosition ? m_safePosition : glm::vec3(0.0f, 1.5f, -8.0f);
		world.SetWorldTransform(player, respawn, rotation, scale);

		// 下一物理步进把 ghost/刚体同步到新位置。
		if (auto* physics = player.tryGetComponent<Physics>())
			physics->forceSyncTransform = true;

		// 清掉跌落前的移动输入意图，避免传送回来还顺着原来方向滑出去。
		if (auto* movement = player.tryGetComponent<Movement>())
		{
			movement->setCurrentMoveDirection(glm::vec3(0.0f));
			movement->SetCurrentJump(false);
		}
		if (auto* controller = player.tryGetComponent<Controller>())
		{
			controller->setForwardBackward(Controller::ForwardBackward::NONE);
			controller->setLeftRight(Controller::LeftRight::NONE);
			controller->setWantToJump(false);
			controller->setWantToFire(false);
			controller->setWantToReload(false);
		}

		m_sampleTimer = 0.0f;
		return;
	}

	// 周期记录安全落脚点：只有脚下确实踩着物体时才采样，
	// 避免走到地图边缘悬空下落时把半空位置记成安全点导致反复掉落。
	const float dt = std::max(0.0f, deltaMilliseconds) * 0.001f;
	m_sampleTimer += dt;
	if ((!m_hasSafePosition || m_sampleTimer >= m_sampleInterval)
		&& position.y > m_triggerHeight + 2.0f && position.y < 12.0f
		&& HasGroundUnderfoot(player, position))
	{
		m_safePosition = position;
		m_hasSafePosition = true;
		m_sampleTimer = 0.0f;
	}
}

bool FallProtectionSystem::HasGroundUnderfoot(Entity player, const glm::vec3& position) const
{
	PhysicsSystem* physics = getWorld().getSystem<PhysicsSystem>();
	if (!physics)
		return false;

	const glm::vec3 start = position + glm::vec3(0.0f, 0.2f, 0.0f);
	const glm::vec3 end = position - glm::vec3(0.0f, 1.6f, 0.0f);
	for (const RaycastHit& hit : physics->raycastAll(start, end))
	{
		if (!hit.hit)
			continue;
		if (hit.hitEntity && hit.hitEntity == player)
			continue;
		if (hit.hitNormal.y > 0.4f)
			return true;
	}
	return false;
}
