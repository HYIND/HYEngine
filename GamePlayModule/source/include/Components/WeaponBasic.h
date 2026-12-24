#pragma once

#include "ECSCore/IComponent.h"
#include "ECSCore/Entity.h"
#include <vector>

struct WeaponBasic : public IComponent
{
	std::string weaponName;
	int damage = 24;
	int maxAmmo = 30;
	int maxReserveAmmo = 120;
	bool infiniteAmmo = false;		// 备弹无限：换弹不消耗备弹，HUD 显示 ∞
	int64_t fireRate = 200;			// 每发间隔（毫秒）
	int64_t reloadTime = 2000;		// 换弹时间（毫秒）
	float range = 1000.f;			// 有效范围
	float spreadAngle = 0.6f;		// 散布半角（度）
	float recoilPitch = 0.35f;		// 每发抬枪角度（度）
	enum Mode { Single, Auto, Burst } fireMode = Auto;// 射击模式：单发、连发、三连发
};

HY_DECLARE_ECS_TYPE(WeaponBasic, "gameplay.weapon_basic");
