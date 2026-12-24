#include "Systems/WeaponSystem.h"
#include "Systems/PhysicsSystem.h"
#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"
#include "Helper/AnimatorEventHelper.h"
#include "UiRouter.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace
{
	// 枪械骨骼动画：Fire / Reload 都是播一次（loopCount = 1）的一次性动作，播完后
	// AnimationSystem 会自动回到 idleAnimator（Idle）。没装骨骼动画组的武器（占位方块）直接忽略。
	void PlayWeaponAnimator(Entity weapon, const char* animatorName)
	{
		AnimatorEventHelper::ResetAnimatorGroup(weapon);
		AnimatorEventHelper::PlayAnimator(weapon, animatorName, 1);
	}
}

void WeaponSystem::postUpdate(float deltaTime)
{
	// 过场期间冻结武器逻辑：避免残留的鼠标左键状态在过场中开火
	if (GetUiRouter().InCutscene())
		return;

	// postUpdate 的 deltaTime 单位是毫秒；武器冷却/换弹按秒计时。
	const float dt = std::max(0.0f, deltaTime) * 0.001f;
	auto players = m_world->getEntitiesWith<TagPlayer, Controller>();
	for (Entity player : players)
		updatePlayerWeapon(player, dt);
}

void WeaponSystem::updatePlayerWeapon(Entity player, float deltaTime)
{
	auto* controller = player.tryGetComponent<Controller>();
	auto* owner = player.tryGetComponent<WeaponOwner>();
	if (!controller || !owner)
		return;

	Entity weapon = owner->getCurrentWeapon();
	if (!weapon || !weapon.isValid())
		return;

	auto* basic = weapon.tryGetComponent<WeaponBasic>();
	auto* state = weapon.tryGetComponent<WeaponState>();
	if (!basic || !state)
		return;

	updateWeapon(player, weapon, *controller, *basic, *state, deltaTime);
}

void WeaponSystem::updateWeapon(Entity player, Entity weapon, const Controller& controller, const WeaponBasic& basic, WeaponState& state, float deltaTime)
{
	state.fireCooldown = std::max(0.0f, state.fireCooldown - deltaTime);

	const bool wantFire = controller.getWantToFire();
	const bool wantReload = controller.getWantToReload();

	// 换弹计时（逻辑时间，暂停时停住）
	if (state.isReloading)
	{
		state.reloadRemaining = std::max(0.0f, state.reloadRemaining - deltaTime);
		if (state.reloadRemaining <= 0.0f)
		{
			if (basic.infiniteAmmo)
			{
				// 无限备弹：换弹直接把弹匣补满，不扣备弹
				state.currentAmmo = basic.maxAmmo;
			}
			else
			{
				const int needed = std::max(0, basic.maxAmmo - state.currentAmmo);
				const int loaded = std::min(needed, state.reserveAmmo);
				state.currentAmmo += loaded;
				state.reserveAmmo -= loaded;
			}
			state.isReloading = false;
			std::cout << "[Weapon] reload done ammo=" << state.currentAmmo << "/"
				<< (basic.infiniteAmmo ? "inf" : std::to_string(state.reserveAmmo)) << std::endl;
		}
	}

	// 开始换弹：R 按下沿，或弹匣打空自动换弹
	const bool reloadPressed = wantReload && !state.reloadHeldLastFrame;
	const bool autoReload = state.currentAmmo <= 0;
	if (!state.isReloading && (reloadPressed || autoReload)
		&& state.currentAmmo < basic.maxAmmo && (basic.infiniteAmmo || state.reserveAmmo > 0))
	{
		state.isReloading = true;
		state.reloadRemaining = std::max(0.0f, static_cast<float>(basic.reloadTime) / 1000.0f);
		// 换弹动画：Root 倾斜下压 + 弹匣抽出再插入（Reload clip 1.5s，与 reloadTime 对齐）
		PlayWeaponAnimator(weapon, "Reload");
		std::cout << "[Weapon] reload start (" << state.reloadRemaining << "s)" << std::endl;
	}

	// 开火：半自动只认按下沿；连发按住按冷却连射（三连发暂按连发处理）
	if (!state.isReloading && state.currentAmmo > 0 && state.fireCooldown <= 0.0f && wantFire)
	{
		const bool single = basic.fireMode == WeaponBasic::Single;
		if (!single || !state.fireHeldLastFrame)
			fireOnce(player, weapon, basic, state);
	}

	state.fireHeldLastFrame = wantFire;
	state.reloadHeldLastFrame = wantReload;
	// 换弹时枪体姿态完全交给 Reload 骨骼动画（旧版改本地 Transform 下沉的逻辑已移除）
}

