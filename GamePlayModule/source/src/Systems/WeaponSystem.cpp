#include "Systems/WeaponSystem.h"
#include "Systems/PhysicsSystem.h"
#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "Components/CameraComponent.h"
#include "Components/Movement.h"
#include "Components/WeaponAimState.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"
#include "Helper/AnimatorEventHelper.h"
#include "Input/Components/PlayerInput.h"
#include "Input/EngineKey.h"
#include "Render/Components/SkeletonAnimatorGroup.h"
#include "UiRouter.h"
#include "UserSettings.h"

#include "glm/gtc/quaternion.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace
{
	// 机瞄：相机 FOV 按设置里的基础 FOV 等比缩小（80 → 64），类似红点镜的轻微放大
	constexpr float kAdsFovScale = 0.80f;
	// 机瞄过渡：指数平滑速度，约 0.2s 到位
	constexpr float kAdsBlendSpeed = 14.0f;
	// 机瞄时散布收紧到腰射的 40%
	constexpr float kAdsSpreadScale = 0.40f;
	// 后坐力平滑模型：
	// - 每发只累加目标偏移，实际偏移每帧指数追随目标（把每发的阶跃抹成连续上抬）；
	// - 连发期间目标缓慢回正，停火超过延迟后加快回正，避免每发之间掉回一大截的锯齿脉冲。
	constexpr float kRecoilFollowSpeed = 22.0f;			// 实际偏移追随目标的速度（1/s）
	constexpr float kRecoilRecoverSpeedFiring = 2.0f;	// 连发（未停火）期间目标回收速度（1/s）
	constexpr float kRecoilRecoverDelay = 0.15f;		// 停火后开始快回正的延迟（秒）
	constexpr float kRecoilRecoverSpeedIdle = 8.0f;		// 停火后目标回收速度（1/s）

	// 每帧把实际后坐偏移平滑追向目标，并按停火/连发状态回收目标
	void RecoverRecoil(Controller& controller, float dt)
	{
		if (dt <= 0.0f)
			return;
		controller.recoilIdleTime += dt;

		const float recoverSpeed = controller.recoilIdleTime >= kRecoilRecoverDelay
			? kRecoilRecoverSpeedIdle : kRecoilRecoverSpeedFiring;
		const float recover = 1.0f - std::exp(-recoverSpeed * dt);
		controller.recoilTargetPitch -= controller.recoilTargetPitch * recover;
		controller.recoilTargetYaw -= controller.recoilTargetYaw * recover;
		if (std::abs(controller.recoilTargetPitch) < 1e-3f)
			controller.recoilTargetPitch = 0.0f;
		if (std::abs(controller.recoilTargetYaw) < 1e-3f)
			controller.recoilTargetYaw = 0.0f;

		const float follow = 1.0f - std::exp(-kRecoilFollowSpeed * dt);
		if (std::abs(controller.recoilTargetPitch) > 1e-5f || std::abs(controller.recoilPitchRecovery) > 1e-5f)
		{
			const float oldOffset = controller.recoilPitchRecovery;
			const float newOffset = oldOffset + (controller.recoilTargetPitch - oldOffset) * follow;
			controller.pitch = std::clamp(controller.pitch + (newOffset - oldOffset), -89.0f, 89.0f);
			controller.recoilPitchRecovery = newOffset;
		}
		if (std::abs(controller.recoilTargetYaw) > 1e-5f || std::abs(controller.recoilYawRecovery) > 1e-5f)
		{
			const float oldOffset = controller.recoilYawRecovery;
			const float newOffset = oldOffset + (controller.recoilTargetYaw - oldOffset) * follow;
			controller.yaw += newOffset - oldOffset;
			controller.recoilYawRecovery = newOffset;
		}
	}
	// Hitscan shots remain instantaneous; this fixed momentum approximates what a bullet
	// transfers to a Dynamic prop (penetrating light props, barely moving heavy ones).
	constexpr float kBulletImpactMomentum = 0.8f;

	// 枪模本地姿态插值：位置 + 绕 Y 轴 yaw；progress 已平滑，再套 smoothstep 让起手/收手更柔
	void ApplyAimPose(Entity weapon, const WeaponAimState& aim)
	{
		auto* transform = weapon.tryGetComponent<Transform>();
		if (!transform)
			return;
		const float t = aim.aimProgress * aim.aimProgress * (3.0f - 2.0f * aim.aimProgress);
		const glm::vec3 targetPosition = glm::mix(aim.hipLocalPosition, aim.adsLocalPosition, t);
		const float ready = std::clamp(aim.readyProgress, 0.0f, 1.0f);
		transform->position = targetPosition + glm::vec3(0.0f, -0.32f, -0.18f) * (1.0f - ready);
		const float yaw = glm::mix(aim.hipYawDegrees, aim.adsYawDegrees, t);
		transform->rotation = glm::angleAxis(glm::radians(yaw), glm::vec3(0.0f, 1.0f, 0.0f));
	}

	// 主相机 FOV：始终以用户设置里的 FOV 为基准再乘机瞄系数，设置改 FOV 时不会叠加错乱
	void ApplyAimCameraFov(Entity camera, float progress)
	{
		if (!camera || !camera.isValid())
			return;
		auto* cameraComponent = camera.tryGetComponent<CameraComponent>();
		if (!cameraComponent)
			return;
		const float t = progress * progress * (3.0f - 2.0f * progress);
		const float baseFov = static_cast<float>(GetUserSettings().CameraFov());
		cameraComponent->fov = glm::mix(baseFov, baseFov * kAdsFovScale, t);
	}

	// 当前机瞄进度（没有机瞄组件的旧武器按 0 处理）
	float AimProgress(Entity weapon)
	{
		const auto* aim = weapon.tryGetComponent<WeaponAimState>();
		return aim ? aim->aimProgress : 0.0f;
	}

	// 枪械骨骼动画：Fire / Reload 都是播一次（loopCount = 1）的一次性动作，播完后
	// AnimationSystem 会自动回到 idleAnimator（当前移动状态对应的 Idle / Walk / Run）。
	// 没装骨骼动画组的武器（占位方块）直接忽略。
	void PlayWeaponAnimator(Entity weapon, const char* animatorName)
	{
		AnimatorEventHelper::ResetAnimatorGroup(weapon);
		AnimatorEventHelper::PlayAnimator(weapon, animatorName, 1);
	}

	bool HasClip(SkeletonAnimatorGroup& group, const char* name)
	{
		const auto data = group.GetAnimatorData(name);
		return data && data->animator;
	}
}

