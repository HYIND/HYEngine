#include "Factory/PlayerFactory.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "PlatformRuntimeComponents.h"
#include "GamePlayComponents.h"
#include "Input/Components/PlayerInput.h"
#include "UserSettings.h"

#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"
#include "VulkanRenderEngine/Base/Skeleton.h"
#include "VulkanRenderEngine/Base/AnimationClip.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "Helper/AssetHelper.h"
#include "Helper/DemoRifleAsset.h"

#include "glm/gtx/quaternion.hpp"
#include <algorithm>

namespace
{
	constexpr float kPlayerCapsuleRadius = 0.35f;
	constexpr float kPlayerCapsuleHeight = 1.8f;

	// 第一人称步枪相对相机的本地摆位：右下方、枪管朝前。
	// 叠加层按 firstPersonScale 再压一次深度/横向尺寸（80/50/0.1 时横向 ≈0.18、深度 ≈0.1），
	// 所以这里放在 ~1m 远处，变换后枪体中心在相机前 ~0.105m，枪托末端仍在近裁剪面（0.05）之外。
	constexpr glm::vec3 kGunLocalPosition(0.34f, -0.24f, 1.05f);
	// 绕 Y 轴轻微内收（负角度把 +Z 枪管往屏幕中心带一点），避免枪口直愣愣平行视线
	constexpr float kGunLocalYawDegrees = -4.0f;

	// 旧方块占位枪模尺寸：仅在枪械资产解析不到（宿主未接解析服务 / 资产被删）时兜底。
	constexpr glm::vec3 kGunHalfExtents(0.075f, 0.065f, 0.34f);
}

Entity PlayerFactory::CreatePlayer(World& world, const PlayerSpawnParams& params)
{
	Entity player = world.createEntity();

	// Gameplay-only tags / input components are added here rather than in the editor scene.
	player.addComponent<TagCharacter>();
	player.addComponent<TagPlayer>();
	// LocalInputSystem only feeds input to entities that have TagCurrentControl + PlayerInput.
	player.addComponent<TagCurrentControl>();

	auto& transform = player.addComponent<Transform>();
	transform.position = params.position;
	transform.rotation = params.rotation;

	player.addComponent<PlayerInput>();
	// Controller defaults: yaw = 90 (looks along +Z), pitch = 0; 灵敏度取用户设置（默认 1.0）。
	auto& controller = player.addComponent<Controller>();
	controller.mouseSensitivity = GetUserSettings().MouseSensitivity();
	player.addComponent<Movement>();
	// 呼吸回血：3 秒未受伤后每秒恢复 10 点生命（demo 容错，降低连续受击压力）。
	auto& health = player.addComponent<Health>();
	health.regenDelaySeconds = 3.0f;
	health.regenPerSecond = 10.0f;

	auto& physics = player.addComponent<Physics>();
	physics.bodyType = Physics::BodyType::Dynamic;
	physics.isSensor = false;
	physics.isBullet = true;
	physics.isCharacter = true;
	physics.walkSpeed = 6.0f;
	physics.jumpSpeed = 5.0f;
	physics.collisionShape.AddCapsuleShape(
		kPlayerCapsuleRadius,
		std::max(0.0f, kPlayerCapsuleHeight - kPlayerCapsuleRadius * 2.0f));

	// First-person view: the player body is intentionally not rendered yet.
	// When a body model is added later, keep its Renderable::visible = false for SceneView or separate it.
	return player;
}

Entity PlayerFactory::CreateFirstPersonCamera(World& world, Entity target, const PlayerSpawnParams& params)
{
	Entity camera = world.createEntity();

	const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
	const glm::vec3 front(0.0f, 0.0f, 1.0f); // matches Controller's default yaw = 90

	auto& transform = camera.addComponent<Transform>();
	transform.position = params.position + params.eyeOffset;
	// Transform forward is rotation * (0,0,1); CameraFollowSystem uses quatLookAt(-front, up).
	transform.rotation = glm::quatLookAt(-glm::normalize(front), worldUp);

	auto& cameraComponent = camera.addComponent<CameraComponent>();
	cameraComponent.fov = params.cameraFov;
	cameraComponent.nearPlane = 0.05f;
	cameraComponent.farPlane = 800.0f;
	cameraComponent.worldUp = worldUp;

	auto& follow = camera.addComponent<CameraFollow>();
	follow.target = target;
	follow.offset = params.eyeOffset;
	follow.firstPersonControl = true;

	world.SetMainCamera(camera);
	return camera;
}

