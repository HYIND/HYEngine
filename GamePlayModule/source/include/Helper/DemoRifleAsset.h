#pragma once

#include "glm/glm.hpp"

// 「Demo Rifle」低模步枪资产（源：ArtSource/WeaponDemoRifle/DemoRifle.fbx，编辑器导入到工程 Asset/Weapon/DemoRifle）。
// 这里按工程内资源路径引用（与 TestFPSDemo.project 里 assetmetas 的 "path" 一致），不写死 GUID：
// 编辑器里删掉重导后 GUID 会变，但只要 FBX 还是导入到 Asset/Weapon/DemoRifle 且文件名不变，路径就不变。
// 模型轴向（烘焙后）：枪管 +Z、上 +Y、右 +X，原点在机匣附近，尺寸约 0.11 x 0.37 x 0.88 m。
// （路径分隔符写 / 或 \ 都可以，EngineRuntime 查找时会统一成工程里保存的格式。）
namespace DemoRifleAsset
{
	constexpr const char* kSkinnedModelPath = "Asset\\Weapon\\DemoRifle\\SkinnedModel_1_DemoRifle.fbx.meta";
	constexpr const char* kSkeletonPath = "Asset\\Weapon\\DemoRifle\\Skeleton_1_DemoRifle.fbx.meta";
	constexpr const char* kIdleClipPath = "Asset\\Weapon\\DemoRifle\\AnimationClip_1_DemoRifle.fbx.meta";   // FBX take 0: Idle（2.0s 循环）
	constexpr const char* kFireClipPath = "Asset\\Weapon\\DemoRifle\\AnimationClip_2_DemoRifle.fbx.meta";   // FBX take 1: Fire（0.167s 后坐）
	constexpr const char* kReloadClipPath = "Asset\\Weapon\\DemoRifle\\AnimationClip_3_DemoRifle.fbx.meta"; // FBX take 2: Reload（1.5s 倾斜+抽匣）
	// 旧枪备用状态机资产（可选；没有时武器只显示绑定姿态）
	constexpr const char* kAnimationGraphPath = "Asset\\Weapon\\DemoRifle\\DemoRifle_AnimGraph.meta";

	// 枪口在模型本地空间的位置（对应 Blender 枪口前端 (0, -0.502, 0.024)）；
	// 粒子闪光/弹道拖尾用它定位枪口，改了模型枪管长度要一起改。
	constexpr glm::vec3 kMuzzleLocal(0.0f, 0.024f, 0.53f);
}