void WeaponSystem::postUpdate(float deltaTime)
{
	auto players = m_world->getEntitiesWith<TagPlayer, Controller>();

	// 过场期间冻结武器逻辑：避免残留的鼠标左键状态在过场中开火；移动意图已被清空，动画收回 Idle
	UiRouter& router = GetUiRouter();
	if (router.InCutscene())
	{
		for (Entity player : players)
		{
			auto* owner = player.tryGetComponent<WeaponOwner>();
			if (!owner)
				continue;
			Entity weapon = owner->getCurrentWeapon();
			if (weapon && weapon.isValid())
			{
				resetWeaponAimForCutscene(player);
				updateLocomotionAnimator(player, weapon);
			}
		}
		return;
	}
	// 暂停 / 设置 / 菜单 / 结算：UI 和玩法共用同一份键鼠输入，玩法侧必须整段跳过，
	// 否则暂停菜单里的鼠标点击会漏成开火、换弹或机瞄（此时逻辑时间缩放为 0，冷却也不会恢复）。
	if (router.GameplayInputBlocked())
		return;

	// 从暂停/过场刚回到玩法的几帧：触发返回的那次左键或残留输入可能还按着，
	// 等 PlayerInput 明确看到左键松开后才放开开火，避免恢复瞬间走火。
	bool allowFire = true;
	if (router.GameplayFireSuppressed())
	{
		bool mouseLeftDown = false;
		for (Entity player : players)
		{
			if (const PlayerInput* input = player.tryGetComponent<PlayerInput>();
				input && input->IsDown(EngineKey::MouseLeft))
			{
				mouseLeftDown = true;
				break;
			}
		}
		if (mouseLeftDown)
			allowFire = false;
		else
			router.ClearGameplayFireSuppression();
	}

	// postUpdate 的 deltaTime 单位是毫秒；武器冷却/换弹按秒计时。
	const float dt = std::max(0.0f, deltaTime) * 0.001f;
	for (Entity player : players)
	{
		if (auto* controller = player.tryGetComponent<Controller>())
			RecoverRecoil(*controller, dt);
		updatePlayerWeapon(player, dt, allowFire);
	}
}

