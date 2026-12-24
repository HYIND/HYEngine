#include "stdafx.h"
#include "Systems/CutsceneSystem.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "Components/Controller.h"
#include "Components/Movement.h"
#include "Components/DemoFlow.h"
#include "Components/Transform.h"
#include "Components/CameraComponent.h"
#include "GamePlayTags.h"
#include "Systems/DemoFlowSystem.h"
#include "UiRouter.h"

#include <algorithm>
#include <cmath>

namespace
{
	constexpr float kPi = 3.14159265358979323846f;
	const glm::vec3 kWorldUp(0.0f, 1.0f, 0.0f);

	float SmoothStep(float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	// 进入/离开过场时清空玩家输入意图：宿主已冻结键鼠，但实体上的 Controller/Movement
	// 可能还保留进入过场前按住的移动/开火状态，必须显式归零。
	void ResetPlayerInput(World& world)
	{
		for (Entity entity : world.getEntitiesWith<TagPlayer, Controller>())
		{
			auto& controller = world.getComponent<Controller>(entity);
			controller.setForwardBackward(Controller::ForwardBackward::NONE);
			controller.setLeftRight(Controller::LeftRight::NONE);
			controller.setUpDown(Controller::UpDown::NONE);
			controller.setWantToFire(false);
			controller.setWantToJump(false);
			controller.setWantToReload(false);
		}
		for (Entity entity : world.getEntitiesWith<TagPlayer, Movement>())
		{
			auto& movement = world.getComponent<Movement>(entity);
			movement.setCurrentMoveDirection(glm::vec3(0.0f));
			movement.SetCurrentJump(false);
		}
	}
}

void CutsceneSystem::update(float deltaMilliseconds)
{
	World& world = getWorld();
	auto* flow = world.getSystem<DemoFlowSystem>();
	if (!flow)
		return;

	const DemoStage stage = flow->Stage();

	if (!m_active)
	{
		if (stage == DemoStage::BossIntro)
		{
			float duration = 2.0f;
			const auto flows = world.getEntitiesWith<DemoFlow>();
			if (!flows.empty())
			{
				if (const auto* config = world.tryGetComponent<DemoFlow>(*flows.begin()))
					duration = std::max(0.1f, config->bossIntroSeconds);
			}
			BeginBossIntro(world, duration);
		}
		return;
	}

	if (stage != DemoStage::BossIntro)
	{
		End(world);
		return;
	}

	// 过场期间 deltaMilliseconds 仍按正常时间流动（过场不改 timeScale），只做镜头插值。
	m_elapsed += std::max(0.0f, deltaMilliseconds) * 0.001f;
	if (!m_camera || !m_camera.isValid())
		return;

	const float t = SmoothStep(m_elapsed / std::max(0.01f, m_duration));
	glm::vec3 position = glm::mix(m_startPosition, m_endPosition, t);

	// 轻微手持呼吸感，避免镜头完全僵直
	const float breathe = std::sin(m_elapsed * 1.7f) * 0.015f;
	position.y += breathe;

	glm::vec3 toTarget = m_lookAt - position;
	glm::quat rotation = glm::identity<glm::quat>();
	if (glm::length(toTarget) > 1e-4f)
		rotation = glm::quatLookAt(-glm::normalize(toTarget), kWorldUp);

	world.SetWorldTransform(m_camera, position, rotation, glm::vec3(1.0f));
}

void CutsceneSystem::BeginBossIntro(World& world, float durationSeconds)
{
	m_active = true;
	m_elapsed = 0.0f;
	m_duration = durationSeconds;
	m_previousCamera = world.GetMainCameraEntity();

	// 镜头路径：广场左侧前方缓慢推近 Boss，注视点取 Boss 胸口高度（Boss 模型放大 1.3 倍）。
	glm::vec3 bossPosition(24.0f, 0.54f, 46.5f);
	float bossScale = 1.3f;
	for (Entity entity : world.getEntitiesWith<TagDemoBoss, Transform>())
	{
		glm::vec3 position, scale;
		glm::quat rotation;
		if (world.GetWorldTransformNow(entity, position, rotation, scale))
		{
			bossPosition = position;
			bossScale = std::max(0.5f, scale.y);
			break;
		}
	}
	m_lookAt = bossPosition + glm::vec3(0.0f, 1.55f * bossScale, 0.0f);
	m_startPosition = bossPosition + glm::vec3(-3.6f, 2.0f, -6.2f);
	m_endPosition = bossPosition + glm::vec3(-2.4f, 1.45f, -3.4f);

	Entity camera = world.createEntity();
	auto& transform = camera.addComponent<Transform>();
	transform.position = m_startPosition;
	transform.rotation = glm::identity<glm::quat>();
	transform.scale = glm::vec3(1.0f);

	auto& cameraComponent = camera.addComponent<CameraComponent>();
	cameraComponent.fov = 58.0f;
	cameraComponent.nearPlane = 0.05f;
	cameraComponent.farPlane = 800.0f;
	cameraComponent.worldUp = kWorldUp;
	cameraComponent.firstPersonFov = 0.0f;   // 过场相机不渲染第一人称叠加层

	m_camera = camera;
	world.SetMainCamera(camera);
	GetUiRouter().SetCutsceneMode(world, true);
	ResetPlayerInput(world);
}

void CutsceneSystem::End(World& world)
{
	m_active = false;
	GetUiRouter().SetCutsceneMode(world, false);
	ResetPlayerInput(world);

	if (m_camera && m_camera.isValid())
		world.destroyEntityLater(m_camera);
	m_camera = Entity();

	if (m_previousCamera && m_previousCamera.isValid())
		world.SetMainCamera(m_previousCamera);
	m_previousCamera = Entity();
}
