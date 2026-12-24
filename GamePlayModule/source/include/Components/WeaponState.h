#pragma once

#include "ECSCore/IComponent.h"
#include "glm/glm.hpp"

// 运行时武器状态：弹药 + 按逻辑 deltaTime 推进的冷却/换弹计时（暂停时自然停住）。
struct WeaponState : public IComponent
{
	int currentAmmo = 30;
	int reserveAmmo = 120;

	float fireCooldown = 0.0f;		// 剩余射击间隔（秒）
	float reloadRemaining = 0.0f;	// 剩余换弹时间（秒）
	bool isReloading = false;

	// 输入边沿检测（半自动开火 / 换弹键），仅运行时
	bool fireHeldLastFrame = false;
	bool reloadHeldLastFrame = false;

	WeaponState() = default;
	WeaponState(int currentAmmo, int reserveAmmo) : currentAmmo(currentAmmo), reserveAmmo(reserveAmmo) {}
};

HY_DECLARE_ECS_TYPE(WeaponState, "gameplay.weapon_state");
