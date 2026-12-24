#pragma once

#include "ECSCore/Entity.h"
#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"
#include <memory>

class World;
class StaticModel;

// 假人（占位敌人）出生参数：Demo M1 用于验证武器射线、扣血与死亡事件。
struct DummySpawnParams
{
	glm::vec3 position{ 0.0f, 1.4f, 4.0f }; // 胶囊中心（站姿时 = 地板顶面 + 半身高）
	glm::quat rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
	int maxHealth = 100;
	float radius = 0.35f;
	float height = 1.8f;
	std::shared_ptr<StaticModel> model; // 为空则用占位方块
	glm::vec3 placeholderColor{ 0.72f, 0.30f, 0.22f };
	bool enableAI = true; // 附加 EnemyAI 组件并启用（默认主动索敌/开火）
};

class EnemyFactory
{
public:
	// 创建一个假人/小兵：TagCharacter + TagEnemy + Transform + Health + Physics（静态胶囊）
	// + 占位渲染模型；enableAI=true 时附加 EnemyAI（含 Movement，供动画状态读取移动方向）。
	static Entity CreateDummy(World& world, const DummySpawnParams& params = DummySpawnParams{});
};
