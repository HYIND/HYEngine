#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"

#include <glm/glm.hpp>

#include <memory>
#include <vector>

class StaticModel;
struct WeaponShootEvent;

// 射击反馈（Demo M2）：监听 WeaponShootEvent，生成短命的枪口闪光、弹道拖尾和命中火花。
// 全部用发光方块占位，后续替换为正式粒子/特效资产；实体到期由本系统回收。
class FeedbackSystem : public System
{
public:
	virtual void onAttach(World& world) override;
	virtual void postUpdate(float deltaTime) override;

private:
	struct TimedEffect
	{
		Entity entity;
		float remaining = 0.0f;
	};

	void onWeaponShoot(const WeaponShootEvent& event);
	void ensureModels();
	void spawnTracer(const WeaponShootEvent& event, const glm::vec3& muzzle);
	void spawnEffect(Entity entity, float lifetime);

	std::vector<TimedEffect> m_effects;
	std::shared_ptr<StaticModel> m_tracerModel;
	std::shared_ptr<StaticModel> m_muzzleModel;
	std::shared_ptr<StaticModel> m_impactWorldModel;
	std::shared_ptr<StaticModel> m_impactEnemyModel;
};

HY_DECLARE_ECS_TYPE(FeedbackSystem, "hy.gameplay.system.Feedback");
