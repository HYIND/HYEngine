#include "stdafx.h"
#include "Systems/HelicopterSystem.h"

#include "ECSCore/World.h"
#include "Components/Helicopter.h"
#include "Components/Transform.h"
#include "Systems/DemoFlowSystem.h"

#include <algorithm>
#include <cmath>
#include <glm/gtx/quaternion.hpp>

namespace
{
	constexpr float kPi = 3.14159265358979323846f;
	// 环绕阶段前 22% 的时间里把 orbitClimb 爬完（后面保持高空巡航），避免低空穿过街边楼体。
	constexpr float kOrbitClimbFraction = 0.22f;
	// 飞离方向 = 环绕末端切线 + 8% 离心径向（略微向外拐，不至于擦着环绕圆走直线）。
	constexpr float kDepartOutwardMix = 0.08f;

	glm::vec3 RotorAxis(int axis)
	{
		switch (axis)
		{
		case 0: return glm::vec3(1.0f, 0.0f, 0.0f);
		case 2: return glm::vec3(0.0f, 0.0f, 1.0f);
		default: return glm::vec3(0.0f, 1.0f, 0.0f);
		}
	}

	// 让机身本地 +Z（机头）朝向目水平方向的偏航四元数。
	glm::quat HeadingQuat(const glm::vec3& direction)
	{
		const glm::vec3 flat(direction.x, 0.0f, direction.z);
		if (glm::dot(flat, flat) < 1e-8f)
			return glm::identity<glm::quat>();
		return glm::angleAxis(std::atan2(flat.x, flat.z), glm::vec3(0.0f, 1.0f, 0.0f));
	}

	// 环绕轨迹：停机位相对环绕中心的极坐标 (r0, phi0) 渐变到末端半径 rEnd；turns 为带符号圈数。
	struct OrbitPath
	{
		glm::vec3 start{ 0.0f };
		float centerX = 0.0f;
		float centerZ = 0.0f;
		float r0 = 1.0f;
		float rEnd = 1.0f;
		float phi0 = 0.0f;
		float turns = 0.0f;
		float liftHeight = 0.0f;
		float orbitClimb = 0.0f;
		float bankRadians = 0.0f;

		float Sign() const { return turns >= 0.0f ? 1.0f : -1.0f; }

		// s ∈ [0,1]：环绕进度（已缓动）；altitude 为额外爬升系数（1 = 已到 orbitClimb 满高）。
		float Phi(float s) const { return phi0 + turns * 2.0f * kPi * s; }

		glm::vec3 Position(float s, float altitude) const
		{
			const float phi = Phi(s);
			const float radius = r0 + (rEnd - r0) * s;
			return glm::vec3(centerX + radius * std::cos(phi),
				start.y + liftHeight + orbitClimb * altitude,
				centerZ + radius * std::sin(phi));
		}

		glm::vec3 Outward(float s) const
		{
			const float phi = Phi(s);
			return glm::vec3(std::cos(phi), 0.0f, std::sin(phi));
		}

		// 环绕行进方向（单位向量，水平）。
		glm::vec3 Tangent(float s) const
		{
			const float phi = Phi(s);
			const float sign = Sign();
			return glm::vec3(-std::sin(phi) * sign, 0.0f, std::cos(phi) * sign);
		}

		// 环绕机身朝向：机头沿行进方向，向转弯内侧压坡度 bankRadians * sin(pi s)。
		glm::quat Rotation(float s) const
		{
			const float bank = bankRadians * Sign() * std::sin(kPi * std::clamp(s, 0.0f, 1.0f));
			return HeadingQuat(Tangent(s)) * glm::angleAxis(bank, glm::vec3(0.0f, 0.0f, 1.0f));
		}
	};

