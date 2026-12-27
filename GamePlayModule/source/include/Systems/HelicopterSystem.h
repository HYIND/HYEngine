#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"
#include "Components/Helicopter.h"
#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

// 撤离直升机：
// - 旋翼常驻自转：平时按 Helicopter::idleRotorSpeed 怠速，进入 DemoStage::Evacuation 后加速到起飞转速；
// - 进入 Evacuation 后按时间曲线驱动机身根实体升空并沿机头方向前飞，过场结束（舞台切到 Victory）停住；
// - 机身位姿按各帧 elapsed 解析计算（无状态积分），暂停/掉帧不会漂移。
class HelicopterSystem : public System
{
public:
	void update(float deltaMilliseconds) override;

private:
	Entity m_body;
	bool m_started = false;
	float m_flyElapsed = 0.0f;
	float m_rotorSpeed = 0.0f;
	bool m_hasStart = false;
	glm::vec3 m_startPosition{ 0.0f };
	glm::quat m_startRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
	glm::vec3 m_startScale{ 1.0f };
};

HY_DECLARE_ECS_TYPE(HelicopterSystem, "hy.gameplay.system.Helicopter");

namespace HelicopterQuery
{
	// 场景里第一台带 Helicopter + Transform 的机身实体；找不到返回无效实体。
	Entity FindBody(World& world);
	// 读取第一台飞行配置（找不到返回 nullptr）。
	const Helicopter* FindConfig(World& world);
}