void WeaponSystem::updatePlayerWeapon(Entity player, float deltaTime, bool allowFire)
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

	updateWeapon(player, weapon, *controller, *basic, *state, deltaTime, allowFire);
	Entity camera = owner->weaponSocket;
	if (!camera || !camera.isValid())
		camera = m_world->GetMainCameraEntity();
	updateWeaponAim(player, weapon, camera, *state, deltaTime);
	updateLocomotionAnimator(player, weapon);
}

void WeaponSystem::updateWeaponAim(Entity player, Entity weapon, Entity camera, const WeaponState& state, float deltaTime)
{
	auto* aim = weapon.tryGetComponent<WeaponAimState>();
	if (!aim)
		return;
	// 起身过场结束后，平滑把枪从画面下方举到腰射位置。
	aim->readyProgress = std::min(1.0f, aim->readyProgress + std::max(0.0f, deltaTime) / 0.55f);

	// 右键直接从 PlayerInput 读（不经过 Controller 映射，玩法侧自己决定语义）：
	// 按住模式看电平，点击切换模式看按下沿。
	const PlayerInput* input = player.tryGetComponent<PlayerInput>();
	const bool inputActive = input && input->active;
	const bool buttonDown = inputActive && input->IsDown(EngineKey::MouseRight);
	const bool buttonPressed = inputActive && input->WasPressed(EngineKey::MouseRight);
	const bool toggleMode = GetUserSettings().AdsMode() == 1;

	if (toggleMode)
	{
		if (buttonPressed)
			aim->aimToggleActive = !aim->aimToggleActive;
		// 换弹期间强制收起；换弹结束后保持腰射（想再机瞄重新点一次右键）
		if (state.isReloading)
			aim->aimToggleActive = false;
	}
	else
	{
		aim->aimToggleActive = false;
	}

	bool wantAim = toggleMode ? aim->aimToggleActive : buttonDown;
	if (state.isReloading)
		wantAim = false;

	const float dt = std::max(0.0f, deltaTime);
	const float target = wantAim ? 1.0f : 0.0f;
	const float blend = dt > 1e-6f ? 1.0f - std::exp(-kAdsBlendSpeed * dt) : 0.0f;
	aim->aimProgress += (target - aim->aimProgress) * blend;
	if (std::abs(target - aim->aimProgress) < 1e-3f)
		aim->aimProgress = target;
	aim->aimProgress = std::clamp(aim->aimProgress, 0.0f, 1.0f);

	ApplyAimPose(weapon, *aim);
	ApplyAimCameraFov(camera, aim->aimProgress);
}

void WeaponSystem::resetWeaponAimForCutscene(Entity player)
{
	// 过场/重置时清掉未回收的后坐力欠账，避免回到玩法后镜头被残余位移拉回去
	if (auto* controller = player.tryGetComponent<Controller>())
	{
		controller->recoilPitchRecovery = 0.0f;
		controller->recoilYawRecovery = 0.0f;
		controller->recoilTargetPitch = 0.0f;
		controller->recoilTargetYaw = 0.0f;
		controller->recoilIdleTime = 0.0f;
	}

	auto* owner = player.tryGetComponent<WeaponOwner>();
	if (!owner)
		return;

	Entity weapon = owner->getCurrentWeapon();
	if (weapon && weapon.isValid())
	{
		if (auto* aim = weapon.tryGetComponent<WeaponAimState>())
		{
			aim->aimProgress = 0.0f;
			aim->aimToggleActive = false;
			ApplyAimPose(weapon, *aim);
		}
	}

	// 过场把主相机切走期间玩法逻辑冻结：先把玩家第一人称相机恢复到设置 FOV / 腰射位，
	// 过场结束切回玩家镜头时不会停在机瞄 FOV
	Entity camera = owner->weaponSocket;
	if (camera && camera.isValid())
	{
		if (auto* cameraComponent = camera.tryGetComponent<CameraComponent>())
			cameraComponent->fov = static_cast<float>(GetUserSettings().CameraFov());
	}
}

