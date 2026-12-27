#pragma once

#include "ECSCore/IComponent.h"
#include "ECSCore/Entity.h"
#include "glm/glm.hpp"

// 敌人 AI 状态机（Demo M2）。
// 纯数据组件 + 配置；状态切换、视线、移动、开火由 EnemyAISystem 执行。
// 不引入 NavMesh：移动沿目标直线 + 前方短射线避障。
enum class EnemyAIState
{
	Patrol,     // 巡逻 / 原地警戒
	Alert,      // 发现玩家后的短暂反应（转向、延迟进入战斗）
	Combat,     // 战斗：保持距离、瞄准、开火
	Search,     // 丢失目标，前往最后已知位置搜索
	Stagger,    // 受击硬直
	Dead        // 已死亡
};

struct EnemyAI : public IComponent
{
	// ===== 配置（序列化，编辑器可调） =====
	bool enabled = true;

	// 视觉
	float visionRange = 16.0f;            // 视野范围（米）：与玩家距离超过此值就放弃索敌/追击，回到巡逻
	float sightRange = 24.0f;             // 视距（米），实际生效距离不超过 visionRange
	float sightAngle = 80.0f;             // 视锥半角（度，水平方向）
	float loseSightTime = 2.5f;           // 战斗中丢失视线多久后进入搜索

	// 移动与战斗
	float attackRange = 20.0f;            // 开火距离
	float preferredRange = 10.0f;         // 保持距离：远了靠近，近了后撤
	float moveSpeed = 2.2f;               // 移动速度（米/秒）
	float turnSpeed = 270.0f;             // 转身速度（度/秒）
	float alertSeconds = 0.4f;            // 发现玩家到开战的反应时间
	float fireInterval = 1.3f;            // 开火间隔（秒）
	int fireDamage = 3;                   // 每发伤害
	float bulletSpreadDegrees = 1.8f;     // 子弹散布（度）
	float staggerThreshold = 20.0f;       // 累计受击伤害达到该值触发硬直
	float staggerTime = 0.35f;            // 硬直时长（秒）
	float searchTime = 5.0f;              // 搜索超时后回到巡逻

	// 巡逻：以初始位置为起点、{offsetX, offsetZ} 为终点的来回巡逻；全为 0 时原地警戒
	float patrolOffsetX = 0.0f;
	float patrolOffsetZ = 0.0f;
	float patrolWaitSeconds = 2.0f;

	// Boss（复用同一状态机，血量低于比例进入二阶段：加快射速/移动）
	bool isBoss = false;
	float phaseTwoHealthRatio = 0.5f;

	// ===== 运行时（不序列化） =====
	EnemyAIState state = EnemyAIState::Patrol;
	Entity target;

	bool initialized = false;
	glm::vec3 home{ 0.0f };
	float homeYaw = 0.0f;

	float stateTime = 0.0f;
	float fireCooldown = 0.0f;
	float lostSightTimer = 0.0f;
	float staggerDamage = 0.0f;
	float patrolWaitRemaining = 0.0f;
	bool patrolTowardEnd = true;
	bool hasLastSeen = false;
	glm::vec3 lastSeenPosition{ 0.0f };
	int phase = 1;
};

HY_DECLARE_ECS_TYPE(EnemyAI, "gameplay.enemy_ai");