	OrbitPath MakeOrbitPath(const Helicopter& config, const glm::vec3& start, const glm::quat& startRotation)
	{
		OrbitPath path;
		path.start = start;
		path.centerX = config.orbitCenterX;
		path.centerZ = config.orbitCenterZ;
		path.turns = config.orbitTurns;
		path.liftHeight = std::max(0.0f, config.liftHeight);
		path.orbitClimb = std::max(0.0f, config.orbitClimb);
		path.bankRadians = HelicopterMotion::DegToRad(std::clamp(config.bankAngle, 0.0f, 60.0f));

		glm::vec3 offset(start.x - path.centerX, 0.0f, start.z - path.centerZ);
		float r0 = glm::length(offset);
		if (r0 < 1e-3f)
		{
			// 停机位正好在环绕中心：用机头方向作为起始径向，避免 atan2(0,0)。
			glm::vec3 forward = startRotation * glm::vec3(0.0f, 0.0f, 1.0f);
			forward.y = 0.0f;
			if (glm::dot(forward, forward) < 1e-6f)
				forward = glm::vec3(0.0f, 0.0f, 1.0f);
			offset = glm::normalize(forward);
			r0 = 1.0f;
		}
		path.r0 = r0;
		path.rEnd = std::max(0.0f, config.orbitRadiusEnd);
		path.phi0 = std::atan2(offset.z, offset.x);
		return path;
	}

	glm::vec3 DepartDirection(const OrbitPath& path)
	{
		glm::vec3 direction = path.Tangent(1.0f) + path.Outward(1.0f) * kDepartOutwardMix;
		const float length = glm::length(direction);
		if (length < 1e-4f)
			return path.Tangent(1.0f);
		return direction / length;
	}
}

namespace HelicopterQuery
{
	Entity FindBody(World& world)
	{
		for (Entity entity : world.getEntitiesWith<Helicopter, Transform>())
			return entity;
		return Entity();
	}

	const Helicopter* FindConfig(World& world)
	{
		for (Entity entity : world.getEntitiesWith<Helicopter>())
			if (const auto* config = world.tryGetComponent<Helicopter>(entity))
				return config;
		return nullptr;
	}
}

