#include "stdafx.h"
#include "Systems/CutsceneSystem.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "Components/Controller.h"
#include "Components/Movement.h"
#include "Components/DemoFlow.h"
#include "Components/Helicopter.h"
#include "Components/Transform.h"
#include "Components/CameraComponent.h"
#include "Components/CameraFollow.h"
#include "GamePlayTags.h"
#include "Systems/DemoFlowSystem.h"
#include "Systems/HelicopterSystem.h"
#include "UiRouter.h"
#include "UI/UiDom.h"

#include <algorithm>
#include <cmath>
#include <glm/gtx/quaternion.hpp>

namespace
{
	constexpr float kPi = 3.14159265358979323846f;
	const glm::vec3 kWorldUp(0.0f, 1.0f, 0.0f);

	// ---- 撤离环绕跟拍机位（相对机身：沿环绕径向向外、沿行进方向向后、上方抬高；随环绕进度 s 渐变）----
	constexpr float kOrbitCamOut0 = 9.0f;        // s=0：升空后保持中远景
	constexpr float kOrbitCamOut1 = 23.0f;       // s=1：环绕末端拉到街区外侧
	constexpr float kOrbitCamTrail0 = 3.5f;      // s=0：留出机尾空间
	constexpr float kOrbitCamTrail1 = 9.0f;      // s=1：拖在航线后方
	constexpr float kOrbitCamUp0 = 6.0f;         // s=0：升空后抬高机位
	constexpr float kOrbitCamUp1 = 12.0f;        // s=1：从更高处俯看街区
	constexpr float kOrbitLookMix0 = 0.10f;      // s=0：视线主要在直升机上
	constexpr float kOrbitLookMix1 = 0.32f;      // s=1：视线向场景中心偏移（直升机在画面上部，街区在下部）
	constexpr float kOrbitLookCenterHeight = 8.0f; // 偏移瞄准点高度（场景中心抬高一点，画面不至于全压在地面）
	constexpr float kDepartAimBlend = 0.3f;      // 目送段：从原瞄准点转向直升机所用的时间占目送段的比例
	constexpr float kDetachDrift = 2.0f;         // 目送段镜头原地缓慢外移并抬高的距离（米）

