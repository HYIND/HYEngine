#include "stdafx.h"
#include "Systems/CameraShakeSystem.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

void CameraShakeSystem::onAttach(World& world)
{
	m_world->Subscribe<CameraShakeSystem, DamageEvent>(
		[this](const DamageEvent& event) { onDamage(event); });
}

void CameraShakeSystem::onDamage(const DamageEvent& event)
{
	if (!event.target || !event.target.hasComponent<TagPlayer>())
		return;
	if (event.damage <= 0)
		return;

	const float intensity = std::min(2.5f, 0.8f + static_cast<float>(event.damage) * 0.10f);
	m_intensity = m_active ? std::max(m_intensity, intensity) : intensity;
	m_time = 0.0f;
	m_duration = 0.20f;
	m_active = true;
}

void CameraShakeSystem::postUpdate(float deltaTime)
{
	if (!m_active)
		return;
	const float dt = std::max(0.0f, deltaTime) * 0.001f;
	m_time += dt;
	if (m_time >= m_duration)
	{
		m_active = false;
		return;
	}

	World& world = getWorld();
	const Entity camera = world.GetMainCameraEntity();
	if (!camera || !camera.hasComponent<Transform>())
		return;

	glm::vec3 position, scale;
	glm::quat rotation;
	if (!world.GetWorldTransformNow(camera, position, rotation, scale))
		return;

	const float fade = 1.0f - m_time / m_duration;
	const float amplitude = m_intensity * fade * fade;
	const float t = m_time * 70.0f;
	const glm::vec3 right = rotation * glm::vec3(1.0f, 0.0f, 0.0f);
	const glm::vec3 up = rotation * glm::vec3(0.0f, 1.0f, 0.0f);

	const float dx = std::sin(t * 1.9f + 0.3f) * amplitude * 0.030f;
	const float dy = std::sin(t * 2.7f + 1.1f) * amplitude * 0.024f;
	const float roll = glm::radians(std::sin(t * 2.1f + 0.7f) * amplitude * 1.1f);

	position += right * dx + up * dy;
	rotation = rotation * glm::angleAxis(roll, glm::vec3(0.0f, 0.0f, 1.0f));
	world.SetWorldTransform(camera, position, rotation, scale);
}
