#pragma once

#include "EngineExport.h"
#include "glm/glm.hpp"
#include "ECSCore/Entity.h"
#include "ECSCore/World.h"

class HY_ENGINE_API LightFactory
{
public:
	static Entity CreateDirLight(
		World& world,
		const glm::vec3& direction,
		const glm::vec3& color = glm::vec3(1.0f),
		float luxIntensity = 3.5f,
		bool castShadow = true,
		uint32_t cascadeLevel = 4,
		uint32_t shadowMapSize = 2000
	);

	static Entity CreateSpotLight(
		World& world,
		const glm::vec3 position,
		const glm::vec3& direction,
		float cdIntensity = 300.f,
		float cutOffAngle = 22.5f,
		float outercutOffAngle = 30.f,
		const glm::vec3& color = glm::vec3(1.0f),
		bool castShadow = true,
		uint32_t shadowMapSize = 1024
	);

	static Entity CreatePointLight(
		World& world,
		const glm::vec3 position,
		float cdIntensity = 300.f,
		const glm::vec3& color = glm::vec3(1.0f),
		bool castShadow = true,
		uint32_t shadowMapSize = 1024
	);

	// direction:矩形法线朝向(发光正面);位置/朝向最终存在 Transform 上,与其它光源一致
	static Entity CreateAreaLight(
		World& world,
		const glm::vec3 position,
		const glm::vec3& direction,
		float width = 5.0f,
		float height = 5.0f,
		float cdIntensity = 300.f,
		bool twoSided = false,
		const glm::vec3& color = glm::vec3(1.0f),
		bool castShadow = true,
		uint32_t shadowMapSize = 1024
	);
};
