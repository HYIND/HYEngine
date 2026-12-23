#pragma once

#include "ECSCore/IComponent.h"
#include "ECSCore/Entity.h"
#include "WeaponState.h"
#include <vector>

struct WeaponOwner : public IComponent {
	std::vector<Entity> weapons;

	float switchCoolDown = 800.f;

	float curSwitchCoolDown = 0.f;
	int currentIndex = -1;               // -1 表示空手

	Entity weaponSocket;

	WeaponOwner(){}

	Entity getCurrentWeapon() const
	{
		if (weapons.empty() || currentIndex < 0 || currentIndex >= static_cast<int>(weapons.size()))
			return Entity();
		return weapons[currentIndex];
	}

	void switchTo(int index)
	{
		if (index >= 0 && index < weapons.size())
		{
			if (index == currentIndex)
				return;

			currentIndex = index;

			// 重置武器状态（换弹中断、冷却清零等）
			if (auto* state = getCurrentWeapon().tryGetComponent<WeaponState>()) {
				state->isReloading = false;
				state->reloadRemaining = 0.0f;
				state->fireCooldown = 0.0f;
				state->fireHeldLastFrame = false;
				state->reloadHeldLastFrame = false;
			}
			curSwitchCoolDown = switchCoolDown;
		}
	}
};

HY_DECLARE_ECS_TYPE(WeaponOwner, "gameplay.weapon_owner");
