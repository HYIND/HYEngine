#include "Systems/WeaponSystem.h"
#include "Systems/PhysicsSystem.h"
#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

void WeaponSystem::postUpdate(float deltaTime)
{
	auto players = m_world->getEntitiesWith<TagPlayer, Controller>();
	for (Entity player : players)
		updatePlayerWeapon(player, deltaTime);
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
			const int needed = std::max(0, basic.maxAmmo - state.currentAmmo);
			const int loaded = std::min(needed, state.reserveAmmo);
			state.currentAmmo += loaded;
			state.reserveAmmo -= loaded;
			state.isReloading = false;
			std::cout << "[Weapon] reload done ammo=" << state.currentAmmo << "/" << state.reserveAmmo << std::endl;
		}
	}

	// 开始换弹：R 按下沿，或弹匣打空自动换弹
	const bool reloadPressed = wantReload && !state.reloadHeldLastFrame;
	const bool autoReload = state.currentAmmo <= 0;
	if (!state.isReloading && (reloadPressed || autoReload)
		&& state.currentAmmo < basic.maxAmmo && state.reserveAmmo > 0)
	{
		state.isReloading = true;
		state.reloadRemaining = std::max(0.0f, static_cast<float>(basic.reloadTime) / 1000.0f);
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
}

void WeaponSystem::fireOnce(Entity player, Entity weapon, const WeaponBasic& basic, WeaponState& state)
{
	state.currentAmmo -= 1;
	state.fireCooldown = std::max(0.0f, static_cast<float>(basic.fireRate) / 1000.0f);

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
