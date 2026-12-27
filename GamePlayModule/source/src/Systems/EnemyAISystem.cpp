#include "stdafx.h"
#include "Systems/EnemyAISystem.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "Components/Movement.h"
#include "Components/Physics.h"
#include "Components/Health.h"
#include "Components/EnemyAI.h"
#include "Components/CharacterState.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"
#include "Systems/PhysicsSystem.h"
#include "UiRouter.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <glm/gtc/quaternion.hpp>

namespace
{
	constexpr float kPi = 3.14159265358979323846f;
	constexpr float kTwoPi = 2.0f * kPi;

	float WrapAngle(float angle)
	{
		while (angle > kPi) angle -= kTwoPi;
		while (angle < -kPi) angle += kTwoPi;
		return angle;
	}

	float YawOfDirection(const glm::vec3& direction)
	{
		return std::atan2(direction.x, direction.z);
	}

	float YawOfQuat(const glm::quat& rotation)
	{
		const glm::vec3 forward = rotation * glm::vec3(0.0f, 0.0f, 1.0f);
		return std::atan2(forward.x, forward.z);
	}

	glm::quat YawQuat(float yaw)
	{
		return glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
	}

	float TurnToward(float current, float target, float maxStep)
	{
		const float diff = WrapAngle(target - current);
		if (std::abs(diff) <= maxStep)
			return target;
		return current + std::copysign(maxStep, diff);
	}

	// 从碰撞形状推导眼睛高度（相对实体 Transform 原点）。
	float EyeOffset(const Physics* physics)
	{
		if (physics && !physics->collisionShape.children.empty())
		{
			const auto& shape = *physics->collisionShape.children[0];
			if (shape.shapeType == ShapeType::Capsule)
				return shape.position.y + shape.size.y * 0.5f + shape.size.x - 0.25f;
			if (shape.shapeType == ShapeType::Sphere)
				return shape.position.y + shape.size.x - 0.1f;
		}
		return 1.55f;
	}

	// 沿射线方向是否被场景/掩体挡住（忽略自己、玩家、其他敌人）
	bool BlockedByWorld(PhysicsSystem* physics, Entity self, const glm::vec3& origin,
		const glm::vec3& direction, float distance)
	{
		if (!physics || distance <= 0.01f)
			return false;
		for (const RaycastHit& hit : physics->raycastAll(origin, origin + direction * distance))
		{
			if (!hit.hit)
				continue;
			if (hit.hitEntity && hit.hitEntity == self)
				continue;
			if (hit.hitEntity && (hit.hitEntity.hasComponent<TagPlayer>() || hit.hitEntity.hasComponent<TagEnemy>()))
				continue;
			return true;
		}
		return false;
	}

	// 前方短射线避障：优先直走，挡住时尝试左右偏转
	glm::vec3 AvoidObstacles(PhysicsSystem* physics, Entity self, const glm::vec3& position,
		const glm::vec3& desired)
	{
		if (glm::length(desired) < 1e-4f)
			return glm::vec3(0.0f);
		const glm::vec3 direction = glm::normalize(desired);
		const glm::vec3 origin = position + glm::vec3(0.0f, 1.0f, 0.0f);
		constexpr float kProbeDistance = 0.9f;
		constexpr float kAngles[] = { 0.0f, 35.0f, -35.0f, 70.0f, -70.0f, 105.0f, -105.0f };
		for (float degrees : kAngles)
		{
			const glm::vec3 candidate = YawQuat(glm::radians(degrees)) * direction;
			if (!BlockedByWorld(physics, self, origin, candidate, kProbeDistance))
				return candidate;
		}
		return glm::vec3(0.0f);
	}

	// 眼睛到目标点之间是否有遮挡（忽略自己和其他敌人）
	bool HasLineOfSight(PhysicsSystem* physics, Entity self, const glm::vec3& eye,
		Entity target, const glm::vec3& targetPoint)
	{
		const glm::vec3 delta = targetPoint - eye;
		const float distance = glm::length(delta);
		if (distance < 1e-4f)
			return true;
		if (!physics)
			return true;
		const glm::vec3 direction = delta / distance;
		for (const RaycastHit& hit : physics->raycastAll(eye, eye + direction * (distance + 0.4f)))
		{
			if (!hit.hit)
				continue;
			if (hit.hitEntity && hit.hitEntity == self)
				continue;
			if (hit.hitEntity && hit.hitEntity == target)
				return true;
			if (hit.hitEntity && hit.hitEntity.hasComponent<TagEnemy>())
				continue;
			return false;
		}
		return false;
	}

