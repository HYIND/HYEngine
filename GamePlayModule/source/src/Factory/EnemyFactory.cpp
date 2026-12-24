#include "stdafx.h"
#include "Factory/EnemyFactory.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "PlatformRuntimeComponents.h"
#include "GamePlayComponents.h"
#include "Components/EnemyAI.h"
#include "Components/Movement.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "VulkanRenderEngine/General/RenderHelper.h"

#include <algorithm>

Entity EnemyFactory::CreateDummy(World& world, const DummySpawnParams& params)
{
	Entity dummy = world.createEntity();

	dummy.addComponent<TagCharacter>();
	dummy.addComponent<TagEnemy>();

	auto& transform = dummy.addComponent<Transform>();
	transform.position = params.position;
	transform.rotation = params.rotation;

	auto& health = dummy.addComponent<Health>(std::max(1, params.maxHealth));
	health.currentHealth = health.maxHealth;
	health.isInvulnerable = false;

	// 静态胶囊碰撞体：站桩假人不会被打飞，只作为射线命中目标与遮挡物。
	auto& physics = dummy.addComponent<Physics>();
	physics.bodyType = Physics::BodyType::Static;
	physics.friction = 0.8f;
	physics.isSensor = false;
	physics.isBullet = true;
	physics.isCharacter = false;
	const float radius = std::max(0.05f, params.radius);
	const float height = std::max(radius * 2.0f, params.height);
	physics.collisionShape.AddCapsuleShape(radius, std::max(0.0f, height - radius * 2.0f));

	// 占位方块模型：高度与胶囊一致、中心在胶囊中心（Renderer 的 cube 半边形 = scale）。
	auto& renderModel = dummy.addComponent<RenderStaticModel>();
	renderModel.model = params.model ? params.model : RenderHelper::GetCubeModel(glm::vec3(radius, height * 0.5f, radius), 1.0f);
	if (renderModel.model)
	{
		for (auto& info : renderModel.model->GetMeshInfos())
		{
			if (info.material)
			{
				info.material->SetAlbedo(params.placeholderColor);
				info.material->SetMetallic(0.1f);
				info.material->SetRoughness(0.7f);
			}
		}
	}
	renderModel.visible = true;
	renderModel.overlayTarget = RenderOverlayDef::SceneView;

	if (params.enableAI)
	{
		dummy.addComponent<Movement>();
		auto& ai = dummy.addComponent<EnemyAI>();
		ai.enabled = true;
	}

	return dummy;
}
