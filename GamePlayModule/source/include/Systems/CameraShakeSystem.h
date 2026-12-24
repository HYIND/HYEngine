#pragma once

#include "ECSCore/System.h"

struct DamageEvent;

// 玩家受击镜头轻震（Demo M2）：监听 DamageEvent（target 为 TagPlayer），
// postUpdate 排在 CameraFollowSystem 之后对主相机叠加短促位移/滚转抖动。
// 每帧 CameraFollowSystem 会重新写出基础相机姿态，这里的偏移不累积。
class CameraShakeSystem : public System
{
public:
	void onAttach(World& world) override;
	void postUpdate(float deltaTime) override;

private:
	void onDamage(const DamageEvent& event);

	bool m_active = false;
	float m_time = 0.0f;
	float m_duration = 0.2f;
	float m_intensity = 0.0f;
};

HY_DECLARE_ECS_TYPE(CameraShakeSystem, "hy.gameplay.system.CameraShake");
