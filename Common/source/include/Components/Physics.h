#pragma once

#include "EngineExport.h"
#define GLM_ENABLE_EXPERIMENTAL
#include "glm\glm.hpp"
#include "glm/gtc/quaternion.hpp"
#include "glm/gtx/quaternion.hpp"
#include <iostream>
#include <string>
#include "ECSCore/IComponent.h"

#define _USE_MATH_DEFINES
#include <math.h>

#include "bullet/btBulletDynamicsCommon.h"
#include "bullet/BulletDynamics/Character/btKinematicCharacterController.h"
#include "bullet/BulletCollision/CollisionDispatch/btGhostObject.h"

// === 形状定义 ===
enum class ShapeType {
	Box,           // 立方体 (size = 半边长)
	Sphere,        // 球体 (size.x = 半径)
	Capsule,       // 胶囊体 (size.x = 半径, size.y = 高度)
	Cylinder,      // 圆柱体 (size.x = 半径, size.y = 高度)
	ConvexHull,    // 凸包 (从 vertices 生成)
	TriangleMesh   // 三角网格 (仅静态物体)
};

struct CollisionShape
{
	struct ChildShape
	{
		ShapeType shapeType = ShapeType::Box;
		glm::vec3 size = glm::vec3(0.5f);
		glm::vec3 position = glm::vec3(0.0f);
		glm::quat rotation = glm::identity<glm::quat>();
		std::vector<glm::vec3> vertices;  // 仅对ConvexHull和TriangleMesh有效
		std::vector<unsigned int> indices;  // 仅对TriangleMesh有效
	};

	std::vector<std::shared_ptr<ChildShape>> children;

	void AddBoxShape(const glm::vec3& size = glm::vec3(0.5f), glm::vec3 position = glm::vec3(0.0f), glm::quat rotation = glm::identity<glm::quat>())
	{
		auto shape = std::make_shared<ChildShape>();
		shape->shapeType = ShapeType::Box;
		shape->size = size;
		shape->position = position;
		shape->rotation = rotation;
		children.emplace_back(shape);
	}
	void AddSphereShape(float radius = 0.5f, glm::vec3 position = glm::vec3(0.0f), glm::quat rotation = glm::identity<glm::quat>())
	{
		radius = std::max(0.f, radius);
		auto shape = std::make_shared<ChildShape>();
		shape->shapeType = ShapeType::Sphere;
		shape->size = glm::vec3(radius);
		shape->position = position;
		shape->rotation = rotation;
		children.emplace_back(shape);
	}
	void AddCapsuleShape(float radius = 0.5f, float height = 1.0f, glm::vec3 position = glm::vec3(0.0f), glm::quat rotation = glm::identity<glm::quat>())
	{
		radius = std::max(0.f, radius);
		height = std::max(0.f, height);
		auto shape = std::make_shared<ChildShape>();
		shape->shapeType = ShapeType::Capsule;
		shape->size = glm::vec3(radius, height, radius);
		shape->position = position;
		shape->rotation = rotation;
		children.emplace_back(shape);
	}
	void AddCylinderShape(float radius = 0.5f, float height = 1.0f, glm::vec3 position = glm::vec3(0.0f), glm::quat rotation = glm::identity<glm::quat>())
	{
		radius = std::max(0.f, radius);
		height = std::max(0.f, height);
		auto shape = std::make_shared<ChildShape>();
		shape->shapeType = ShapeType::Cylinder;
		shape->size = glm::vec3(radius, height / 2.f, radius);
		shape->position = position;
		shape->rotation = rotation;
		children.emplace_back(shape);
	}
	void AddConvexHullShape(const std::vector<glm::vec3>& vertices, glm::vec3 position = glm::vec3(0.0f), glm::quat rotation = glm::identity<glm::quat>())
	{
		auto shape = std::make_shared<ChildShape>();
		shape->shapeType = ShapeType::ConvexHull;
		shape->vertices = vertices;
		shape->position = position;
		shape->rotation = rotation;
		children.emplace_back(shape);
	}
	void AddTriangleMeshShape(const std::vector<glm::vec3>& vertices, const std::vector<unsigned int>& indices, glm::vec3 position = glm::vec3(0.0f), glm::quat rotation = glm::identity<glm::quat>())
	{
		auto shape = std::make_shared<ChildShape>();
		shape->shapeType = ShapeType::TriangleMesh;
		shape->vertices = vertices;
		shape->indices = indices;
		shape->position = position;
		shape->rotation = rotation;
		children.emplace_back(shape);
	}
};