// 按移动状态切换武器移动动画：Idle / Walk / Run 都用 SkeletonAnimatorGroup 的 idleAnimator 槽循环播放。
// idleAnimator 是"没有一次性动作在播时"的兜底，所以 Fire / Reload 播完会自动落到当前移动状态。
// 注意：当前是硬切，没有混合过渡（混合与状态机统一优化留到后续）。
void WeaponSystem::updateLocomotionAnimator(Entity player, Entity weapon)
{
	auto* group = weapon.tryGetComponent<SkeletonAnimatorGroup>();
	if (!group)
		return;

	// 机瞄期间枪模定在屏幕中间：停掉全部武器骨骼动画（Idle/Walk/Run/Fire 都不播），
	// 只靠 Transform 插值保持在机瞄位；换弹时例外（换弹会强制退出机瞄并需要播放 Reload）。
	const auto* aim = weapon.tryGetComponent<WeaponAimState>();
	const auto* state = weapon.tryGetComponent<WeaponState>();
	const bool aiming = aim && aim->aimProgress > 0.01f && !(state && state->isReloading);
	if (aiming)
	{
		if (!group->idleAnimator.empty() || group->HasAnimatorPlaying())
		{
			group->ResetAnimatorGroup();
			group->idleAnimator.clear();
		}
		return;
	}

	const auto* movement = player.tryGetComponent<Movement>();
	const bool moving = movement && glm::dot(movement->currentMoveDirection, movement->currentMoveDirection) > 1e-4f;

	const char* desired = "Idle";
	if (moving)
	{
		if (movement->isSprinting && HasClip(*group, "Run"))
			desired = "Run";
		else if (HasClip(*group, "Walk"))
			desired = "Walk";
	}

	if (group->idleAnimator == desired)
		return;

	group->idleAnimator = desired;
	// 切换后从头播，避免沿用上次中途停下的相位
	if (auto data = group->GetAnimatorData(desired))
		data->curPlayTimeMs = 0;
}

void WeaponSystem::updateWeapon(Entity player, Entity weapon, const Controller& controller, const WeaponBasic& basic, WeaponState& state, float deltaTime, bool allowFire)
{
	state.fireCooldown = std::max(0.0f, state.fireCooldown - deltaTime);

	const bool wantFire = allowFire && controller.getWantToFire();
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
	// 开火动画：Root 后坐 + Bolt 后滑（连发时每次开火重新起播，形成连续后坐冲击）；
	// 机瞄期间枪模固定不动，不播 Fire 骨骼动画（后坐仍通过相机抬枪表现）
	if (AimProgress(weapon) <= 0.01f)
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
		// 机瞄时散布收紧（射线方向加小角度随机偏转）
		const float spread = std::max(0.0f, basic.spreadAngle * glm::mix(1.0f, kAdsSpreadScale, AimProgress(weapon)));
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
				// 每发只累加后坐目标偏移，不直接改视角：由 RecoverRecoil 每帧平滑追随成连续上抬。
				// 垂直抬枪量小幅随机（0.9~1.0 倍）；水平只加很小的随机走位，避免大随机左右乱摆。
				controller->recoilTargetPitch += recoil * (0.9f + 0.1f * distribution(m_rng));
				controller->recoilTargetYaw += recoil * 0.12f * distribution(m_rng);
				controller->recoilIdleTime = 0.0f;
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
				else
				{
					if (hit.hitEntity.hasComponent<Physics>())
					{
						physicsSystem->ApplyImpulseAtPoint(hit.hitEntity, direction * kBulletImpactMomentum, hit.hitPoint);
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
