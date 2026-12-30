#pragma once

#include "glm/glm.hpp"
#include "Helper/AssetHelper.h"
#include "Helper/DemoRifleAsset.h"
#include "Helper/VX9CarbineAsset.h"

#include <memory>

class SkinnedModel;
struct Skeleton;
class AnimationClip;
struct AnimationGraph;

// 玩家第一人称枪模整套资产（模型 + 骨架 + 动画状态机 + 枪口偏移）。
struct PlayerWeaponModel
{
	std::shared_ptr<SkinnedModel> model;
	std::shared_ptr<Skeleton> skeleton;
	std::shared_ptr<const AnimationGraph> graph; // 枪械状态机资产；由编辑器制作，运行时按路径解析
	glm::vec3 muzzleLocal{ 0.0f };
	// 机瞄准星点本地位置（VX9 反射式瞄具准星点；老 DemoRifle 没有瞄具，用枪身顶部近似）
	glm::vec3 sightLocal{ 0.0f, 0.13f, 0.06f };
	const char* weaponName = "";

	bool valid() const { return model && skeleton && graph; }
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
		gun.graph = AssetHelper::ResolveAnimationGraph(VX9CarbineAsset::kAnimationGraphPath);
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
		gun.graph = AssetHelper::ResolveAnimationGraph(DemoRifleAsset::kAnimationGraphPath);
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
