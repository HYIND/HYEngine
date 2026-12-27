#pragma once

#include "glm/glm.hpp"
#include "Helper/AssetHelper.h"
#include "Helper/DemoRifleAsset.h"
#include "Helper/VX9CarbineAsset.h"

#include <memory>

class SkinnedModel;
struct Skeleton;
class AnimationClip;

// 玩家第一人称枪模整套资产（模型 + 骨架 + Idle/Fire/Reload + 可选 Walk/Run 移动动画 + 枪口偏移）。
struct PlayerWeaponModel
{
	std::shared_ptr<SkinnedModel> model;
	std::shared_ptr<Skeleton> skeleton;
	std::shared_ptr<AnimationClip> idle;
	std::shared_ptr<AnimationClip> fire;
	std::shared_ptr<AnimationClip> reload;
	std::shared_ptr<AnimationClip> walk;	// 可选：老 DemoRifle 没有移动动画，留空时退回 Idle
	std::shared_ptr<AnimationClip> run;
	glm::vec3 muzzleLocal{ 0.0f };
	// 机瞄准星点本地位置（VX9 反射式瞄具准星点；老 DemoRifle 没有瞄具，用枪身顶部近似）
	glm::vec3 sightLocal{ 0.0f, 0.13f, 0.06f };
	const char* weaponName = "";

	bool valid() const { return model && skeleton && idle && fire && reload; }
};

// 新枪（VX9 Carbine）优先；工程里还没导入 VX9 的 meta 时自动退回旧的 DemoRifle，
// 两者都没有才返回空（PlayerFactory 用占位方块兜底）。
namespace PlayerWeaponAsset
{
	inline PlayerWeaponModel ResolveVX9()
	{
		PlayerWeaponModel gun;
		gun.model = AssetHelper::ResolveSkinnedModel(VX9CarbineAsset::kSkinnedModelPath);
		gun.skeleton = AssetHelper::ResolveSkeleton(VX9CarbineAsset::kSkeletonPath);
		gun.idle = AssetHelper::ResolveAnimationClip(VX9CarbineAsset::kIdleClipPath);
		gun.fire = AssetHelper::ResolveAnimationClip(VX9CarbineAsset::kFireClipPath);
		gun.reload = AssetHelper::ResolveAnimationClip(VX9CarbineAsset::kReloadClipPath);
		gun.walk = AssetHelper::ResolveAnimationClip(VX9CarbineAsset::kWalkClipPath);
		gun.run = AssetHelper::ResolveAnimationClip(VX9CarbineAsset::kRunClipPath);
		gun.muzzleLocal = VX9CarbineAsset::kMuzzleLocal;
		gun.sightLocal = VX9CarbineAsset::kSightLocal;
		gun.weaponName = VX9CarbineAsset::kWeaponName;
		return gun;
	}

	inline PlayerWeaponModel ResolveLegacyRifle()
	{
		PlayerWeaponModel gun;
		gun.model = AssetHelper::ResolveSkinnedModel(DemoRifleAsset::kSkinnedModelPath);
		gun.skeleton = AssetHelper::ResolveSkeleton(DemoRifleAsset::kSkeletonPath);
		gun.idle = AssetHelper::ResolveAnimationClip(DemoRifleAsset::kIdleClipPath);
		gun.fire = AssetHelper::ResolveAnimationClip(DemoRifleAsset::kFireClipPath);
		gun.reload = AssetHelper::ResolveAnimationClip(DemoRifleAsset::kReloadClipPath);
		gun.muzzleLocal = DemoRifleAsset::kMuzzleLocal;
		gun.weaponName = "Demo Rifle";
		return gun;
	}

	inline PlayerWeaponModel ResolvePreferred()
	{
		PlayerWeaponModel gun = ResolveVX9();
		if (gun.valid())
			return gun;
		return ResolveLegacyRifle();
	}
}
