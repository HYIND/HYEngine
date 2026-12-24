#pragma once

#include <iostream>
#include "ECSCore/IComponent.h"

struct Health :public IComponent
{
	int currentHealth = 100;
	int maxHealth = 100;
	bool isInvulnerable = false;

	// 呼吸回血（默认关闭 = 0）：距上次受伤超过 regenDelaySeconds 秒后，
	// 每秒恢复 regenPerSecond 点生命。按实体配置，敌人默认不回血。
	float regenDelaySeconds = 0.0f;
	float regenPerSecond = 0.0f;

	// 运行时状态（不参与序列化）
	float timeSinceLastDamageSeconds = 0.0f;
	float regenAccumulator = 0.0f;

	Health() = default;

	Health(int maxHealth)
		:currentHealth(maxHealth), maxHealth(maxHealth)
	{
	}

	void takeDamage(int damage)
	{
		damage = std::max(0, damage);

		if (!isInvulnerable && damage > 0) {
			int newcurenthealth = currentHealth - damage;
			currentHealth = std::max(0, newcurenthealth);
			// 受伤打断回血计时，重新等待恢复延迟
			timeSinceLastDamageSeconds = 0.0f;
			regenAccumulator = 0.0f;
		}
	}

	void heal(int amount) {

		amount = std::max(0, amount);


		int newcurenthealth = currentHealth + amount;
		currentHealth = std::min(newcurenthealth, maxHealth);
	}

	bool isAlive() const {
		return currentHealth > 0;
	}

	float getHealthPercentage() const {
		return static_cast<float>(currentHealth) / maxHealth;
	}
};

HY_DECLARE_ECS_TYPE(Health, "gameplay.health");
