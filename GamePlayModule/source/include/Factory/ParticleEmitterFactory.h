#pragma once

#include "stdafx.h"
#include "glm/glm.hpp"
#include "ECSCore/Entity.h"
#include "ECSCore/World.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "CommonData/LightFactory.h"

class ParticleEmitterFactory
{
public:
	static Entity CreateFireEmitter(World& world, const glm::vec3& position, const glm::quat& rotation);
	static Entity CreateVortexEmitter(World& world, const glm::vec3& position, const glm::quat& rotation);
	static Entity CreateTestEmitter(World& world, const glm::vec3& position, const glm::quat& rotation, std::shared_ptr<StaticModel> model);
	static Entity CreateTestEmitter(World& world, const glm::vec3& position, const glm::quat& rotation, std::shared_ptr<Material> material);

	// 整行消除特效：粒子沿 width 宽度整行出生、向外飞散 + 上抛弧线，AlphaBlend 硬边彩色碎块。
	// position 传行中心；width 用世界单位（俄罗斯方块棋盘宽 10）。
	static Entity CreateClearRowEmitter(World& world, const glm::vec3& position, const glm::vec3& color, float width, float scale = 1.0f);
};