void WeaponSystem::fireOnce(Entity player, Entity weapon, const WeaponBasic& basic, WeaponState& state)
{
	state.currentAmmo -= 1;
	state.fireCooldown = std::max(0.0f, static_cast<float>(basic.fireRate) / 1000.0f);
	// 开火动画：Root 后坐 + Bolt 后滑（连发时每次开火重新起播，形成连续后坐冲击）
	PlayWeaponAnimator(weapon, "Fire");

	glm::vec3 origin(0.0f);
	glm::vec3 direction(0.0f, 0.0f, 1.0f);
	glm::quat rotation;
	glm::vec3 scale;
	bool hasOrigin = false;

	// 优先用主相机：玩家眼睛位置 + 相机前向（准星指向哪里就打到哪里）
	const Entity camera = m_world->GetMainCameraEntity();
	if (camera && m_world->GetWorldTransformNow(camera, origin, rotation, scale))
	{
		direction = glm::normalize(rotation * glm::vec3(0.0f, 0.0f, 1.0f));
		hasOrigin = true;
	}
	else if (m_world->GetWorldTransformNow(player, origin, rotation, scale))
	{
		origin += rotation * glm::vec3(0.0f, 0.7f, 0.0f); // 无相机时退回玩家眼睛高度
		direction = glm::normalize(rotation * glm::vec3(0.0f, 0.0f, 1.0f));
		hasOrigin = true;
	}

	// 散布（射线方向加小角度随机偏转）+ 后坐（直接抬相机 pitch / 随机偏 yaw，
	// controller 是相机朝向的唯一来源，CameraFollowSystem 下一帧自然跟随）
	if (hasOrigin)
	{
		const float spread = std::max(0.0f, basic.spreadAngle);
		if (spread > 1e-4f)
		{
			std::uniform_real_distribution<float> distribution(-1.0f, 1.0f);
			const float yawOffset = glm::radians(spread * distribution(m_rng));
			const float pitchOffset = glm::radians(spread * distribution(m_rng));
			const glm::vec3 right = glm::normalize(rotation * glm::vec3(1.0f, 0.0f, 0.0f));
			const glm::vec3 up = glm::normalize(rotation * glm::vec3(0.0f, 1.0f, 0.0f));
			direction = glm::normalize(direction + right * std::tan(yawOffset) + up * std::tan(pitchOffset));
		}
		const float recoil = std::max(0.0f, basic.recoilPitch);
		if (recoil > 0.0f)
		{
			if (auto* controller = player.tryGetComponent<Controller>())
			{
				std::uniform_real_distribution<float> distribution(-1.0f, 1.0f);
				controller->pitch = std::clamp(controller->pitch + recoil * (0.8f + 0.2f * distribution(m_rng)), -89.0f, 89.0f);
				controller->yaw += recoil * 0.35f * distribution(m_rng);
			}
		}
	}

	WeaponShootEvent event{};
	event.source = player;
	event.weapon = weapon;
	event.origin = origin;
	event.direction = direction;

	if (hasOrigin)
	{
		if (auto* physicsSystem = m_world->getSystem<PhysicsSystem>())
		{
			const float range = std::max(0.0f, basic.range);
			const std::vector<RaycastHit> hits = physicsSystem->raycastAll(origin, origin + direction * range);
			for (const RaycastHit& hit : hits)
			{
				if (!hit.hit || !hit.hitEntity)
					continue;
				// 射线起点在玩家自己胶囊里：跳过射手自身，继续找后面的命中
				if (hit.hitEntity == player || hit.hitEntity.hasComponent<TagPlayer>())
					continue;

				event.hit = true;
				event.hitEntity = hit.hitEntity;
				event.hitPoint = hit.hitPoint;
				event.hitNormal = hit.hitNormal;

				if (hit.hitEntity.hasComponent<TagCharacter>())
				{
					if (auto* health = hit.hitEntity.tryGetComponent<Health>(); health && health->isAlive() && !health->isInvulnerable)
					{
						m_world->Emit<DamageEvent>(DamageEvent{
							.target = hit.hitEntity,
							.source = player,
							.damage = basic.damage
						});
					}
				}
				break; // 第一个命中（角色或掩体）挡住子弹
			}
		}
	}

	m_world->Emit<WeaponShootEvent>(event);

	std::cout << "[Weapon] fire ammo=" << state.currentAmmo << "/" << state.reserveAmmo;
	if (event.hit)
		std::cout << " hit=" << event.hitEntity.getId() << " at (" << event.hitPoint.x << ", " << event.hitPoint.y << ", " << event.hitPoint.z << ")";
	else
		std::cout << " hit=none";
	std::cout << std::endl;
}