void HelicopterSystem::update(float deltaMilliseconds)
{
	World& world = getWorld();
	const float dt = std::clamp(deltaMilliseconds * 0.001f, 0.0f, 0.1f);

	if (!m_body || !m_body.isValid() || !m_body.hasComponent<Helicopter>())
	{
		m_body = HelicopterQuery::FindBody(world);
		m_started = false;
		m_hasStart = false;
	}

	const auto* flow = world.getSystem<DemoFlowSystem>();
	const DemoStage stage = flow ? flow->Stage() : DemoStage::Intro;
	const Helicopter* config = m_body ? m_body.tryGetComponent<Helicopter>() : nullptr;

	// ---- 撤离阶段进出 ----
	if (stage == DemoStage::Evacuation)
	{
		if (!m_started)
		{
			m_started = true;
			m_flyElapsed = 0.0f;
			m_hasStart = false;
			if (m_body && m_body.hasComponent<Transform>())
				m_hasStart = world.GetWorldTransformNow(m_body, m_startPosition, m_startRotation, m_startScale);
		}
		m_flyElapsed += dt;
	}
	else if (m_started)
	{
		// 结算（Victory）时保持最后一帧位姿；意外离开（Defeat 等）则复位回停机位。
		if (stage != DemoStage::Victory && m_hasStart && m_body && m_body.isValid())
		{
			world.SetWorldTransform(m_body, m_startPosition, m_startRotation, m_startScale);
			m_flyElapsed = 0.0f;
		}
		m_started = false;
	}

	// ---- 旋翼转速：待机慢转，撤离段内按 spoolSeconds 线性加速到起飞转速 ----
	const float idleSpeed = config ? std::max(0.0f, config->idleRotorSpeed) : 0.0f;
	const float takeoffSpeed = config ? std::max(0.0f, config->takeoffRotorSpeed) : 0.0f;
	const bool flying = stage == DemoStage::Landing || m_started || stage == DemoStage::Evacuation;
	const float targetSpeed = flying ? takeoffSpeed : idleSpeed;
	const float spool = config ? std::max(0.05f, config->spoolSeconds) : 0.5f;
	const float speedRange = std::max(0.01f, std::abs(takeoffSpeed - idleSpeed));
	const float upRate = speedRange / spool;
	const float downRate = speedRange / std::max(0.4f, spool * 2.0f);
	if (m_rotorSpeed < targetSpeed)
		m_rotorSpeed = std::min(targetSpeed, m_rotorSpeed + upRate * dt);
	else
		m_rotorSpeed = std::max(targetSpeed, m_rotorSpeed - downRate * dt);

	// ---- 旋翼常驻自转（本地轴） ----
	if (m_rotorSpeed > 1e-4f)
	{
		for (Entity entity : world.getEntitiesWith<HelicopterRotor, Transform>())
		{
			auto& rotor = world.getComponent<HelicopterRotor>(entity);
			auto& transform = world.getComponent<Transform>(entity);
			const float angle = m_rotorSpeed * rotor.speedScale * rotor.direction * dt;
			if (std::abs(angle) < 1e-7f)
				continue;
			transform.rotation = glm::normalize(transform.rotation * glm::angleAxis(angle, RotorAxis(rotor.axis)));
		}
	}

	// ---- 撤离飞行：原地加速 → 垂直离地 → 环绕升高 → 沿切线飞远 ----
	if (m_started && m_hasStart && config && m_body && m_body.isValid() && m_body.hasComponent<Transform>())
	{
		const HelicopterMotion::Timeline timeline = HelicopterMotion::MakeTimeline(*config);
		const float t = std::clamp(m_flyElapsed, 0.0f, timeline.total);
		const OrbitPath path = MakeOrbitPath(*config, m_startPosition, m_startRotation);
		const glm::vec3 up(0.0f, 1.0f, 0.0f);

		glm::vec3 position = m_startPosition;
		glm::quat rotation = m_startRotation;

		if (t <= timeline.spool)
		{
			// 阶段 1：旋翼原地加速，机身不动。
		}
		else if (t <= timeline.spool + timeline.lift)
		{
			// 阶段 2：垂直离地爬升，同时把机头从停机朝向转到环绕起始行进方向。
			const float k = HelicopterMotion::Smooth01((t - timeline.spool) / timeline.lift);
			position = m_startPosition + up * (path.liftHeight * k);
			const glm::quat orbitEntry = HeadingQuat(path.Tangent(0.0f));
			rotation = glm::slerp(m_startRotation, orbitEntry, k);
		}
		else if (t <= timeline.spool + timeline.lift + timeline.orbit)
		{
			// 阶段 3：绕场景中心螺旋升高（前 kOrbitClimbFraction 段爬完 orbitClimb，随后保持高度巡航）。
			const float u = (t - timeline.spool - timeline.lift) / timeline.orbit;
			const float s = HelicopterMotion::Smooth01(u);
			const float altitude = HelicopterMotion::Smooth01(std::min(1.0f, u / kOrbitClimbFraction));
			position = path.Position(s, altitude);
			rotation = path.Rotation(s);
		}
		else
		{
			// 阶段 4：沿环绕末端切线方向加速飞远（略微向外、继续爬升）；机头平滑转到飞离航向。
			const float u = std::clamp((t - timeline.spool - timeline.lift - timeline.orbit) / timeline.depart, 0.0f, 1.0f);
			const float s = u * u * (1.6f - 0.6f * u);   // 起步为 0、持续加速，结束时速度约为均值 1.4 倍
			const glm::vec3 departFrom = path.Position(1.0f, 1.0f);
			const glm::vec3 departure = DepartDirection(path);
			position = departFrom
				+ departure * (std::max(0.0f, config->departDistance) * s)
				+ up * (std::max(0.0f, config->departClimb) * s);
			const glm::quat orbitExit = HeadingQuat(path.Tangent(1.0f));
			const glm::quat departHeading = HeadingQuat(departure);
			rotation = glm::slerp(orbitExit, departHeading, HelicopterMotion::Smooth01(std::min(1.0f, u / 0.2f)));
		}

		world.SetWorldTransform(m_body, position, rotation, m_startScale);
	}
}