	// 视距 + 水平视锥（半角）+ 视线遮挡
	bool CanSee(PhysicsSystem* physics, Entity self, const glm::vec3& eye, const glm::vec3& forward,
		Entity target, const glm::vec3& targetPoint, float sightRange, float halfAngleDegrees)
	{
		const glm::vec3 toTarget = targetPoint - eye;
		const float distance = glm::length(toTarget);
		if (distance < 1e-3f || distance > sightRange)
			return false;
		const glm::vec3 flatTo(toTarget.x, 0.0f, toTarget.z);
		const float flatLength = glm::length(flatTo);
		if (flatLength > 1e-3f)
		{
			const glm::vec3 flatForward = glm::normalize(glm::vec3(forward.x, 0.0f, forward.z));
			const float cosAngle = glm::dot(flatForward, flatTo / flatLength);
			const float cosLimit = std::cos(glm::radians(std::clamp(halfAngleDegrees, 0.0f, 180.0f)));
			if (cosAngle < cosLimit)
				return false;
		}
		return HasLineOfSight(physics, self, eye, target, targetPoint);
	}
}

void EnemyAISystem::onAttach(World& world)
{
	m_world->Subscribe<EnemyAISystem, DamageEvent>(
		[this](const DamageEvent& event) { onDamage(event); });
	m_world->Subscribe<EnemyAISystem, EntityDeathEvent>(
		[this](const EntityDeathEvent& event) { onDeath(event); });
}

void EnemyAISystem::onDamage(const DamageEvent& event)
{
	const Entity entity = event.target;
	if (!entity || !entity.isValid())
		return;
	auto* ai = entity.tryGetComponent<EnemyAI>();
	if (!ai || !ai->enabled || ai->state == EnemyAIState::Dead)
		return;
	const auto* health = entity.tryGetComponent<Health>();
	if (!health || !health->isAlive())
		return;
	if (ai->isBoss)
		return; // Boss 不硬直，只走阶段切换
	ai->staggerDamage += static_cast<float>(std::max(0, event.damage));
	if (ai->staggerThreshold > 0.0f && ai->staggerDamage >= ai->staggerThreshold)
	{
		ai->staggerDamage = 0.0f;
		ai->state = EnemyAIState::Stagger;
		ai->stateTime = 0.0f;
	}
}

void EnemyAISystem::onDeath(const EntityDeathEvent& event)
{
	const Entity entity = event.entity;
	if (!entity || !entity.isValid())
		return;
	auto* ai = entity.tryGetComponent<EnemyAI>();
	if (!ai)
		return;
	ai->state = EnemyAIState::Dead;
	if (auto* movement = entity.tryGetComponent<Movement>())
	{
		movement->setCurrentMoveDirection(glm::vec3(0.0f));
		movement->SetCurrentJump(false);
	}
}

