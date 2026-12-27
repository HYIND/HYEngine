#include "stdafx.h"
#include "Systems/EnemySystem.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "PlatformRuntimeComponents.h"
#include "GamePlayComponents.h"
#include "Components/CharacterState.h"
#include "Components/Movement.h"
#include "Components/Physics.h"
#include "GamePlayEventDef.h"
#include "Helper/AnimatorEventHelper.h"

#include <iostream>

void EnemySystem::onAttach(World& world)
{
	m_world->Subscribe<EnemySystem, EntityDeathEvent>(
		[this](const EntityDeathEvent& event) { onEntityDeath(event); });
}

void EnemySystem::onEntityDeath(const EntityDeathEvent& event)
{
	Entity entity = event.entity;
	if (!entity || !entity.hasComponent<TagEnemy>())
		return;

	// 关闭碰撞与交互：真正从 Bullet 世界注销刚体/形状的是 PhysicsRuntime::OnRemove，
	// 只删 Physics 会留下孤立的 PhysicsRuntime，碰撞体仍在（尸体还会挡路挡子弹）。
	if (entity.hasComponent<PhysicsRuntime>())
		entity.removeComponent<PhysicsRuntime>();
	if (entity.hasComponent<Physics>())
		entity.removeComponent<Physics>();

	// 倒地尸体保留 6 秒后由 LifetimeSystem 自动销毁（实体立即不再参与碰撞、AI 与射线命中）
	constexpr float kCorpseLifetimeSeconds = 6.0f;
	if (auto* life = entity.tryGetComponent<LifeTime>())
	{
		life->remainingTime = kCorpseLifetimeSeconds * 1000.0f;
		life->autoDestroy = true;
	}
	else
	{
		entity.addComponent<LifeTime>(kCorpseLifetimeSeconds);
	}
	if (auto* movement = entity.tryGetComponent<Movement>())
	{
		movement->setCurrentMoveDirection(glm::vec3(0.0f));
		movement->SetCurrentJump(false);
	}

	// 没有 CharacterState 的蒙皮实体：这里直接播一次 Death（有 CharacterState 的由 CharacterStateSystem 播放，
	// 它会锁住倒地最后一帧不回 Idle）
	if (!entity.hasComponent<CharacterState>() && AnimatorEventHelper::HasAnimatorGroup(entity))
	{
		AnimatorEventHelper::ResetAnimatorGroup(entity);
		AnimatorEventHelper::PlayAnimator(entity, "Death", 1);
	}

	std::cout << "[Enemy] entity=" << entity.getId() << " died at (" << event.deathPosition.x
		<< ", " << event.deathPosition.y << ", " << event.deathPosition.z << ")" << std::endl;
}
