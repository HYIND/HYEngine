#pragma once

#include "glm/glm.hpp"

// 「VX9 Carbine」暗色赛博战术卡宾枪（源：ArtSource/WeaponVX9/VX9_Carbine.fbx）。
// 与 DemoRifle 并存的一套新枪资产，导入到工程 Asset/Weapon/VX9_Carbine/ 下；
// 路径与编辑器导入生成的 meta 命名规则一致（SkinnedModel_1_<文件名>.meta 等），按路径引用、不写死 GUID。
// 坐标约定与 DemoRifle 相同：枪管 +Z、上 +Y、右 +X，原点在机匣附近，约 0.11 x 0.36 x 0.95 m。
namespace VX9CarbineAsset
{
	constexpr const char* kWeaponName = "VX9 Carbine";
	constexpr const char* kFolder = "Asset\\Weapon\\VX9_Carbine";
	constexpr const char* kSkinnedModelPath = "Asset\\Weapon\\VX9_Carbine\\SkinnedModel_1_VX9_Carbine.fbx.meta";
	constexpr const char* kSkeletonPath = "Asset\\Weapon\\VX9_Carbine\\Skeleton_1_VX9_Carbine.fbx.meta";
	constexpr const char* kIdleClipPath = "Asset\\Weapon\\VX9_Carbine\\AnimationClip_Idle_VX9_Carbine.fbx.meta";   // FBX take 0: Idle（2.0s 循环）
	constexpr const char* kFireClipPath = "Asset\\Weapon\\VX9_Carbine\\AnimationClip_Fire_VX9_Carbine.fbx.meta";   // FBX take 1: Fire（0.167s 后坐）
	constexpr const char* kReloadClipPath = "Asset\\Weapon\\VX9_Carbine\\AnimationClip_Reload_VX9_Carbine.fbx.meta"; // FBX take 2: Reload（1.5s）
	constexpr const char* kWalkClipPath = "Asset\\Weapon\\VX9_Carbine\\AnimationClip_Walk_VX9_Carbine.fbx.meta";   // FBX take 3: Walk（1.0s 循环）
	constexpr const char* kRunClipPath = "Asset\\Weapon\\VX9_Carbine\\AnimationClip_Run_VX9_Carbine.fbx.meta";    // FBX take 4: Run（0.6s 循环）
	// 武器状态机资产（编辑器里新建的 AnimationGraph，放 Asset/AniamtionGraphs/ 下，与工程库路径一致）
	constexpr const char* kAnimationGraphPath = "Asset\\AniamtionGraphs\\VX9_Carbine_AnimGraph.meta";

	// 枪口在模型本地空间的位置（对应 Blender 枪口前端 (0, -0.566, 0.032)，再沿枪管前伸一点给粒子起点）；
	// 改了模型枪管长度要一起改。
	constexpr glm::vec3 kMuzzleLocal(0.0f, 0.032f, 0.594f);

	// 反射式瞄具的准星发光点本地位置（Blender (0, -0.037, 0.152) → 引擎本地 (0, 0.152, 0.037)）；
	// 机瞄姿态把这一点对到相机光轴上，改了瞄具位置要一起改。
	constexpr glm::vec3 kSightLocal(0.0f, 0.152f, 0.037f);
}