struct Physics :public IComponent
{

	CollisionShape collisionShape;

	// === 物理类型 ===
	enum class BodyType {
		Static = 0,		// 质量 = 0，不动
		Dynamic,		// 质量 > 0，受物理影响
		Kinematic		// 质量 = 0，可手动控制
	};

	BodyType bodyType = BodyType::Dynamic;

	// === 物理属性 ===
	float mass = 1.0f;				// 质量
	float friction = 0.5f;			// 摩擦 0.0-1.0
	float rollingFriction = 0.5f;	// 摩擦 0.0-1.0
	float restitution = 0.3f;		// 弹性 0.0-1.0

	// === 高级选项 ===
	bool isSensor = false;		// 传感器模式（只检测不碰撞）
	bool fixedRotation = false; // 锁定旋转（俯视角游戏常用）
	bool isBullet = false;		// 连续碰撞检测（高速物体）

	// === 角色控制器专用字段 ===
	bool isCharacter = false;           // 是否为角色控制器
	float stepHeight = 0.35f;			// 台阶高度（自动跨越上限；需低于路障/车辆高度，避免平地直接翻上去）
	float walkSpeed = 20.0f;            // 移动速度
	float jumpSpeed = 7.5f;				// 跳跃速度
	float maxSlope = 30.0f;             // 最大爬坡角度（度）
	float maxPenetrationDepth = 0.2f;

	bool allowSleep = true;				//允许休眠

	// 标记下轮处理中强制同步Transform的位置
	bool forceSyncTransform = false;
	bool forceRecalculate = false;
};

HY_DECLARE_ECS_TYPE(Physics, "engine.physics");

// 删除碰撞形状。三角网格形状（btBvhTriangleMeshShape）不拥有它引用的顶点数据（createTriangleShape 里 new 的 btTriangleMesh），
// 要一起删，否则每次重建物理体（改形状、从模型重新生成）都会泄漏一份网格
inline void DeleteCollisionShape(btCollisionShape* shape)
{
	if (!shape)
		return;
	btStridingMeshInterface* meshInterface = nullptr;
	if (shape->getShapeType() == TRIANGLE_MESH_SHAPE_PROXYTYPE)
		meshInterface = static_cast<btBvhTriangleMeshShape*>(shape)->getMeshInterface();
	delete shape;
	delete meshInterface;
}

// === 运行时数据 ===
struct HY_ENGINE_API PhysicsRuntime :public IComponent
{
	// ---- 刚体模式 ----
	btRigidBody* body = nullptr;
	btDefaultMotionState* motionState = nullptr;

	// ---- 角色模式 ----
	btKinematicCharacterController* character = nullptr;  // 角色控制器指针
	btPairCachingGhostObject* ghostObject = nullptr;      // 幽灵物体指针

	// ---- world ----
	btDiscreteDynamicsWorld* world = nullptr;

	// ---- shape ----
	btCollisionShape* shapePtr = nullptr;
	std::vector<btCollisionShape*> childShapePtrs;

	// 每次 PhysicsSystem::createBody 换一个新值（不会重复）：碰撞体调试显示据此判断形状重建了没有。
	// 不能比较形状指针——旧形状删掉后，新形状可能分到同一个地址
	uint64_t debugRevision = 0;

	virtual void OnRemove(const Entity& e) override
	{
		if (world && body) {
			world->removeRigidBody(body);
		}
		if (world && character)
		{
			world->removeAction(character);
			delete character;
			character = nullptr;
		}
		if (world && ghostObject) {
			world->removeCollisionObject(ghostObject);

			Entity* data = static_cast<Entity*>(ghostObject->getUserPointer());
			if (data)
				delete data;
			ghostObject->setUserPointer(nullptr);

			delete ghostObject;
			ghostObject = nullptr;
		}

		if (motionState)
		{
			delete motionState;
			motionState = nullptr;
		}

		for (auto ptr : childShapePtrs)
			DeleteCollisionShape(ptr);
		childShapePtrs.clear();
		if (shapePtr)
		{
			DeleteCollisionShape(shapePtr);
			shapePtr = nullptr;
		}

		if (body)
		{
			Entity* data = static_cast<Entity*>(body->getUserPointer());
			if (data)
				delete data;
			body->setUserPointer(nullptr);

			delete body;
			body = nullptr;
		}

		world = nullptr;
	}

	virtual bool ShouldDuplicate() const override { return false; }
};

HY_DECLARE_ECS_TYPE(PhysicsRuntime, "hy.engine.component.PhysicsRuntime");
