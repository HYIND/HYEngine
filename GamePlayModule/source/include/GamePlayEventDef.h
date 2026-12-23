#pragma once

#include "ECSCore/Entity.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "glm\glm.hpp"
#include <optional>

struct DamageEvent
{
	Entity target;
	Entity source;       // 击杀者
	int damage;
};

struct HealthChangedEvent
{
	Entity entity;
	int currentHealth;
	int maxHealth;
};

struct EntityDeathEvent
{
	enum class DeathCause {
		Unknown,
		HealthDepleted,    // 血量耗尽
	};

	Entity entity;
	DeathCause cause = DeathCause::Unknown;
	std::optional<Entity> killer;
	glm::vec3 deathPosition;
};

struct PickUpHealEvent
{
	Entity picker;
};

struct WeaponShootEvent
{
	Entity source;			// 射手（玩家实体）
	Entity weapon;			// 开火的武器实体（可为空）
	glm::vec3 origin{ 0.0f };	// 射线起点（世界空间，通常为主相机位置）
	glm::vec3 direction{ 0.0f, 0.0f, 1.0f }; // 射线方向（单位向量）
	bool hit = false;		// 是否命中任何实体
	Entity hitEntity;		// 命中实体（可能是角色或场景遮挡物；未命中为空）
	glm::vec3 hitPoint{ 0.0f };	// 命中点（世界空间）
	glm::vec3 hitNormal{ 0.0f, 1.0f, 0.0f }; // 命中法线（世界空间）
};

HY_DECLARE_ECS_TYPE(DamageEvent, "hy.gameplay.event.Damage");
HY_DECLARE_ECS_TYPE(HealthChangedEvent, "hy.gameplay.event.HealthChanged");
HY_DECLARE_ECS_TYPE(EntityDeathEvent, "hy.gameplay.event.EntityDeath");
HY_DECLARE_ECS_TYPE(PickUpHealEvent, "hy.gameplay.event.PickUpHeal");
HY_DECLARE_ECS_TYPE(WeaponShootEvent, "hy.gameplay.event.WeaponShoot");
