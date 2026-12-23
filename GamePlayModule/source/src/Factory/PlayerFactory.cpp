#include "Factory/PlayerFactory.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "PlatformRuntimeComponents.h"
#include "GamePlayComponents.h"
#include "Input/Components/PlayerInput.h"
#include "UserSettings.h"

#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "VulkanRenderEngine/General/RenderHelper.h"

#include "glm/gtx/quaternion.hpp"
#include <algorithm>

namespace
{
	constexpr float kPlayerCapsuleRadius = 0.35f;
	constexpr float kPlayerCapsuleHeight = 1.8f;

	// 占位枪模在相机本地空间的偏移：右下方、朝前。
	// 第一人称叠加层会按 firstPersonScale 把它整体拉近到相机前 ~0.12m 处渲染，
	// 因此这里放在 ~1.2m 远处，变换后深度仍在近裁剪面（0.05）之外。
	constexpr glm::vec3 kGunLocalPosition(0.42f, -0.27f, 1.20f);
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
	player.addComponent<Health>();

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
	cameraComponent.farPlane = 500.0f;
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
	transform.rotation = glm::identity<glm::quat>();
	transform.scale = glm::vec3(1.0f);
	if (camera && camera.hasComponent<Transform>())
		world.SetParent(weapon, camera);

	auto& basic = weapon.addComponent<WeaponBasic>();
	basic.weaponName = "Demo Rifle";
	basic.damage = 25;
	basic.maxAmmo = 30;
	basic.maxReserveAmmo = 120;
	basic.fireRate = 110;     // 毫秒/发
	basic.reloadTime = 1500;  // 毫秒
	basic.range = 200.0f;
	basic.fireMode = WeaponBasic::Auto;

	weapon.addComponent<WeaponState>(basic.maxAmmo, basic.maxReserveAmmo);

	// 占位枪模：深色小方块，走第一人称叠加层（顶点阶段按相机 firstPersonFov/firstPersonScale 拉近，贴墙不穿模）。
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