Entity PlayerFactory::CreateDefaultWeapon(World& world, Entity camera)
{
	Entity weapon = world.createEntity();
	weapon.addComponent<TagWeapon>();

	auto& transform = weapon.addComponent<Transform>();
	transform.position = kGunLocalPosition;
	transform.rotation = glm::angleAxis(glm::radians(kGunLocalYawDegrees), glm::vec3(0.0f, 1.0f, 0.0f));
	transform.scale = glm::vec3(1.0f);
	if (camera && camera.hasComponent<Transform>())
		world.SetParent(weapon, camera);

	auto& basic = weapon.addComponent<WeaponBasic>();
	basic.weaponName = "Demo Rifle";
	basic.damage = 25;
	basic.maxAmmo = 30;
	basic.maxReserveAmmo = 120;
	basic.infiniteAmmo = true; // demo 不卡弹药：弹匣仍需换弹，但备弹无限（HUD 显示 ∞）
	basic.fireRate = 110;     // 毫秒/发
	basic.reloadTime = 1500;  // 毫秒
	basic.range = 200.0f;
	basic.fireMode = WeaponBasic::Auto;

	weapon.addComponent<WeaponState>(basic.maxAmmo, basic.maxReserveAmmo);

	// 正式枪模：编辑器导入的 DemoRifle（888 顶点低模步枪，Root/Bolt/Magazine 三根骨骼，
	// Idle/Fire/Reload 三段动画），走第一人称叠加层（顶点阶段按相机 firstPersonFov/firstPersonScale 拉近）。
	// 按工程内资产路径取（重新导入只换 GUID，路径不变），不写死 GUID。
	auto skinnedModel = AssetHelper::ResolveSkinnedModel(DemoRifleAsset::kSkinnedModelPath);
	if (skinnedModel)
	{
		auto& renderModel = weapon.addComponent<RenderSkinnedModel>();
		renderModel.model = skinnedModel;
		renderModel.trans = glm::mat4(1.0f);
		renderModel.visible = true;
		renderModel.overlayTarget = RenderOverlayDef::FirstPersonView;

		const auto skeleton = AssetHelper::ResolveSkeleton(DemoRifleAsset::kSkeletonPath);
		const auto idleClip = AssetHelper::ResolveAnimationClip(DemoRifleAsset::kIdleClipPath);
		const auto fireClip = AssetHelper::ResolveAnimationClip(DemoRifleAsset::kFireClipPath);
		const auto reloadClip = AssetHelper::ResolveAnimationClip(DemoRifleAsset::kReloadClipPath);
		if (skeleton && idleClip && fireClip && reloadClip)
		{
			// Idle 作为 idleAnimator 常驻循环；Fire/Reload 由 WeaponSystem 在开火/换弹时各播一次（播完自动回 Idle）。
			// 这里的动画组是运行时直接绑好骨架与 clip 的，不参与场景序列化，所以不需要 skeletonGuid。
			auto& group = weapon.addComponent<SkeletonAnimatorGroup>();
			group.skeleton = skeleton;
			group.AddAnimator("Idle", idleClip, skeleton);
			group.AddAnimator("Fire", fireClip, skeleton);
			group.AddAnimator("Reload", reloadClip, skeleton);
			group.defaultAnimator = "Idle";
			group.idleAnimator = "Idle";
		}
		return weapon;
	}

	// 兜底占位枪模：宿主没接资产解析服务或枪械资产被删时仍能开火（深色小方块，同样走第一人称叠加层）。
	auto& renderModel = weapon.addComponent<RenderStaticModel>();
	renderModel.model = RenderHelper::GetCubeModel(kGunHalfExtents, 1.0f);
	if (renderModel.model)
	{
		for (auto& info : renderModel.model->GetMeshInfos())
		{
			if (info.material)
			{
				info.material->SetAlbedo(glm::vec3(0.12f, 0.12f, 0.14f));
				info.material->SetMetallic(0.6f);
				info.material->SetRoughness(0.45f);
			}
		}
	}
	renderModel.trans = glm::mat4(1.0f);
	renderModel.visible = true;
	renderModel.overlayTarget = RenderOverlayDef::FirstPersonView;

	return weapon;
}

Entity PlayerFactory::CreatePlayerWithCamera(World& world, const PlayerSpawnParams& params)
{
	Entity player = CreatePlayer(world, params);
	Entity camera = CreateFirstPersonCamera(world, player, params);
	Entity weapon = CreateDefaultWeapon(world, camera);

	auto& owner = player.addComponent<WeaponOwner>();
	owner.weapons.push_back(weapon);
	owner.currentIndex = 0;
	owner.weaponSocket = camera;

	return player;
}
