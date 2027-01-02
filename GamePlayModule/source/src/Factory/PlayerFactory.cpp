#include "Factory/PlayerFactory.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "PlatformRuntimeComponents.h"
#include "GamePlayComponents.h"
#include "Components/WeaponAimState.h"
#include "Input/Components/PlayerInput.h"
#include "UserSettings.h"

#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"
#include "VulkanRenderEngine/Base/Skeleton.h"
#include "VulkanRenderEngine/Base/AnimationClip.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "Helper/AssetHelper.h"
#include "Helper/PlayerWeaponAsset.h"

#include "glm/gtx/quaternion.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>

namespace
{
	constexpr float kPlayerCapsuleRadius = 0.35f;
	constexpr float kPlayerCapsuleHeight = 1.8f;

	// 第一人称步枪相对相机的本地摆位：右手持枪（屏幕右下方）、枪管朝前。
	// 相机用 quatLookAt(-front, up) 构造，其局部 +X 指向屏幕左（与 CameraHelper 的 right = cross(front, up) 反向），
	// 所以右手侧取负 X。叠加层按 firstPersonScale 再压一次深度/横向尺寸（80/50/0.1 时横向 ≈0.18、深度 ≈0.1），
	// 所以这里放在 ~1m 远处，变换后枪体中心在相机前 ~0.105m，枪托末端仍在近裁剪面（0.05）之外。
	constexpr glm::vec3 kGunLocalPosition(-0.34f, -0.24f, 1.05f);
	// 绕 Y 轴轻微内收（正角度把 +Z 枪管往屏幕中心/左侧带一点），避免枪口直愣愣平行视线
	constexpr float kGunLocalYawDegrees = 4.0f;

	// 旧方块占位枪模尺寸：仅在枪械资产解析不到（宿主未接解析服务 / 资产被删）时兜底。
	constexpr glm::vec3 kGunHalfExtents(0.075f, 0.065f, 0.34f);

	// VX9 镜片在资产中为不透明材质，运行时改成低透明度以透出场景。准星由 HUD 绘制。
	void MakeOpticLensTransparent(const std::shared_ptr<SkinnedModel>& model, const char* weaponName)
	{
		if (!model || !weaponName || std::strcmp(weaponName, VX9CarbineAsset::kWeaponName) != 0)
			return;
		for (auto& info : model->GetMeshInfos())
		{
			const auto& material = info.material;
			if (!material)
				continue;
			// VX9 的 7 个材质里只有瞄具玻璃 roughness ≈ 0.10，其余都 ≥ 0.30
			if (material->GetRoughness() <= 0.15f && material->GetAlphaMode() == AlphaMode::Opaque)
			{
				material->SetAlpahMode(AlphaMode::Blend);
				material->SetOpacity(0.10f);
			}
		}
	}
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
	const glm::vec3 spawnForward = params.rotation * glm::vec3(0.0f, 0.0f, 1.0f);
	if (glm::dot(glm::vec2(spawnForward.x, spawnForward.z), glm::vec2(spawnForward.x, spawnForward.z)) > 1e-6f)
		controller.yaw = glm::degrees(std::atan2(spawnForward.z, spawnForward.x));
	controller.pitch = std::clamp(params.cameraPitch, -89.0f, 89.0f);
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
	// 玩家基准速度即跑动速度（原 6.0 略降）；走路由 Movement::speedScale=0.55 缩放到约 3.0 m/s。
	physics.walkSpeed = 5.5f;
	physics.jumpSpeed = 5.0f;
	physics.stepHeight = 0.35f; // 平地最多自动跨 0.35m 台阶/路沿，翻不过路障与车辆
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
	const glm::vec3 yawForward = params.rotation * glm::vec3(0.0f, 0.0f, 1.0f);
	const float yawRadians = std::atan2(yawForward.z, yawForward.x);
	const float pitchRadians = glm::radians(std::clamp(params.cameraPitch, -89.0f, 89.0f));
	const glm::vec3 front(
		std::cos(yawRadians) * std::cos(pitchRadians),
		std::sin(pitchRadians),
		std::sin(yawRadians) * std::cos(pitchRadians));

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