void EnemyAISystem::fireAtPlayer(World& world, Entity entity, const glm::vec3& eye,
	Entity player, const glm::vec3& chest, float spreadDegrees)
{
	const glm::vec3 delta = chest - eye;
	const float distanceToTarget = glm::length(delta);
	if (distanceToTarget < 1e-3f)
		return;
	glm::vec3 direction = delta / distanceToTarget;

	// 在垂直于射线方向的平面上加散布
	const float spread = glm::radians(std::clamp(spreadDegrees, 0.0f, 45.0f));
	if (spread > 1e-4f)
	{
		std::uniform_real_distribution<float> distribution(-1.0f, 1.0f);
		const float radius = spread * std::sqrt(distribution(m_rng) * 0.5f + 0.5f);
		const float theta = distribution(m_rng) * kPi;
		const glm::vec3 up = std::abs(direction.y) > 0.98f
			? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
		const glm::vec3 right = glm::normalize(glm::cross(up, direction));
		const glm::vec3 lift = glm::normalize(glm::cross(direction, right));
		direction = glm::normalize(direction + right * (std::cos(theta) * radius) + lift * (std::sin(theta) * radius));
	}

	const auto* ai = world.tryGetComponent<EnemyAI>(entity);
	// 子弹射程不超过视野范围，避免玩家已脱离视野仍被追击命中
	const float range = ai ? std::max(1.0f, std::min(std::max(ai->attackRange, ai->sightRange), ai->visionRange)) : 30.0f;
	const int damage = ai ? std::max(0, ai->fireDamage) : 3;

	bool hitSomething = false;
	Entity hitEntity;
	glm::vec3 hitPoint = eye + direction * range;
	glm::vec3 hitNormal(0.0f, 1.0f, 0.0f);

	if (auto* physics = world.getSystem<PhysicsSystem>())
	{
		for (const RaycastHit& hit : physics->raycastAll(eye, eye + direction * range))
		{
			if (!hit.hit)
				continue;
			if (hit.hitEntity && hit.hitEntity == entity)
				continue;
			// 子弹穿过其他敌人，避免友军互相挡枪
			if (hit.hitEntity && hit.hitEntity.hasComponent<TagEnemy>())
				continue;

			hitSomething = true;
			hitEntity = hit.hitEntity;
			hitPoint = hit.hitPoint;
			hitNormal = hit.hitNormal;

			const bool isPlayer = hitEntity && (hitEntity == player || hitEntity.hasComponent<TagPlayer>());
			if (isPlayer && hitEntity.hasComponent<TagCharacter>())
			{
				if (auto* health = hitEntity.tryGetComponent<Health>();
					health && health->isAlive() && !health->isInvulnerable)
				{
					world.Emit<DamageEvent>(DamageEvent{
						.target = hitEntity,
						.source = entity,
						.damage = damage
					});
				}
			}
			break;
		}
	}

	// 有 Shoot 动画资源时让角色播一下开火动作（缺 clip 时 CharacterStateSystem 自动退回 Idle/Walk）
	if (auto* state = entity.tryGetComponent<CharacterState>())
		state->shootRemaining = std::max(state->shootRemaining, 0.22f);

	WeaponShootEvent event{};
	event.source = entity;
	event.weapon = Entity();
	event.origin = eye;
	event.direction = direction;
	event.hit = hitSomething;
	event.hitEntity = hitEntity;
	event.hitPoint = hitPoint;
	event.hitNormal = hitNormal;
	world.Emit<WeaponShootEvent>(event);
}

void EnemyAISystem::update(float deltaMilliseconds)
{
	const float dt = std::max(0.0f, deltaMilliseconds) * 0.001f;
	if (dt <= 0.0f)
		return;

	World& world = getWorld();

	// 过场镜头期间停止索敌/移动/开火（输入由路由冻结，这里只冻结 AI 决策）
	if (GetUiRouter().InCutscene())
	{
		for (Entity entity : world.getEntitiesWith<EnemyAI, Movement>())
		{
			auto& movement = world.getComponent<Movement>(entity);
			movement.setCurrentMoveDirection(glm::vec3(0.0f));
			movement.SetCurrentJump(false);
		}
		return;
	}

	// 找存活玩家作为目标
	Entity player;
	for (Entity candidate : world.getEntitiesWith<TagPlayer, Health>())
	{
		const auto* health = candidate.tryGetComponent<Health>();
		if (health && health->isAlive())
		{
			player = candidate;
			break;
		}
	}

	for (Entity entity : world.getEntitiesWith<EnemyAI, Transform>())
		updateEnemy(world, entity, player, dt);
}

