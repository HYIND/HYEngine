#include "Render/Systems/LaserBeamSystem.h"
#include "Systems/PhysicsSystem.h"
#include "ECSCore/World.h"

LaserBeamSystem::LaserBeamSystem()
{
}

void LaserBeamSystem::update(float deltaTime)
{
	std::vector<Entity> entities = m_world->getEntitiesWith<LaserBeamEmitter, Transform>();
	for (auto& entity : entities)
		UpdateLaserBeamEmitter(entity, deltaTime);
}

void LaserBeamSystem::UpdateLaserBeamEmitter(Entity& entity, float deltaTime)
{
	if (!entity)
		return;

	// 激光起点 / 方向取世界变换（跟随父级）；本系统在 update 阶段跑，用现算读
	glm::vec3 start;
	glm::quat rotation;
	glm::vec3 scale;
	if (!m_world->GetWorldTransformNow(entity, start, rotation, scale))
		return;
	auto& emitter = entity.getComponent<LaserBeamEmitter>();

	float deltaSceond = deltaTime / 1000.f;
	(void)deltaSceond;

	if (!emitter.properties)
		return;

	emitter.properties->start = start;

	constexpr float maxDistance = 500.f;
	glm::vec3 dir = glm::normalize(rotation * glm::vec3(0, 0, 1));
	glm::vec3 maxEnd = start + dir * maxDistance;

	auto physicsSystem = m_world->getSystem<PhysicsSystem>();
	if (!physicsSystem)
	{
		emitter.properties->end = maxEnd;
		return;
	}

	auto res = physicsSystem->raycast(start, maxEnd);
	if (!res.hit)
	{
		emitter.properties->end = maxEnd;
		return;
	}

	emitter.properties->end = start + dir * res.distance;
}
