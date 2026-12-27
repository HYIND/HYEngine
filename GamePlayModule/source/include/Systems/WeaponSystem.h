#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"
#include <random>

struct Controller;
struct WeaponBasic;
struct WeaponState;

// 最简第一人称武器系统（Demo M1）：
// - 射线从主相机（第一人称眼睛）沿相机前向发出；
// - 冷却/换弹全部按逻辑 deltaTime 计时，暂停时不会继续走；
// - 命中带 TagCharacter + Health 的存活目标时发出 DamageEvent；命中掩体则挡住子弹；
// - 每次开火发出 WeaponShootEvent（含命中点/法线），供后续枪口/命中特效使用；
// - 按玩家移动状态切换武器 locomotion 动画槽（Idle / Walk / Run，循环播放）；
//   开火 / 换弹是一次性骨骼动画，播完由 AnimationSystem 自动回落到当前 idleAnimator。
// - 右键机瞄（ADS）：按设置支持「按住」或「点击切换」；平滑把枪模移到瞄具对准屏幕中心、
//   收紧相机 FOV，并隐藏 HUD 2D 准星。
// 运行在 postUpdate 且优先级略低于 CameraFollowSystem：相机本帧朝向已更新，瞄准不滞后一帧。
class WeaponSystem : public System
{
public:
	virtual void postUpdate(float deltaTime) override;

private:
	void updatePlayerWeapon(Entity player, float deltaTime, bool allowFire);
	void updateWeapon(Entity player, Entity weapon, const Controller& controller, const WeaponBasic& basic, WeaponState& state, float deltaTime, bool allowFire);
	void updateWeaponAim(Entity player, Entity weapon, Entity camera, const WeaponState& state, float deltaTime);
	void resetWeaponAimForCutscene(Entity player);
	void updateLocomotionAnimator(Entity player, Entity weapon);
	void fireOnce(Entity player, Entity weapon, const WeaponBasic& basic, WeaponState& state);

	std::mt19937 m_rng{ std::random_device{}() };
};

HY_DECLARE_ECS_TYPE(WeaponSystem, "hy.gameplay.system.Weapon");
