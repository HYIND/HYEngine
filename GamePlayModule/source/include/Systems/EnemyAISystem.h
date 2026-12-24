#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"

#include <glm/glm.hpp>
#include <random>

struct DamageEvent;
struct EntityDeathEvent;
struct EnemyAI;

// 敌人 AI 状态机（Demo M2）：Patrol / Alert / Combat / Search / Stagger / Dead。
// - 视线：PhysicsSystem::raycastAll 从敌人眼睛到玩家胸口，被墙/掩体挡住即不可见；
// - 移动：直接改 Transform（XZ 平面），用前方短射线避障，再置 Physics::forceSyncTransform
//   让物理碰撞体跟随（场景敌人是 Static 胶囊，避免切换成角色控制器）；
// - 射击：对玩家方向加散布后 raycast，命中 TagPlayer 才发 DamageEvent；同时发
//   WeaponShootEvent 供 FeedbackSystem 画弹道/枪口光（不产生玩家命中标记）；
// - 受击：累计伤害达到 staggerThreshold 触发短硬直（Boss 免疫）。
class EnemyAISystem : public System
{
public:
	virtual void onAttach(World& world) override;
	virtual void update(float deltaMilliseconds) override;

private:
	void onDamage(const DamageEvent& event);
	void onDeath(const EntityDeathEvent& event);

	void updateEnemy(World& world, Entity entity, Entity player, float dt);
	void fireAtPlayer(World& world, Entity entity, const glm::vec3& eye, Entity player, const glm::vec3& chest, float spreadDegrees);

	std::mt19937 m_rng{ std::random_device{}() };
};

HY_DECLARE_ECS_TYPE(EnemyAISystem, "hy.gameplay.system.EnemyAI");
