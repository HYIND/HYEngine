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

#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"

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

	// 关闭碰撞与交互：移除 Physics 后 PhysicsRuntime::OnRemove 会把刚体从物理世界撤掉，
	// 尸体不再挡子弹、也不会被玩家射线命中（保留模型作为尸体）。
	if (entity.hasComponent<Physics>())
		entity.removeComponent<Physics>();
	if (auto* movement = entity.tryGetComponent<Movement>())
	{
		movement->setCurrentMoveDirection(glm::vec3(0.0f));
		movement->SetCurrentJump(false);
	}

	// 蒙皮角色：播放 Death 动画（之后可由动画事件或计时隐藏/销毁尸体，当前保留尸体）
	if (!entity.hasComponent<CharacterState>() && AnimatorEventHelper::HasAnimatorGroup(entity))
	{
		AnimatorEventHelper::ResetAnimatorGroup(entity);
		AnimatorEventHelper::PlayAnimator(entity, "Death", 1);
	}

	// 占位假人：没有动画资源，把模型变灰作为死亡反馈
	if (auto* renderModel = entity.tryGetComponent<RenderStaticModel>(); renderModel && renderModel->model)
	{
		for (auto& info : renderModel->model->GetMeshInfos())
		{
			if (info.material)
				info.material->SetAlbedo(glm::vec3(0.16f, 0.16f, 0.18f));
		}
	}

	std::cout << "[Enemy] entity=" << entity.getId() << " died at (" << event.deathPosition.x
		<< ", " << event.deathPosition.y << ", " << event.deathPosition.z << ")" << std::endl;
}
