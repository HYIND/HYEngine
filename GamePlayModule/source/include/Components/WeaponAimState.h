#pragma once

#include "ECSCore/IComponent.h"
#include "glm/glm.hpp"

// 运行时机瞄（ADS）状态：不参与场景序列化，由 PlayerFactory 创建武器时添加。
// 两套枪模本地姿态（相对第一人称相机）+ 当前过渡进度；WeaponSystem 每帧推进 aimProgress
// 并把插值后的姿态写回枪模 Transform，同时按进度缩放主相机 FOV。
struct WeaponAimState : public IComponent
{
	// 腰射姿态（右手持枪；与 PlayerFactory 的 kGunLocalPosition / kGunLocalYawDegrees 一致）
	glm::vec3 hipLocalPosition{ -0.34f, -0.24f, 1.05f };
	float hipYawDegrees = 4.0f;

	// 机瞄准星点对到相机正前方（屏幕中心）时的枪模姿态
	glm::vec3 adsLocalPosition{ 0.0f, -0.152f, 0.963f };
	float adsYawDegrees = 0.0f;

	// 武器层独立投影。腰射参数从挂接的相机读取，过场和退出机瞄时恢复。
	float hipViewFov = 50.0f;
	float hipViewScale = 0.1f;
	float adsViewFov = 50.0f;
	float adsViewScale = 0.1f;

	// 运行时状态
	float aimProgress = 0.0f;		// 0 = 腰射，1 = 机瞄（指数平滑）
	float readyProgress = 0.0f;		// 0 = 枪放低，1 = 已举到腰射位置（开场入场动画）
	bool aimToggleActive = false;	// 点击切换模式下当前是开还是关
};

HY_DECLARE_ECS_TYPE(WeaponAimState, "gameplay.weapon_aim_state");
