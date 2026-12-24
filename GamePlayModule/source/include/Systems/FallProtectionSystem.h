#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"
#include "glm/glm.hpp"

// 跌落保护：玩家掉出地图（世界 Y 低于阈值）时传送回最近记录的安全落脚点。
// 编辑器和 Game 宿主都会启用（不再区分 host）。
class FallProtectionSystem : public System
{
public:
	// 触发传送的世界高度阈值（默认 -15m）。
	void SetTriggerHeight(float height) { m_triggerHeight = height; }

	virtual void update(float deltaMilliseconds) override;

private:
	bool HasGroundUnderfoot(Entity player, const glm::vec3& position) const;

	float m_triggerHeight = -15.0f;
	float m_sampleInterval = 0.35f;
	float m_sampleTimer = 0.0f;
	glm::vec3 m_safePosition = glm::vec3(0.0f, 1.5f, -8.0f);
	bool m_hasSafePosition = false;
	Entity m_trackedPlayer;
};

HY_DECLARE_ECS_TYPE(FallProtectionSystem, "hy.gameplay.system.FallProtection");
