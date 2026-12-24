#include "Systems/HealthSystem.h"
#include "GamePlayComponents.h"
#include "ECSCore/World.h"
#include "CommonEventDef.h"
#include "GamePlayEventDef.h"

#include <algorithm>
#include <cmath>
#include <iostream>

void HealthSystem::onAttach(World& world)
{
	m_world->Subscribe<HealthSystem, DamageEvent>(
		[&](const DamageEvent& event)-> void
		{
			auto source = event.source;
			auto target = event.target;

			processDamageEvent(source, target, event.damage);
		}
	);
}

void HealthSystem::update(float deltaMilliseconds)
{
	const float dt = std::max(0.0f, deltaMilliseconds) * 0.001f;
	if (dt > 0.0f)
		updateRegeneration(dt);
}

void HealthSystem::updateRegeneration(float deltaSeconds)
{
	for (Entity entity : m_world->getEntitiesWith<Health>())
	{
		auto& health = m_world->getComponent<Health>(entity);
		if (!health.isAlive() || health.isInvulnerable)
			continue;
		if (health.regenPerSecond <= 0.0f || health.regenDelaySeconds < 0.0f)
		{
			health.regenAccumulator = 0.0f;
			continue;
		}
		if (health.currentHealth >= health.maxHealth)
		{
			health.timeSinceLastDamageSeconds += deltaSeconds;
			health.regenAccumulator = 0.0f;
			continue;
		}

		health.timeSinceLastDamageSeconds += deltaSeconds;
		if (health.timeSinceLastDamageSeconds < health.regenDelaySeconds)
		{
			health.regenAccumulator = 0.0f;
			continue;
		}

		health.regenAccumulator += health.regenPerSecond * deltaSeconds;
		const int healAmount = static_cast<int>(health.regenAccumulator);
		if (healAmount <= 0)
			continue;

		health.regenAccumulator -= static_cast<float>(healAmount);
		const int previous = health.currentHealth;
		health.heal(healAmount);
		if (health.currentHealth > previous)
		{
			m_world->Emit(HealthChangedEvent{
				.entity = entity,
				.currentHealth = health.currentHealth,
				.maxHealth = health.maxHealth
			});
		}
		if (health.currentHealth >= health.maxHealth)
			health.regenAccumulator = 0.0f;
	}
}

void HealthSystem::processDamageEvent(Entity source, Entity target, int damage)
{
	if (auto* health = target.tryGetComponent<Health>())
	{
		// 已死亡或无敌：不再扣血，也不重复广播死亡事件
		if (health->isInvulnerable || !health->isAlive())
			return;

		health->takeDamage(damage);
		std::cout << "[Health] entity=" << target.getId() << " hp=" << health->currentHealth << "/" << health->maxHealth << std::endl;
		m_world->Emit(HealthChangedEvent{
					.entity = target,
					.currentHealth = health->currentHealth,
					.maxHealth = health->maxHealth
			});

		if (!health->isAlive())
		{
			EntityDeathEvent event{
				.entity = target,
				.cause = EntityDeathEvent::DeathCause::HealthDepleted,
				.killer = source
			};
			// 死亡位置按世界坐标上报（实体可能挂在父节点下）
			{
				glm::vec3 worldPosition;
				glm::quat worldRotation;
				glm::vec3 worldScale;
				if (m_world->GetWorldTransformNow(target, worldPosition, worldRotation, worldScale))
					event.deathPosition = worldPosition;
				else if (auto* trans = target.tryGetComponent<Transform>())
					event.deathPosition = trans->position;
			}
			m_world->Emit<EntityDeathEvent>(event);
		}
	}
}

