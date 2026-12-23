#include "Systems/MapBoundarySystem.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "ECSCore/World.h"

static btVector3 GlmToBullet(const glm::vec3& v) {
	return btVector3(v.x, v.y, v.z);
}

static btQuaternion GlmToBullet(const glm::quat& q) {
	return btQuaternion(q.x, q.y, q.z, q.w);
}

void MapBoundarySystem::SetBoundaryHeight(float height)
{
	boundaryHeight = height;
}

void MapBoundarySystem::update(float deltaTime)
{
	auto entities = m_world->getEntitiesWith<TagCharacter>();
	for (Entity& entity : entities)
	{
		if (!entity.hasComponent<Transform>())
			continue;

		// 越界判定/归位都在世界空间；实体挂在父节点下时经 World 接口反算回本地
		glm::vec3 worldPosition;
		glm::quat worldRotation;
		glm::vec3 worldScale;
		if (!m_world->GetWorldTransformNow(entity, worldPosition, worldRotation, worldScale))
			continue;

		if (worldPosition.y <= boundaryHeight)
		{
			worldPosition = glm::vec3(5, 6, 100);
			worldRotation = glm::identity<glm::quat>();
			m_world->SetWorldTransform(entity, worldPosition, worldRotation, worldScale);
		}

		if (!entity.hasComponent<PhysicsRuntime>())
			continue;

		auto& runtime = entity.getComponent<PhysicsRuntime>();
		if (runtime.ghostObject)
		{
			btTransform btTrans;
			btTrans.setOrigin(GlmToBullet(worldPosition));
			btTrans.setRotation(GlmToBullet(worldRotation));
			runtime.ghostObject->setWorldTransform(btTrans);
		}
	}
}
