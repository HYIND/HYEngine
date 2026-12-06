#include "CommonData/LightFactory.h"
#include "CommonComponent.h"

Entity LightFactory::CreateDirLight(
	World& world,
	const glm::vec3& direction,
	const glm::vec3& color,
	float luxIntensity,
	bool castShadow,
	uint32_t cascadeLevel,
	uint32_t shadowMapSize
)
{
	Entity entity = world.createEntity();
	DirectionalLightData light;
	light.color = color;
	light.luxIntensity = luxIntensity;
	light.cascadeLevel = cascadeLevel;
	light.shadowMapSize = shadowMapSize;
	light.castShadow = castShadow;
	auto& renderlight = entity.addComponent<RenderLight>(light);
	renderlight.renderCube = false;
	auto& trans = entity.addComponent<Transform>();
	trans.rotation = glm::rotation(glm::vec3(0.0f, 0.0f, 1.0f), glm::normalize(direction));

	return entity;
}

Entity LightFactory::CreateSpotLight(
	World& world,
	const glm::vec3 position,
	const glm::vec3& direction,
	float cdIntensity,
	float cutOffAngle,
	float outercutOffAngle,
	const glm::vec3& color,
	bool castShadow,
	uint32_t shadowMapSize
)
{
	Entity entity = world.createEntity();
	SpotLightData light;
	light.color = color;
	light.cdIntensity = cdIntensity;
	light.cutOffAngle = cutOffAngle;
	light.outercutOffAngle = outercutOffAngle;
	light.shadowMapSize = shadowMapSize;
	light.castShadow = castShadow;
	auto& renderlight = entity.addComponent<RenderLight>(light);
	renderlight.renderCube = false;
	auto& trans = entity.addComponent<Transform>();
	trans.position = position;
	trans.rotation = glm::rotation(glm::vec3(0.0f, 0.0f, 1.0f), glm::normalize(direction));

	return entity;
}

Entity LightFactory::CreatePointLight(
	World& world,
	const glm::vec3 position,
	float cdIntensity,
	const glm::vec3& color,
	bool castShadow,
	uint32_t shadowMapSize
)
{
	Entity entity = world.createEntity();
	PointLightData light;
	light.color = color;
	light.cdIntensity = cdIntensity;
	light.shadowMapSize = shadowMapSize;
	light.castShadow = castShadow;
	auto& renderlight = entity.addComponent<RenderLight>(light);
	renderlight.renderCube = false;
	auto& trans = entity.addComponent<Transform>();
	trans.position = position;

	return entity;
}

Entity LightFactory::CreateAreaLight(
	World& world,
	const glm::vec3 position,
	const glm::vec3& direction,
	float width,
	float height,
	float cdIntensity,
	bool twoSided,
	const glm::vec3& color,
	bool castShadow,
	uint32_t shadowMapSize
)
{
	Entity entity = world.createEntity();
	AreaLightData light;
	light.color = color;
	light.cdIntensity = cdIntensity;
	light.width = width;
	light.height = height;
	light.twoSided = twoSided;
	light.shadowMapSize = shadowMapSize;
	light.castShadow = castShadow;
	auto& renderlight = entity.addComponent<RenderLight>(light);
	renderlight.renderCube = false;
	auto& trans = entity.addComponent<Transform>();
	trans.position = position;
	// 和 SpotLight 一致:矩形法线朝向用 +Z 轴旋转到 direction,矩形的 right/up 轴后续从该旋转矩阵推导
	trans.rotation = glm::rotation(glm::vec3(0.0f, 0.0f, 1.0f), glm::normalize(direction));

	return entity;
}