void EnemyAISystem::updateEnemy(World& world, Entity entity, Entity player, float dt)
{
	auto& ai = world.getComponent<EnemyAI>(entity);
	auto* movement = world.tryGetComponent<Movement>(entity);
	auto* physics = world.tryGetComponent<Physics>(entity);
	auto* physicsSystem = world.getSystem<PhysicsSystem>();
	auto* health = world.tryGetComponent<Health>(entity);

	if (movement)
	{
		movement->setCurrentMoveDirection(glm::vec3(0.0f));
		movement->SetCurrentJump(false);
	}

	if (!health || !health->isAlive())
	{
		ai.state = EnemyAIState::Dead;
		return;
	}
	if (ai.state == EnemyAIState::Dead)
		return;
	if (!ai.enabled)
	{
		ai.state = EnemyAIState::Patrol;
		return;
	}

	glm::vec3 position, scale;
	glm::quat rotation;
	if (!world.GetWorldTransformNow(entity, position, rotation, scale))
		return;

	if (!ai.initialized)
	{
		ai.initialized = true;
		ai.home = position;
		ai.homeYaw = YawOfQuat(rotation);
		ai.patrolTowardEnd = true;
		ai.patrolWaitRemaining = 0.0f;
	}

	// 玩家世界位置与胸口目标点（玩家 Transform 是胶囊中心，胸口略靠上）
	bool hasPlayer = false;
	glm::vec3 playerPosition(0.0f);
	glm::vec3 playerChest(0.0f);
	if (player && player.isValid())
	{
		glm::vec3 playerRotationScale;
		glm::quat playerRotation;
		if (world.GetWorldTransformNow(player, playerPosition, playerRotation, playerRotationScale))
		{
			hasPlayer = true;
			playerChest = playerPosition + glm::vec3(0.0f, 0.35f, 0.0f);
		}
	}

	// 没有玩家（主菜单场景 / 玩家已死亡）：战斗相关状态回到巡逻
	if (!hasPlayer && (ai.state == EnemyAIState::Alert || ai.state == EnemyAIState::Combat
		|| ai.state == EnemyAIState::Search))
	{
		ai.state = EnemyAIState::Patrol;
		ai.stateTime = 0.0f;
		ai.hasLastSeen = false;
		ai.lostSightTimer = 0.0f;
	}

	// 视野范围：玩家超出 visionRange 就彻底放弃索敌/追击，就地转为巡逻。
	// 把当前位置作为新巡逻起点，避免脱战后长距离跑回原出生点。
	const float visionRange = std::max(0.0f, ai.visionRange);
	const float effectiveSight = std::min(std::max(0.1f, ai.sightRange), visionRange);
	const glm::vec3 toPlayerFlat(playerPosition.x - position.x, 0.0f, playerPosition.z - position.z);
	const float playerDistance = hasPlayer ? glm::length(toPlayerFlat) : 0.0f;
	if (ai.state != EnemyAIState::Patrol && (!hasPlayer || playerDistance > visionRange))
	{
		ai.state = EnemyAIState::Patrol;
		ai.stateTime = 0.0f;
		ai.target = Entity();
		ai.hasLastSeen = false;
		ai.lostSightTimer = 0.0f;
		ai.home = position;
		ai.homeYaw = YawOfQuat(rotation);
		ai.patrolTowardEnd = true;
		ai.patrolWaitRemaining = 0.0f;
	}

	// Boss 二阶段：血量比例低于阈值后加快射速与移动
	if (ai.isBoss && ai.phase == 1 && health->maxHealth > 0)
	{
		const float ratio = static_cast<float>(health->currentHealth) / static_cast<float>(health->maxHealth);
		if (ratio <= std::clamp(ai.phaseTwoHealthRatio, 0.0f, 1.0f))
		{
			ai.phase = 2;
			ai.fireCooldown = std::min(ai.fireCooldown, 0.25f);
			std::cout << "[EnemyAI] entity=" << entity.getId() << " boss phase 2" << std::endl;
		}
	}
	const float phaseFireScale = (ai.isBoss && ai.phase >= 2) ? 0.6f : 1.0f;
	const float phaseMoveScale = (ai.isBoss && ai.phase >= 2) ? 1.25f : 1.0f;

	const float eyeOffset = EyeOffset(physics);
	const glm::vec3 eye = position + glm::vec3(0.0f, eyeOffset, 0.0f);
	const float initialYaw = YawOfQuat(rotation);
	float yaw = initialYaw;
	glm::vec3 forward = rotation * glm::vec3(0.0f, 0.0f, 1.0f);
	forward.y = 0.0f;
	if (glm::length(forward) > 1e-4f)
		forward = glm::normalize(forward);

	float desiredYaw = yaw;
	glm::vec3 moveDirection(0.0f);
	bool shouldMove = false;
	float moveSpeed = std::max(0.0f, ai.moveSpeed) * phaseMoveScale;

	auto FacePoint = [&](const glm::vec3& point)
	{
		const glm::vec3 direction(point.x - position.x, 0.0f, point.z - position.z);
		if (glm::length(direction) > 1e-4f)
			desiredYaw = YawOfDirection(direction);
	};

	switch (ai.state)
	{
	case EnemyAIState::Patrol:
	{
		ai.stateTime += dt;

		if (hasPlayer && playerDistance <= visionRange
			&& CanSee(physicsSystem, entity, eye, forward, player, playerChest,
				effectiveSight, std::clamp(ai.sightAngle, 0.0f, 180.0f)))
		{
			ai.target = player;
			ai.state = EnemyAIState::Alert;
			ai.stateTime = 0.0f;
			ai.lostSightTimer = 0.0f;
			ai.hasLastSeen = true;
			ai.lastSeenPosition = playerPosition;
			break;
		}

		const float patrolLength = glm::length(glm::vec2(ai.patrolOffsetX, ai.patrolOffsetZ));
		if (patrolLength < 0.1f)
		{
			// 原地警戒：缓慢左右张望
			desiredYaw = ai.homeYaw + std::sin(ai.stateTime * 0.6f) * 0.6f;
			break;
		}

		if (ai.patrolWaitRemaining > 0.0f)
		{
			ai.patrolWaitRemaining = std::max(0.0f, ai.patrolWaitRemaining - dt);
			desiredYaw = ai.homeYaw + std::sin(ai.stateTime * 0.8f) * 0.5f;
			break;
		}

		const glm::vec3 endPoint = ai.home + glm::vec3(ai.patrolOffsetX, 0.0f, ai.patrolOffsetZ);
		const glm::vec3 waypoint = ai.patrolTowardEnd ? endPoint : ai.home;
		glm::vec3 toWaypoint = waypoint - position;
		toWaypoint.y = 0.0f;
		const float distanceToWaypoint = glm::length(toWaypoint);
		if (distanceToWaypoint < 0.35f)
		{
			ai.patrolTowardEnd = !ai.patrolTowardEnd;
			ai.patrolWaitRemaining = std::max(0.1f, ai.patrolWaitSeconds);
			break;
		}
		moveDirection = toWaypoint / distanceToWaypoint;
		desiredYaw = YawOfDirection(moveDirection);
		shouldMove = true;
		break;
	}
	case EnemyAIState::Alert:
	{
		ai.stateTime += dt;
		if (hasPlayer)
		{
			FacePoint(playerPosition);
			ai.hasLastSeen = true;
			ai.lastSeenPosition = playerPosition;
		}
		if (ai.stateTime >= std::max(0.0f, ai.alertSeconds))
		{
			ai.state = EnemyAIState::Combat;
			ai.stateTime = 0.0f;
			ai.lostSightTimer = 0.0f;
			ai.fireCooldown = std::min(ai.fireCooldown, 0.25f);
		}
		break;
	}
	case EnemyAIState::Combat:
	{
		ai.stateTime += dt;
		ai.fireCooldown = std::max(0.0f, ai.fireCooldown - dt);

		const float senseRange = std::min(std::max(ai.sightRange, ai.attackRange) * 1.15f, visionRange);
		const bool visible = hasPlayer && playerDistance <= senseRange
			&& HasLineOfSight(physicsSystem, entity, eye, player, playerChest);

		if (visible)
		{
			ai.lostSightTimer = 0.0f;
			ai.hasLastSeen = true;
			ai.lastSeenPosition = playerPosition;
			FacePoint(playerPosition);

			const float preferred = std::clamp(ai.preferredRange, 0.5f,
				std::max(0.5f, ai.attackRange));
			if (playerDistance > preferred * 1.05f && playerDistance > 1e-3f)
			{
				moveDirection = toPlayerFlat / playerDistance;
				shouldMove = true;
			}
			else if (playerDistance < preferred * 0.55f && playerDistance > 1e-3f)
			{
				// 太近：后撤
				moveDirection = -toPlayerFlat / playerDistance;
				shouldMove = true;
				moveSpeed *= 0.8f;
			}
			else if (playerDistance > 1e-3f)
			{
				// 保持在理想距离带内：缓慢横向移动
				const glm::vec3 side = glm::normalize(glm::vec3(-toPlayerFlat.z, 0.0f, toPlayerFlat.x));
				const float sign = (entity.getId() % 2 == 0) ? 1.0f : -1.0f;
				moveDirection = side * sign;
				shouldMove = true;
				moveSpeed *= 0.5f;
			}

			if (ai.fireCooldown <= 0.0f && playerDistance <= std::min(std::max(1.0f, ai.attackRange), visionRange))
			{
				fireAtPlayer(world, entity, eye, player, playerChest, ai.bulletSpreadDegrees);
				ai.fireCooldown = std::max(0.05f, ai.fireInterval * phaseFireScale);
			}
		}
		else
		{
			ai.lostSightTimer += dt;
			if (ai.hasLastSeen)
				FacePoint(ai.lastSeenPosition);
			if (ai.lostSightTimer >= std::max(0.0f, ai.loseSightTime))
			{
				ai.state = EnemyAIState::Search;
				ai.stateTime = 0.0f;
			}
		}
		break;
	}
	case EnemyAIState::Search:
	{
		ai.stateTime += dt;

		if (hasPlayer && playerDistance <= visionRange
			&& CanSee(physicsSystem, entity, eye, forward, player, playerChest,
				effectiveSight, std::clamp(ai.sightAngle, 0.0f, 180.0f)))
		{
			ai.target = player;
			ai.state = EnemyAIState::Combat;
			ai.stateTime = 0.0f;
			ai.lostSightTimer = 0.0f;
			ai.hasLastSeen = true;
			ai.lastSeenPosition = playerPosition;
			break;
		}

		if (ai.stateTime >= std::max(0.1f, ai.searchTime))
		{
			ai.state = EnemyAIState::Patrol;
			ai.stateTime = 0.0f;
			ai.hasLastSeen = false;
			break;
		}

		if (ai.hasLastSeen)
		{
			glm::vec3 toLast = ai.lastSeenPosition - position;
			toLast.y = 0.0f;
			const float distanceToLast = glm::length(toLast);
			if (distanceToLast > 0.5f)
			{
				moveDirection = toLast / distanceToLast;
				desiredYaw = YawOfDirection(moveDirection);
				shouldMove = true;
				moveSpeed *= 1.25f;
			}
			else
			{
				// 到达最后目击点：原地张望
				desiredYaw = ai.homeYaw + std::sin(ai.stateTime * 2.0f) * 1.0f;
			}
		}
		break;
	}
	case EnemyAIState::Stagger:
	{
		ai.stateTime += dt;
		if (ai.stateTime >= std::max(0.05f, ai.staggerTime))
		{
			ai.state = (hasPlayer && ai.target == player) ? EnemyAIState::Combat : EnemyAIState::Patrol;
			ai.stateTime = 0.0f;
			ai.lostSightTimer = 0.0f;
			ai.fireCooldown = std::max(ai.fireCooldown, 0.2f);
		}
		break;
	}
	case EnemyAIState::Dead:
	default:
		return;
	}

	// AI 只提交移动意图；角色控制器负责实际位移、落地和碰撞响应。
	if (physics && physics->isCharacter)
		physics->walkSpeed = moveSpeed;
	glm::vec3 requestedMoveDirection(0.0f);
	bool hasRequestedMove = false;
	if (shouldMove && moveSpeed > 0.0f)
	{
		const glm::vec3 steer = AvoidObstacles(physicsSystem, entity, position, moveDirection);
		if (glm::length(steer) > 1e-4f)
		{
			requestedMoveDirection = steer;
			hasRequestedMove = true;
		}
	}

	// 转身（受转身速度限制）
	const float turnStep = glm::radians(std::max(0.0f, ai.turnSpeed)) * dt;
	yaw = TurnToward(yaw, desiredYaw, turnStep);
	const bool turned = std::abs(WrapAngle(yaw - initialYaw)) > 1e-5f;
	const bool useCharacterController = physics && physics->isCharacter;
	const bool useDynamicBody = physics && !useCharacterController
		&& physics->bodyType == Physics::BodyType::Dynamic;
	if (hasRequestedMove && movement)
	{
		// PhysicsSystem rotates local Movement by the character's world rotation.
		// Convert the AI's world-space steering direction into that local space.
		const glm::quat facing = YawQuat(yaw);
		movement->setCurrentMoveDirection(glm::inverse(facing) * requestedMoveDirection);
	}
	bool dynamicDriven = false;
	if (useDynamicBody && physicsSystem)
	{
		const glm::vec3 horizontalVelocity = hasRequestedMove
			? requestedMoveDirection * moveSpeed
			: glm::vec3(0.0f);
		dynamicDriven = physicsSystem->setDynamicHorizontalVelocity(entity, horizontalVelocity);
	}
	bool movedDirectly = false;
	if (hasRequestedMove && !useCharacterController && !dynamicDriven)
	{
		// Static / kinematic bodies follow the AI transform and are synchronized by PhysicsSystem.
		position.x += requestedMoveDirection.x * moveSpeed * dt;
		position.z += requestedMoveDirection.z * moveSpeed * dt;
		movedDirectly = true;
	}

	if (movedDirectly || turned)
	{
		world.SetWorldTransform(entity, position, YawQuat(yaw), scale);
		if (dynamicDriven && turned)
			physicsSystem->setDynamicRotation(entity, YawQuat(yaw));
		if (physics && !dynamicDriven && (!useCharacterController || turned))
			physics->forceSyncTransform = true;
	}
}