	float SmoothStep(float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	float CubicBezier(float p0, float p1, float p2, float p3, float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		const float u = 1.0f - t;
		return u * u * u * p0 + 3.0f * u * u * t * p1
			+ 3.0f * u * t * t * p2 + t * t * t * p3;
	}

	glm::vec3 CubicBezier(const glm::vec3& p0, const glm::vec3& p1,
		const glm::vec3& p2, const glm::vec3& p3, float t)
	{
		return glm::vec3(
			CubicBezier(p0.x, p1.x, p2.x, p3.x, t),
			CubicBezier(p0.y, p1.y, p2.y, p3.y, t),
			CubicBezier(p0.z, p1.z, p2.z, p3.z, t));
	}

	float BezierEase(float t)
	{
		return CubicBezier(0.0f, 0.12f, 0.88f, 1.0f, t);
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

	glm::quat LookRotation(const glm::vec3& from, const glm::vec3& target)
	{
		const glm::vec3 toTarget = target - from;
		if (glm::dot(toTarget, toTarget) < 1e-8f)
			return glm::identity<glm::quat>();
		return glm::quatLookAt(-glm::normalize(toTarget), kWorldUp);
	}
}

void CutsceneSystem::update(float deltaMilliseconds)
{
	World& world = getWorld();
	auto* flow = world.getSystem<DemoFlowSystem>();
	if (!flow)
		return;
	const auto flowEntities = world.getEntitiesWith<DemoFlow>();
	if (flowEntities.empty())
		return;
	const auto* flowConfig = world.tryGetComponent<DemoFlow>(*flowEntities.begin());
	if (!flowConfig)
		return;

	const DemoStage stage = flow->Stage();

	if (!m_active)
	{
		if (stage == DemoStage::Intro && flowConfig->playOpeningIntro && !flow->OpeningComplete())
		{
			BeginOpening(world, *flow);
		}
		else if (stage == DemoStage::BossIntro)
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
		else if (stage == DemoStage::Lockdown && flow->Encounter().IntroSeconds() >= 0)
		{
			m_previousCamera = world.GetMainCameraEntity();
			if (!m_previousCamera || !m_previousCamera.isValid()) return;
			m_active = true;
			m_kind = Kind::Lockdown;
			m_camera = world.createEntity();
			m_camera.addComponent<Transform>();
			auto& lens = m_camera.addComponent<CameraComponent>();
			lens.nearPlane = .05f;
			lens.farPlane = 800.f;
			lens.worldUp = kWorldUp;
			lens.enableOverlay = RenderOverlayDef::SceneView;
			world.SetMainCamera(m_camera);
			GetUiRouter().SetCutsceneMode(world, true);
			ResetPlayerInput(world);
			UpdateLockdown(world, *flow);
		}
		else if (stage == DemoStage::Evacuation)
		{
			BeginEvacuation(world);
		}
		return;
	}

	if (m_kind == Kind::Lockdown)
	{
		UpdateLockdown(world, *flow);
		return;
	}

	if (m_kind == Kind::Opening)
	{
		if (stage != DemoStage::Intro)
		{
			End(world);
			return;
		}

		m_elapsed += std::max(0.0f, deltaMilliseconds) * 0.001f;
		const float rise = BezierEase((m_elapsed - 5.0f) / 2.3f);
		const glm::vec3 forward = glm::normalize(m_openingEndRotation * glm::vec3(0.0f, 0.0f, 1.0f));
		glm::vec3 position = CubicBezier(
			m_startPosition,
			m_startPosition + glm::vec3(0.0f, 0.18f, 0.0f) + forward * 0.08f,
			m_endPosition - glm::vec3(0.0f, 0.08f, 0.0f) - forward * 0.04f,
			m_endPosition,
			rise);
		if (m_elapsed < 5.0f)
			position.y += std::sin(m_elapsed * 2.0f) * 0.008f;
		const glm::quat raisedRotation = glm::normalize(
			glm::slerp(m_openingStartRotation, m_openingEndRotation, rise));
		float yawOffset = 0.0f;
		if (m_elapsed < 7.3f)
			yawOffset = 0.0f;
		else if (m_elapsed < 8.6f)
			yawOffset = CubicBezier(0.0f, -2.0f, -24.0f, -24.0f, (m_elapsed - 7.3f) / 1.3f);
		else if (m_elapsed < 8.9f)
			yawOffset = -24.0f;
		else if (m_elapsed < 10.5f)
			yawOffset = CubicBezier(-24.0f, -22.0f, 24.0f, 24.0f, (m_elapsed - 8.9f) / 1.6f);
		else if (m_elapsed < 10.8f)
			yawOffset = 24.0f;
		else if (m_elapsed < 12.2f)
			yawOffset = CubicBezier(24.0f, 22.0f, 2.0f, 0.0f, (m_elapsed - 10.8f) / 1.4f);
		const glm::quat rotation = glm::normalize(
			glm::angleAxis(glm::radians(yawOffset), kWorldUp) * raisedRotation);
		world.SetWorldTransform(m_camera, position, rotation, m_openingEndScale);

		if (m_camera && m_camera.isValid())
		{
			if (auto* camera = m_camera.tryGetComponent<CameraComponent>())
				camera->fov = glm::mix(66.0f, m_openingEndFov, BezierEase((m_elapsed - 5.0f) / 2.3f));
		}

		if (UI::Doc hud = UI::FindDoc(world, "Hud"); hud.Valid())
			hud.Get("OpeningBlackout").SetOpacity(1.0f - BezierEase(m_elapsed / 5.0f));

		if (m_elapsed >= m_duration)
		{
			if (m_previousCamera && m_previousCamera.isValid())
				world.SetWorldTransform(m_previousCamera, m_endPosition, m_openingEndRotation, m_openingEndScale);
			flow->CompleteOpening();
			End(world);
		}
		return;
	}

	if (m_kind == Kind::BossIntro)
	{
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
		return;
	}

	if (m_kind == Kind::Evacuation)
	{
		if (stage != DemoStage::Evacuation)
		{
			End(world);
			return;
		}
		UpdateEvacuation(world, std::max(0.0f, deltaMilliseconds) * 0.001f);
		return;
	}
}

void CutsceneSystem::BeginOpening(World& world, DemoFlowSystem& flow)
{
	m_previousCamera = world.GetMainCameraEntity();
	if (!m_previousCamera || !m_previousCamera.isValid()
		|| !world.GetWorldTransformNow(m_previousCamera, m_endPosition, m_openingEndRotation, m_openingEndScale))
	{
		flow.CompleteOpening();
		return;
	}

	m_openingEndFov = 80.0f;
	if (const auto* playerCamera = m_previousCamera.tryGetComponent<CameraComponent>())
		m_openingEndFov = playerCamera->fov;

	const glm::vec3 forward = glm::normalize(m_openingEndRotation * glm::vec3(0.0f, 0.0f, 1.0f));
	// SpawnPoint is the normal first-person eye position. A seated camera should sit
	// only modestly below it; 0.68 m put the view near waist height in this scene.
	m_startPosition = m_endPosition - glm::vec3(0.0f, 0.35f, 0.0f) + forward * 0.08f;
	m_active = true;
	m_kind = Kind::Opening;
	m_elapsed = 0.0f;
	m_duration = 12.7f;
	if (auto* follow = m_previousCamera.tryGetComponent<CameraFollow>())
	{
		m_openingHadCameraFollow = true;
		m_openingFollowWasFirstPerson = follow->firstPersonControl;
		follow->firstPersonControl = false;
	}
	else
	{
		m_openingHadCameraFollow = false;
	}

	Entity camera = world.createEntity();
	auto& transform = camera.addComponent<Transform>();
	transform.position = m_startPosition;
	m_openingStartRotation = m_openingEndRotation
		* glm::angleAxis(glm::radians(18.0f), glm::vec3(1.0f, 0.0f, 0.0f))
		* glm::angleAxis(glm::radians(-2.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	transform.rotation = m_openingStartRotation;
	transform.scale = m_openingEndScale;
	auto& component = camera.addComponent<CameraComponent>();
	component.fov = 66.0f;
	component.nearPlane = 0.05f;
	component.farPlane = 800.0f;
	component.worldUp = kWorldUp;
	component.enableOverlay = RenderOverlayDef::SceneView;

	m_camera = camera;
	world.SetMainCamera(camera);
	GetUiRouter().SetCutsceneMode(world, true);
	GetUiRouter().SetOpeningMode(world, true);
	ResetPlayerInput(world);

	if (UI::Doc hud = UI::FindDoc(world, "Hud"); hud.Valid())
		hud.Get("OpeningBlackout").SetOpacity(1.0f);
}

void CutsceneSystem::BeginBossIntro(World& world, float durationSeconds)
{
	m_active = true;
	m_kind = Kind::BossIntro;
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
	cameraComponent.enableOverlay = RenderOverlayDef::SceneView; // 过场相机关闭第一人称叠加层

	m_camera = camera;
	world.SetMainCamera(camera);
	GetUiRouter().SetCutsceneMode(world, true);
	ResetPlayerInput(world);
}

void CutsceneSystem::UpdateLockdown(World& world, DemoFlowSystem& flow)
{
	const auto& encounter = flow.Encounter();
	const float elapsed = encounter.IntroSeconds();
	const Entity boss = encounter.Boss();
	if (flow.Stage() != DemoStage::Lockdown || elapsed < 0 || !boss || !boss.isValid() ||
		!m_camera || !m_camera.isValid())
	{
		End(world);
		return;
	}

	// Track the actual drop and landing poses. The first exposed-core window stays playable.
	const auto& mech = boss.getComponent<Transform>();
	const float fall = SmoothStep(elapsed / 1.5f);
	const float land = SmoothStep((elapsed - 1.5f) / 1.2f);
	const float impact = std::max(0.f, elapsed - 1.5f);
	const float shake = .16f * std::sin(impact * 38.f) * std::exp(-6.f * impact);
	const glm::vec3 offset = CubicBezier({-6.f, 2.6f, 12.f}, {-4.f, 1.7f, 12.f},
		{1.f, 1.15f, 10.f}, {4.f, 1.45f, 9.f}, SmoothStep(elapsed / 2.7f));
	glm::vec3 position = mech.position + mech.rotation * offset;
	position.y -= (1.f - fall) * 7.f;
	position.y += shake;
	const auto aim = mech.position + kWorldUp * (3.1f - .65f * land);
	glm::quat rotation = LookRotation(position, aim);
	auto& lens = m_camera.getComponent<CameraComponent>();
	lens.fov = 64.f - 8.f * fall;
	// Blend back to the real player viewpoint during landing recovery.
	glm::vec3 eye, scale;
	glm::quat view;
	if (elapsed > 2.1f && m_previousCamera && m_previousCamera.isValid() &&
		world.GetWorldTransformNow(m_previousCamera, eye, view, scale))
	{
		const float blend = SmoothStep((elapsed - 2.1f) / .6f);
		position = glm::mix(position, eye, blend);
		rotation = glm::slerp(rotation, view, blend);
		if (const auto* previous = m_previousCamera.tryGetComponent<CameraComponent>())
			lens.fov = glm::mix(lens.fov, previous->fov, blend);
	}
	world.SetWorldTransform(m_camera, position, rotation, glm::vec3(1.f));
}

void CutsceneSystem::BeginEvacuation(World& world)
{
	m_active = true;
	m_kind = Kind::Evacuation;
	m_elapsed = 0.0f;
	m_detachCaptured = false;
	m_previousCamera = world.GetMainCameraEntity();

	// 读取直升机参数；撤离开始时记录机身地面位姿与机头朝向（镜头偏移都相对它们计算）。
	float total = 16.4f;
	float spool = 1.6f;
	float lift = 1.8f;
	float orbit = 9.0f;
	float centerX = 14.0f;
	float centerZ = 20.0f;
	m_heliStart = glm::vec3(0.0f);
	m_heliForward = glm::vec3(0.0f, 0.0f, 1.0f);
	m_heliRight = glm::vec3(-1.0f, 0.0f, 0.0f);
	const Entity body = HelicopterQuery::FindBody(world);
	if (body)
	{
		if (const auto* helicopter = world.tryGetComponent<Helicopter>(body))
		{
			const HelicopterMotion::Timeline timeline = HelicopterMotion::MakeTimeline(*helicopter);
			total = timeline.total;
			spool = timeline.spool;
			lift = timeline.lift;
			orbit = timeline.orbit;
			centerX = helicopter->orbitCenterX;
			centerZ = helicopter->orbitCenterZ;
		}
		glm::vec3 position, scale;
		glm::quat rotation;
		if (world.GetWorldTransformNow(body, position, rotation, scale))
		{
			m_heliStart = position;
			glm::vec3 forward = rotation * glm::vec3(0.0f, 0.0f, 1.0f);
			forward.y = 0.0f;
			if (glm::dot(forward, forward) > 1e-6f)
			{
				m_heliForward = glm::normalize(forward);
				glm::vec3 right = glm::cross(m_heliForward, kWorldUp);
				if (glm::dot(right, right) > 1e-6f)
					m_heliRight = glm::normalize(right);
			}
		}
	}
	m_evacTotal = total;
	m_evacSpool = std::clamp(spool, 0.0f, total * 0.5f);
	m_evacLiftEnd = std::min(total, m_evacSpool + lift);
	m_evacOrbitEnd = std::min(total, m_evacLiftEnd + orbit);
	m_orbitCenterX = centerX;
	m_orbitCenterZ = centerZ;
	m_detachCaptured = false;
	m_detachPosition = glm::vec3(0.0f);
	m_detachAim = glm::vec3(0.0f);
	m_detachOutward = glm::vec3(0.0f);

	// 镜头初始位：机身侧后方 3/4 视角，画幅略高于地面
	const glm::vec3 startOffset = -m_heliForward * 9.0f + m_heliRight * 3.2f + kWorldUp * 2.3f;
	const glm::vec3 startPosition = m_heliStart + startOffset;
	const glm::vec3 startTarget = m_heliStart + kWorldUp * 1.5f;

	Entity camera = world.createEntity();
	auto& transform = camera.addComponent<Transform>();
	transform.position = startPosition;
	transform.rotation = LookRotation(startPosition, startTarget);
	transform.scale = glm::vec3(1.0f);

	auto& cameraComponent = camera.addComponent<CameraComponent>();
	cameraComponent.fov = 52.0f;
	cameraComponent.nearPlane = 0.05f;
	cameraComponent.farPlane = 800.0f;
	cameraComponent.worldUp = kWorldUp;
	cameraComponent.enableOverlay = RenderOverlayDef::SceneView; // 过场相机关闭第一人称叠加层

	m_camera = camera;
	world.SetMainCamera(camera);
	GetUiRouter().SetCutsceneMode(world, true);
	ResetPlayerInput(world);
}

void CutsceneSystem::UpdateEvacuation(World& world, float deltaSeconds)
{
	m_elapsed += deltaSeconds;
	if (!m_camera || !m_camera.isValid())
		return;

	const Entity body = HelicopterQuery::FindBody(world);
	glm::vec3 heliPosition = m_heliStart;
	glm::vec3 heliForward = m_heliForward;
	if (body)
	{
		glm::vec3 position, scale;
		glm::quat rotation;
		if (world.GetWorldTransformNow(body, position, rotation, scale))
		{
			heliPosition = position;
			glm::vec3 forward = rotation * glm::vec3(0.0f, 0.0f, 1.0f);
			forward.y = 0.0f;
			if (glm::dot(forward, forward) > 1e-6f)
				heliForward = glm::normalize(forward);
		}
	}

	// 环绕径向（从场景中心指向直升机）与行进方向（机身机头水平朝向）都由实时位姿推出。
	glm::vec3 outward = glm::vec3(heliPosition.x - m_orbitCenterX, 0.0f, heliPosition.z - m_orbitCenterZ);
	float outwardLength = glm::length(outward);
	if (outwardLength > 1e-4f)
		outward /= outwardLength;
	else
		outward = glm::vec3(-heliForward.z, 0.0f, heliForward.x);

	const glm::vec3 F = m_heliForward;
	const glm::vec3 R = m_heliRight;
	const glm::vec3 up = kWorldUp;
	const float t = m_elapsed;
	const float spoolEnd = std::max(0.01f, m_evacSpool);
	const float liftEnd = std::max(spoolEnd + 0.01f, m_evacLiftEnd);
	const float orbitEnd = std::max(liftEnd + 0.01f, m_evacOrbitEnd);
	const float total = std::max(orbitEnd + 0.01f, m_evacTotal);
	const glm::vec3 sceneCenter(m_orbitCenterX, kOrbitLookCenterHeight, m_orbitCenterZ);

	// 推近后贴近机侧的机位（保持在中轴走廊内，避开两侧摊位/灯柱）
	const glm::vec3 pushEndOffset = -F * 7.0f + R * 3.8f + up * 2.2f;
	const glm::vec3 pushAimOffset = up * 1.5f + F * 0.6f;

	// 环绕跟拍机位：s ∈ [0,1] 为环绕进度（已缓动）
	auto orbitCamera = [&](float s, glm::vec3& outPosition, glm::vec3& outAim)
	{
		const float outDist = kOrbitCamOut0 + (kOrbitCamOut1 - kOrbitCamOut0) * s;
		const float trail = kOrbitCamTrail0 + (kOrbitCamTrail1 - kOrbitCamTrail0) * s;
		const float upOffset = kOrbitCamUp0 + (kOrbitCamUp1 - kOrbitCamUp0) * s;
		const float lookMix = kOrbitLookMix0 + (kOrbitLookMix1 - kOrbitLookMix0) * s;
		outPosition = heliPosition + outward * outDist - heliForward * trail + up * upOffset;
		outAim = glm::mix(heliPosition + up * 1.5f, sceneCenter, lookMix);
	};

	glm::vec3 position = m_heliStart;
	glm::vec3 lookTarget = m_heliStart + up * 1.5f;

	if (t <= spoolEnd)
	{
		// 阶段 1：直升机原地加速旋翼，镜头从侧后方向机侧缓慢推近
		const float s = SmoothStep(t / spoolEnd);
		const glm::vec3 startOffset = -F * 9.0f + R * 3.2f + up * 2.3f;
		position = glm::mix(m_heliStart + startOffset, heliPosition + pushEndOffset, s);
		lookTarget = glm::mix(m_heliStart + up * 1.5f, heliPosition + pushAimOffset, s);
	}
	else if (t <= liftEnd)
	{
		// 阶段 2：直升机垂直离地并转向环绕航向；镜头跟着升起，由机侧推近位过渡到环绕起始机位
		const float k = SmoothStep((t - spoolEnd) / (liftEnd - spoolEnd));
		glm::vec3 orbitPosition, orbitAim;
		orbitCamera(0.0f, orbitPosition, orbitAim);
		position = glm::mix(heliPosition + pushEndOffset, orbitPosition, k);
		lookTarget = glm::mix(heliPosition + up * 1.5f + F * (0.6f * (1.0f - k)), orbitAim, k);
	}
	else if (t <= orbitEnd)
	{
		// 阶段 3：跟着直升机环绕场景中心升高；机位随进度外移/抬高，视线逐渐偏向场景中心
		const float u = (t - liftEnd) / (orbitEnd - liftEnd);
		const float s = SmoothStep(u);
		orbitCamera(s, position, lookTarget);
	}
	else
	{
		// 阶段 4（目送）：镜头脱离跟拍，停在原地缓慢外移/抬高；视线先留在街区，再平滑抬起追着直升机飞远
		if (!m_detachCaptured)
		{
			m_detachCaptured = true;
			m_detachOutward = outward;
			orbitCamera(1.0f, m_detachPosition, m_detachAim);
		}
		const float u = std::clamp((t - orbitEnd) / (total - orbitEnd), 0.0f, 1.0f);
		const float drift = SmoothStep(u) * kDetachDrift;
		position = m_detachPosition + m_detachOutward * drift + up * (0.7f * drift);
		const float aimBlend = SmoothStep(std::min(1.0f, u / kDepartAimBlend));
		lookTarget = glm::mix(m_detachAim, heliPosition + up * 1.2f, aimBlend);
	}

	world.SetWorldTransform(m_camera, position, LookRotation(position, lookTarget), glm::vec3(1.0f));
}

void CutsceneSystem::End(World& world)
{
	const bool wasOpening = m_kind == Kind::Opening;
	m_active = false;
	m_kind = Kind::None;
	if (wasOpening)
	{
		if (m_openingHadCameraFollow && m_previousCamera && m_previousCamera.isValid())
			if (auto* follow = m_previousCamera.tryGetComponent<CameraFollow>())
				follow->firstPersonControl = m_openingFollowWasFirstPerson;

		const glm::vec3 forward = glm::normalize(m_openingEndRotation * glm::vec3(0.0f, 0.0f, 1.0f));
		const float horizontal = glm::length(glm::vec2(forward.x, forward.z));
		for (Entity player : world.getEntitiesWith<TagPlayer, Controller>())
		{
			auto& controller = world.getComponent<Controller>(player);
			controller.yaw = glm::degrees(std::atan2(forward.z, forward.x));
			controller.pitch = std::clamp(glm::degrees(std::atan2(forward.y, horizontal)), -89.0f, 89.0f);
			break;
		}
	}
	if (wasOpening)
		GetUiRouter().SetOpeningMode(world, false);
	GetUiRouter().SetCutsceneMode(world, false);
	ResetPlayerInput(world);

	if (m_camera && m_camera.isValid())
		world.destroyEntityLater(m_camera);
	m_camera = Entity();

	if (m_previousCamera && m_previousCamera.isValid())
		world.SetMainCamera(m_previousCamera);
	m_previousCamera = Entity();
}