	// 优先新枪 VX9 Carbine（Asset/Weapon/VX9_Arms）；还没导入时自动退回旧 DemoRifle。
	const PlayerWeaponModel gun = PlayerWeaponAsset::ResolvePreferred();

	auto& basic = weapon.addComponent<WeaponBasic>();
	basic.weaponName = gun.valid() ? gun.weaponName : "Demo Rifle";
	basic.damage = 25;
	basic.maxAmmo = 30;
	basic.maxReserveAmmo = 120;
	basic.infiniteAmmo = true; // demo 不卡弹药：弹匣仍需换弹，但备弹无限（HUD 显示 ∞）
	basic.fireRate = 110;     // 毫秒/发
	basic.reloadTime = 1500;  // 毫秒
	basic.range = 200.0f;
	basic.fireMode = WeaponBasic::Auto;

	weapon.addComponent<WeaponState>(basic.maxAmmo, basic.maxReserveAmmo);

	// 机瞄（ADS）姿态：把准星点对到相机光轴上（屏幕中心）。机瞄时准星点位于相机前
	auto& aimState = weapon.addComponent<WeaponAimState>();
	aimState.hipLocalPosition = kGunLocalPosition;
	aimState.hipYawDegrees = kGunLocalYawDegrees;
	if (camera && camera.isValid())
	{
		if (const auto* lens = camera.tryGetComponent<CameraComponent>())
		{
			aimState.hipViewFov = lens->firstPersonFov;
			aimState.hipViewScale = lens->firstPersonScale;
		}
	}
	const bool vx9 = gun.valid() && std::strcmp(gun.weaponName, VX9CarbineAsset::kWeaponName) == 0;
	// 拉近瞄具，同时给枪托保留近裁剪余量。第一人称 FOV 不影响场景的放大倍率。
	const float sightDepth = vx9 ? 0.70f : 1.0f;
	aimState.adsViewFov = vx9 ? 22.0f : aimState.hipViewFov;
	aimState.adsViewScale = vx9 ? 0.26f : aimState.hipViewScale;
	const glm::vec3 sightLocal = gun.valid() ? gun.sightLocal : glm::vec3(0.0f, 0.13f, 0.06f);
	aimState.adsLocalPosition = glm::vec3(-sightLocal.x, -sightLocal.y, sightDepth - sightLocal.z);
	aimState.adsYawDegrees = 0.0f;

	// VX9_Arms 与旧 DemoRifle 按各自骨架和动画图加载。
	// 走第一人称叠加层（顶点阶段按相机 firstPersonFov/firstPersonScale 拉近）。
	// 按工程内资产路径取（重新导入只换 GUID，路径不变），不写死 GUID。
	if (gun.model)
	{
		MakeOpticLensTransparent(gun.model, gun.weaponName);

		auto& renderModel = weapon.addComponent<RenderSkinnedModel>();
		renderModel.model = gun.model;
		renderModel.trans = glm::mat4(1.0f);
		renderModel.visible = true;
		renderModel.overlayTarget = RenderOverlayDef::FirstPersonView;

		if (gun.valid())
		{
			// 枪械状态机完全由 AnimationGraph 资产驱动（编辑器「动画状态机」制作），代码不再运行时拼图。
			// 武器实体是 PlayerFactory 运行时生成的，不走场景序列化；按路径解析到资产后再按图内
			// clipGuid 预加载需要的 AnimationClip（与 SceneCodec 加载场景内 AnimationController 的做法一致）。
			// 注意：即使图资产缺失也必须挂上 AnimationController + 骨架，否则没有 SkeletonPose，
			// 蒙皮网格算不出 palette 会直接渲染不出来（不是退回绑定姿态，是直接不可见）。
			auto& ctrl = weapon.addComponent<AnimationController>();
			ctrl.SetSkeleton(gun.skeleton, {});

			if (gun.graph && !gun.graph->states.empty())
			{
				for (const auto& st : gun.graph->states)
				{
					if (st.clipGuid.empty() || ctrl.GetClip(st.clipGuid))
						continue;
					if (auto clip = AssetHelper::ResolveAnimationClip(st.clipGuid.c_str()))
						ctrl.SetClip(st.clipGuid, clip);
				}

				ctrl.SetGraph(gun.graph, {});
			}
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
