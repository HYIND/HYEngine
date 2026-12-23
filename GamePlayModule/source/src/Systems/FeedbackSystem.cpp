#include "stdafx.h"
#include "Systems/FeedbackSystem.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "PlatformRuntimeComponents.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"

#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "VulkanRenderEngine/General/RenderHelper.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

namespace
{
	constexpr float kTracerThickness = 0.022f;
	constexpr float kTracerLifetime = 0.055f;
	constexpr float kMuzzleLifetime = 0.045f;
	constexpr float kImpactLifetime = 0.085f;

	glm::quat LookRotation(const glm::vec3& forward)
	{
		glm::vec3 up(0.0f, 1.0f, 0.0f);
		if (std::abs(forward.y) > 0.98f)
			up = glm::vec3(1.0f, 0.0f, 0.0f);
		return glm::quatLookAt(-forward, up);   // 本地 +Z 朝向 forward
	}
}

void FeedbackSystem::onAttach(World& world)
{
	m_world->Subscribe<FeedbackSystem, WeaponShootEvent>(
		[this](const WeaponShootEvent& event) { onWeaponShoot(event); });
}

void FeedbackSystem::ensureModels()
{
	if (m_tracerModel)
		return;

	auto base = RenderHelper::GetCubeModel(glm::vec3(0.5f), 1.0f);
	if (!base)
		return;

	auto makeModel = [&base](const glm::vec3& albedo, const glm::vec3& emission, float strength)
		{
			std::shared_ptr<StaticModel> model = base->Clone(true, true);
			if (!model)
				return model;
			for (auto& info : model->GetMeshInfos())
			{
				if (!info.material)
					continue;
				info.material->SetAlbedo(albedo);
				info.material->SetMetallic(0.0f);
				info.material->SetRoughness(1.0f);
				info.material->SetEmissionColor(emission);
				info.material->SetEmissionStrength(strength);
			}
			return model;
		};

	m_tracerModel = makeModel({ 1.0f, 0.9f, 0.5f }, { 1.0f, 0.85f, 0.45f }, 10.0f);
	m_muzzleModel = makeModel({ 1.0f, 0.8f, 0.4f }, { 1.0f, 0.75f, 0.3f }, 18.0f);
	m_impactWorldModel = makeModel({ 1.0f, 0.95f, 0.8f }, { 1.0f, 0.9f, 0.65f }, 14.0f);
	m_impactEnemyModel = makeModel({ 1.0f, 0.45f, 0.3f }, { 1.0f, 0.35f, 0.2f }, 16.0f);
}

void FeedbackSystem::spawnEffect(Entity entity, float lifetime)
{
	m_effects.push_back(TimedEffect{ entity, lifetime });
}

void FeedbackSystem::onWeaponShoot(const WeaponShootEvent& event)
{
	ensureModels();

	glm::vec3 dir = event.direction;
	const float dirLength = glm::length(dir);
	if (dirLength < 1e-4f)
		return;
	dir /= dirLength;

	const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
	const glm::vec3 stableUp = std::abs(dir.y) > 0.98f ? glm::vec3(1.0f, 0.0f, 0.0f) : worldUp;
	const glm::vec3 right = glm::normalize(glm::cross(stableUp, dir));
	const glm::vec3 up = glm::normalize(glm::cross(dir, right));

	// 枪口位置近似：眼睛位置向右下前方偏一点（与 PlayerFactory 的枪模本地位置对应）。
	const glm::vec3 muzzle = event.origin + right * 0.24f - up * 0.16f + dir * 0.55f;

	// 枪口闪光
	if (m_muzzleModel)
	{
		Entity flash = m_world->createEntity();
		auto& transform = flash.addComponent<Transform>();
		transform.position = muzzle + dir * 0.03f;
		transform.rotation = glm::identity<glm::quat>();
		transform.scale = glm::vec3(0.07f);

		auto& renderModel = flash.addComponent<RenderStaticModel>();
		renderModel.model = m_muzzleModel;
		renderModel.visible = true;
		renderModel.overlayTarget = RenderOverlayDef::SceneView;
		spawnEffect(flash, kMuzzleLifetime);
	}

	// 弹道拖尾：从枪口到命中点/最大射程
	const glm::vec3 end = event.hit ? event.hitPoint : (event.origin + dir * 90.0f);
	const glm::vec3 delta = end - muzzle;
	const float distance = glm::length(delta);
	if (m_tracerModel && distance > 0.1f)
	{
		const glm::vec3 beamDir = delta / distance;

		Entity tracer = m_world->createEntity();
		auto& transform = tracer.addComponent<Transform>();
		transform.position = muzzle + beamDir * (distance * 0.5f);
		transform.rotation = LookRotation(beamDir);
		transform.scale = glm::vec3(kTracerThickness, kTracerThickness, distance);

		auto& renderModel = tracer.addComponent<RenderStaticModel>();
		renderModel.model = m_tracerModel;
		renderModel.visible = true;
		renderModel.overlayTarget = RenderOverlayDef::SceneView;
		spawnEffect(tracer, kTracerLifetime);
	}

	// 命中火花
	if (event.hit)
	{
		const bool hitEnemy = event.hitEntity && event.hitEntity.isValid() && event.hitEntity.hasComponent<TagEnemy>();
		const auto& model = hitEnemy ? m_impactEnemyModel : m_impactWorldModel;
		if (model)
		{
			Entity impact = m_world->createEntity();
			auto& transform = impact.addComponent<Transform>();
			transform.position = event.hitPoint + event.hitNormal * 0.04f;
			transform.rotation = glm::identity<glm::quat>();
			transform.scale = glm::vec3(hitEnemy ? 0.12f : 0.09f);

			auto& renderModel = impact.addComponent<RenderStaticModel>();
			renderModel.model = model;
			renderModel.visible = true;
			renderModel.overlayTarget = RenderOverlayDef::SceneView;
			spawnEffect(impact, kImpactLifetime);
		}
	}
}

void FeedbackSystem::postUpdate(float deltaTime)
{
	for (auto it = m_effects.begin(); it != m_effects.end();)
	{
		it->remaining -= deltaTime;
		if (it->remaining <= 0.0f)
		{
			if (it->entity && it->entity.isValid())
				m_world->destroyEntityLater(it->entity);
			it = m_effects.erase(it);
		}
		else
		{
			++it;
		}
	}
}
