#pragma once

#include "ECSCore/System.h"

struct EntityDeathEvent;

// 敌人死亡处理：监听 EntityDeathEvent。
// 注销物理碰撞（Physics + PhysicsRuntime）、停止移动，并挂 6 秒 LifeTime 自动销毁尸体；
// 无 CharacterState 的蒙皮实体由这里播放 Death；带 CharacterState 的实体由 CharacterStateSystem 处理。
class EnemySystem : public System
{
public:
	virtual void onAttach(World& world) override;

private:
	void onEntityDeath(const EntityDeathEvent& event);
};

HY_DECLARE_ECS_TYPE(EnemySystem, "hy.gameplay.system.Enemy");
