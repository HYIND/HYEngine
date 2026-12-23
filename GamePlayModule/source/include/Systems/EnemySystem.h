#pragma once

#include "ECSCore/System.h"

struct EntityDeathEvent;

// 敌人死亡处理（Demo M1）：监听 EntityDeathEvent。
// 有蒙皮动画时播放 Death；占位假人没有动画资源，用变灰表示已死亡。
// 后续 EnemyAI 状态机可并入或复用本系统。
class EnemySystem : public System
{
public:
	virtual void onAttach(World& world) override;

private:
	void onEntityDeath(const EntityDeathEvent& event);
};

HY_DECLARE_ECS_TYPE(EnemySystem, "hy.gameplay.system.Enemy");
