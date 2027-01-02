#include "stdafx.h"
#include "Systems/HudSystem.h"

#include "ECSCore/World.h"
#include "GamePlayComponents.h"
#include "Components/WeaponAimState.h"
#include "GamePlayEventDef.h"
#include "CommonData/Camera.h"
#include "Components/CameraComponent.h"
#include "Components/DemoFlow.h"
#include "Components/Helicopter.h"
#include "Components/Transform.h"
#include "Systems/DemoFlowSystem.h"
#include "Systems/HelicopterSystem.h"
#include "UI/UiDom.h"
#include "UiRouter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
	constexpr float kHitMarkerDuration = 0.09f;

	std::string FormatHealth(int current, int max)
	{
		char buffer[64] = {};
		std::snprintf(buffer, sizeof(buffer), "生命 %d / %d", current, max);
		return buffer;
	}

	std::string FormatAmmo(int current, int reserve, bool infinite)
	{
		char buffer[64] = {};
		if (infinite)
			std::snprintf(buffer, sizeof(buffer), "%d / ∞", current);
		else
			std::snprintf(buffer, sizeof(buffer), "%d / %d", current, reserve);
		return buffer;
	}

	// ObjectiveDistance 文本的显示宽度估算（hud.ui：fontSize 24 / bold / 文本形如 "12 m"）。
	// 节点容器宽 132 且文字在容器内居中：若按容器边缘定位，靠屏幕边缘翻边后
	// 文字会被容器居中推得离圆点很远；这里按实际字符估算宽度，让文字中心紧贴圆点。
	float EstimateDistanceTextWidth(const std::string& text)
	{
		constexpr float kFontSize = 24.0f;
		float width = 0.0f;
		for (unsigned char c : text)
		{
			if (c >= '0' && c <= '9') width += kFontSize * 0.62f;
			else if (c == ' ') width += kFontSize * 0.32f;
			else if (c == 'm') width += kFontSize * 0.88f;
			else width += kFontSize * 0.6f;
		}
		return width * 1.05f; // bold 字体略宽
	}
}

void HudSystem::onAttach(World& world)
{
	m_world->Subscribe<HudSystem, WeaponShootEvent>(
		[this](const WeaponShootEvent& event) { onWeaponShoot(event); });
}

void HudSystem::onWeaponShoot(const WeaponShootEvent& event)
{
	// 命中敌人时显示命中标记（十字准星上的 ×）
	if (!event.hit || !event.hitEntity.isValid())
		return;
	if (!event.hitEntity.hasComponent<TagEnemy>())
	{
		const auto* flow = m_world->getSystem<DemoFlowSystem>();
		if (!flow || flow->Encounter().Boss() != event.hitEntity) return;
	}

	m_hitMarkerRemaining = kHitMarkerDuration;
}

void HudSystem::postUpdate(float deltaTime)
{
	World& world = getWorld();

	UI::Doc doc = UI::FindDoc(world, "Hud");
	if (!doc.Valid())
		return;

	const bool firstUpdate = !m_initialized;
	if (firstUpdate)
	{
		m_initialized = true;
		if (UI::Element hitMarker = doc.Get("HitMarker"); hitMarker.Valid())
			hitMarker.SetVisible(false);
		if (UI::Element reloadHint = doc.Get("ReloadHint"); reloadHint.Valid())
			reloadHint.SetVisible(false);
		if (UI::Element damageOverlay = doc.Get("DamageOverlay"); damageOverlay.Valid())
			damageOverlay.SetVisible(false);
		if (UI::Element bossBarRoot = doc.Get("BossBarRoot"); bossBarRoot.Valid())
			bossBarRoot.SetVisible(false);
		if (UI::Element marker = doc.Get("ObjectiveMarker"); marker.Valid())
			marker.SetVisible(false);
		if (UI::Element ring = doc.Get("ObjectiveMarkerRing"); ring.Valid())
			ring.SetVisible(false);
		if (UI::Element distance = doc.Get("ObjectiveDistance"); distance.Valid())
			distance.SetVisible(false);
	}

	// ---- 玩家与生命 ----
	Entity player;
	for (Entity entity : world.getEntitiesWith<TagPlayer, Health>())
	{
		player = entity;
		break;
	}

	if (player)
	{
		if (const Health* health = player.tryGetComponent<Health>())
		{
			// 玩家掉血：短促红屏受击提示（红屏面板由 hud.ui 提供，仅切显隐）
			if (m_lastPlayerHealth >= 0 && health->currentHealth < m_lastPlayerHealth)
				m_damageFlashRemaining = 0.22f;
			m_lastPlayerHealth = health->currentHealth;

			const std::string healthText = FormatHealth(health->currentHealth, health->maxHealth);
			if (healthText != m_lastHealthText)
			{
				m_lastHealthText = healthText;
				if (UI::Element element = doc.Get("HealthText"); element.Valid())
					element.SetText(m_lastHealthText);
			}
			if (health->currentHealth != m_lastHealthBarValue)
			{
				m_lastHealthBarValue = health->currentHealth;
				if (UI::Element bar = doc.Get("HealthBar"); bar.Valid())
					bar.SetValue(static_cast<float>(m_lastHealthBarValue));
			}
		}
	}

	// ---- 当前武器弹药 ----
	bool showReloadHint = false;
	std::string reloadHintText;
	float aimProgress = 0.0f;

	const auto* owner = player ? player.tryGetComponent<WeaponOwner>() : nullptr;
	if (owner)
	{
		Entity weapon = owner->getCurrentWeapon();
		if (weapon && weapon.isValid())
		{
			const auto* basic = weapon.tryGetComponent<WeaponBasic>();
			const auto* state = weapon.tryGetComponent<WeaponState>();
			if (const auto* aim = weapon.tryGetComponent<WeaponAimState>())
				aimProgress = aim->aimProgress;
			if (basic && state)
			{
				const bool infiniteAmmo = basic->infiniteAmmo;
				const std::string ammoText = FormatAmmo(state->currentAmmo, state->reserveAmmo, infiniteAmmo);
				if (ammoText != m_lastAmmoText)
				{
					m_lastAmmoText = ammoText;
					if (UI::Element element = doc.Get("AmmoText"); element.Valid())
						element.SetText(m_lastAmmoText);
				}

				if (state->isReloading)
				{
					showReloadHint = true;
					reloadHintText = "换弹中...";
				}
				else if (!infiniteAmmo && state->currentAmmo <= 0 && state->reserveAmmo <= 0)
				{
					showReloadHint = true;
					reloadHintText = "弹药耗尽";
				}
				else if (state->currentAmmo <= 5 && (infiniteAmmo || state->reserveAmmo > 0))
				{
					showReloadHint = true;
					reloadHintText = "按 R 换弹";
				}
			}
		}
	}

	if (showReloadHint && reloadHintText != m_lastReloadText)
	{
		m_lastReloadText = reloadHintText;
		if (UI::Element hint = doc.Get("ReloadHint"); hint.Valid())
			hint.SetText(m_lastReloadText);
	}
	else if (!showReloadHint)
	{
		m_lastReloadText.clear();
	}
	if (showReloadHint != m_reloadHintVisible)
	{
		m_reloadHintVisible = showReloadHint;
		if (UI::Element hint = doc.Get("ReloadHint"); hint.Valid())
			hint.SetVisible(m_reloadHintVisible);
	}

	// ---- Boss 血条：BossFight 阶段且 Boss 存活时显示 ----
	bool showBossBar = false;
	int bossPercent = 0;
	std::string bossName;
	for (Entity boss : world.getEntitiesWith<TagDemoBoss, Health>())
	{
		const auto* flow = world.getSystem<DemoFlowSystem>();
		const auto* bossHealth = boss.tryGetComponent<Health>();
		if (!flow || !bossHealth || !bossHealth->isAlive() || bossHealth->maxHealth <= 0)
			continue;
		if (flow->Stage() != DemoStage::BossFight)
			continue;
		showBossBar = true;
		bossPercent = std::clamp(bossHealth->currentHealth * 100 / bossHealth->maxHealth, 0, 100);
		const auto* ai = boss.tryGetComponent<EnemyAI>();
		const bool phaseTwo = ai && ai->isBoss && ai->phase >= 2;
		bossName = phaseTwo ? "重装守卫 · 阶段 2" : "重装守卫 · 阶段 1";
		break;
	}
	if (auto* flow = world.getSystem<DemoFlowSystem>(); flow && flow->Stage() == DemoStage::Lockdown)
	{
		Entity boss = flow->Encounter().Boss();
		if (boss && boss.isValid())
		{
			const auto& health = boss.getComponent<Health>();
			showBossBar = health.isAlive();
			bossPercent = static_cast<int>(std::ceil(health.getHealthPercentage() * 100.f));
			bossName = "LD-09 封锁者 · 阶段 " + std::to_string(flow->Encounter().Phase());
		}
	}
	if (showBossBar && bossPercent != m_lastBossBarPercent)
	{
		m_lastBossBarPercent = bossPercent;
		if (UI::Element bar = doc.Get("BossBar"); bar.Valid())
			bar.SetValue(static_cast<float>(m_lastBossBarPercent));
	}
	if (showBossBar && bossName != m_lastBossName)
	{
		m_lastBossName = bossName;
		if (UI::Element nameText = doc.Get("BossName"); nameText.Valid())
			nameText.SetText(m_lastBossName);
	}
	if (showBossBar != m_bossBarVisible)
	{
		m_bossBarVisible = showBossBar;
		if (UI::Element bossBarRoot = doc.Get("BossBarRoot"); bossBarRoot.Valid())
			bossBarRoot.SetVisible(m_bossBarVisible);
	}

	// ---- 命中标记 / 受击红屏计时 ----
	// postUpdate 的 deltaTime 单位是毫秒；计时按秒记。
	const float dt = std::max(0.0f, deltaTime) * 0.001f;
	if (m_hitMarkerRemaining > 0.0f)
		m_hitMarkerRemaining = std::max(0.0f, m_hitMarkerRemaining - dt);
	if (m_damageFlashRemaining > 0.0f)
		m_damageFlashRemaining = std::max(0.0f, m_damageFlashRemaining - dt);

	const bool damageFlashVisible = m_damageFlashRemaining > 0.0f;
	if (damageFlashVisible != m_damageFlashVisible)
	{
		m_damageFlashVisible = damageFlashVisible;
		if (UI::Element overlay = doc.Get("DamageOverlay"); overlay.Valid())
			overlay.SetVisible(m_damageFlashVisible);
	}

	// 腰射十字和机瞄圆点共用屏幕中心，切换时保留独立的命中标记。
	const bool crosshairVisible = aimProgress < 0.5f;
	if (firstUpdate || crosshairVisible != m_crosshairVisible)
	{
		m_crosshairVisible = crosshairVisible;
		static const char* const kCrosshairNodes[] = {
			"CrosshairTopOutline", "CrosshairBottomOutline", "CrosshairLeftOutline", "CrosshairRightOutline",
			"CrosshairDotOutline", "CrosshairTop", "CrosshairBottom", "CrosshairLeft", "CrosshairRight", "CrosshairDot"
		};
		for (const char* name : kCrosshairNodes)
		{
			if (UI::Element node = doc.Get(name); node.Valid())
				node.SetVisible(crosshairVisible);
		}
		static const char* const kAdsNodes[] = { "AdsDotOutline", "AdsDot" };
		for (const char* name : kAdsNodes)
		{
			if (UI::Element node = doc.Get(name); node.Valid())
				node.SetVisible(!crosshairVisible);
		}
	}

	const bool hitMarkerVisible = m_hitMarkerRemaining > 0.0f;
	if (hitMarkerVisible != m_hitMarkerVisible)
	{
		m_hitMarkerVisible = hitMarkerVisible;
		if (UI::Element hitMarker = doc.Get("HitMarker"); hitMarker.Valid())
		{
			if (hitMarkerVisible)
				hitMarker.SetText("×");
			hitMarker.SetVisible(hitMarkerVisible);
		}
	}

	// ---- 任务目标指引点 + 距离（HUD 橙色圆点，视野外贴屏幕边缘）----
	bool showObjective = false;
	float objectiveX = 0.0f;
	float objectiveZ = 0.0f;
	const auto* flowSystem = world.getSystem<DemoFlowSystem>();
	if (flowSystem && !GetUiRouter().InCutscene())
	{
		const DemoStage stage = flowSystem->Stage();
		if (stage != DemoStage::Victory && stage != DemoStage::Defeat)
		{
			const auto flows = world.getEntitiesWith<DemoFlow>();
			const auto* config = flows.empty() ? nullptr : world.tryGetComponent<DemoFlow>(*flows.begin());
			if (config)
			{
				if (stage == DemoStage::Intro || stage == DemoStage::StreetA)
				{
					objectiveX = config->streetAX;
					objectiveZ = config->streetAZ;
					showObjective = true;
				}
				else if (stage == DemoStage::StreetB)
				{
					objectiveX = config->streetBX;
					objectiveZ = config->streetBZ;
					showObjective = true;
				}
				else if (stage == DemoStage::BossIntro || stage == DemoStage::BossFight)
				{
					// BossIntro / BossFight：实时指向 Boss 所在位置
					for (Entity boss : world.getEntitiesWith<TagDemoBoss>())
					{
						glm::vec3 bossPos, bossScale;
						glm::quat bossRot;
						if (world.GetWorldTransformNow(boss, bossPos, bossRot, bossScale))
						{
							objectiveX = bossPos.x;
							objectiveZ = bossPos.z;
							showObjective = true;
							break;
						}
					}
				}
				else
				{
					// Extraction / Evacuation：实时指向撤离直升机位置
					const Entity body = stage == DemoStage::Lockdown ? flowSystem->Encounter().Boss() : HelicopterQuery::FindBody(world);
					if (body && body.hasComponent<Transform>())
					{
						glm::vec3 bodyPos, bodyScale;
						glm::quat bodyRot;
						if (world.GetWorldTransformNow(body, bodyPos, bodyRot, bodyScale))
						{
							objectiveX = bodyPos.x;
							objectiveZ = bodyPos.z;
							showObjective = true;
						}
					}
				}
			}
		}
	}

	float markerX = 484.0f;
	float markerY = 484.0f;
	std::string distanceText;
	if (showObjective)
	{
		glm::vec3 playerPos(0.0f), playerScale(1.0f);
		glm::quat playerRot;
		if (player && world.GetWorldTransformNow(player, playerPos, playerRot, playerScale))
		{
			const float dist = std::hypot(objectiveX - playerPos.x, objectiveZ - playerPos.z);
			char buffer[32] = {};
			std::snprintf(buffer, sizeof(buffer), "%.0f m", dist);
			distanceText = buffer;
		}

		const Entity camera = world.GetMainCameraEntity();
		if (camera && camera.isValid() && camera.hasComponent<CameraComponent>() && camera.hasComponent<Transform>())
		{
			const glm::mat4 cameraWorld = world.GetWorldMatrixNow(camera);
			const glm::vec3 camPos(cameraWorld[3]);
			const glm::vec3 camFront = glm::normalize(glm::mat3(cameraWorld) * glm::vec3(0.0f, 0.0f, 1.0f));
			const auto& camComp = camera.getComponent<CameraComponent>();
			const CameraFrontData frontData(camFront, camComp.worldUp);
			const glm::mat4 view = CameraHelper::GetViewMatrix(camPos, frontData.cameraFront, frontData.cameraUp);

			const glm::vec4 camSpace = view * glm::vec4(objectiveX, 1.2f, objectiveZ, 1.0f);
			const float depth = -camSpace.z;
			const float tanHalfFov = std::tan(glm::radians(std::clamp(camComp.fov, 30.0f, 140.0f) * 0.5f));
			const UI::UiInstanceState* state = doc.State();
			const float aspect = std::clamp(state ? state->viewportAspect : 16.0f / 9.0f, 0.5f, 3.0f);

			float ndcX = 0.0f;
			float ndcY = 0.0f;
			const bool inFront = depth > 0.15f;
			if (inFront)
			{
				ndcX = camSpace.x / (depth * tanHalfFov * aspect);
				ndcY = camSpace.y / (depth * tanHalfFov);
			}
			else
			{
				ndcX = camSpace.x;
				ndcY = camSpace.y;
				const float len = std::hypot(ndcX, ndcY);
				if (len > 1e-3f) { ndcX /= len; ndcY /= len; }
				else { ndcX = 0.0f; ndcY = -1.0f; }
			}
			// 视野外或靠近边缘时贴到屏幕边界，始终指向目标方位
			if (!inFront || std::abs(ndcX) > 0.92f || std::abs(ndcY) > 0.92f)
			{
				const float m = std::max(std::abs(ndcX), std::abs(ndcY));
				if (m > 1e-3f)
				{
					ndcX = ndcX / m * 0.90f;
					ndcY = ndcY / m * 0.90f;
				}
			}
			// 圆点 32x32，外圈 40x40（相对 markerX/Y 偏移 -4），留出边距保证外圈完整在画布内
			markerX = std::clamp(500.0f + ndcX * 500.0f, 32.0f, 960.0f);
			markerY = std::clamp(500.0f - ndcY * 500.0f, 32.0f, 960.0f);
		}
	}

	if (showObjective != m_objectiveVisible)
	{
		m_objectiveVisible = showObjective;
		if (UI::Element ring = doc.Get("ObjectiveMarkerRing"); ring.Valid())
			ring.SetVisible(showObjective);
		if (UI::Element marker = doc.Get("ObjectiveMarker"); marker.Valid())
			marker.SetVisible(showObjective);
		if (UI::Element distance = doc.Get("ObjectiveDistance"); distance.Valid())
			distance.SetVisible(showObjective);
	}
	if (showObjective)
	{
		if (UI::Element ring = doc.Get("ObjectiveMarkerRing"); ring.Valid())
			ring.SetRect(markerX - 4.0f, markerY - 4.0f, 40.0f, 40.0f);
		if (UI::Element marker = doc.Get("ObjectiveMarker"); marker.Valid())
			marker.SetRect(markerX, markerY, 32.0f, 32.0f);
		if (UI::Element distance = doc.Get("ObjectiveDistance"); distance.Valid())
		{
			// 距离文字：以「文字实际中心」定位，容器只负责把居中文本放到该点。
			// 圆点靠左右/下边时把文字翻到内侧并紧贴圆点（间隙 kGap），
			// 不再按 132 宽容器翻边（旧逻辑会因文本在容器内居中而离圆点很远）。
			constexpr float kSpace = 1000.0f;
			constexpr float kMargin = 12.0f;
			constexpr float kDistW = 132.0f; // 与 hud.ui 中 ObjectiveDistance.rect.w 一致
			constexpr float kDistH = 30.0f;  // 与 hud.ui 中 ObjectiveDistance.rect.h 一致
			constexpr float kGap = 8.0f;     // 文字与圆点外圈之间保持的间隙

			const float textWidth = std::max(1.0f, EstimateDistanceTextWidth(distanceText));
			const float markerCenterX = markerX + 16.0f;
			const float ringLeft = markerX - 4.0f;
			const float ringRight = markerX + 36.0f;
			const float ringTop = markerY - 4.0f;
			const float ringBottom = markerY + 36.0f;

			// 水平：默认与圆点同轴居中；贴右/贴左放不下时翻到圆点内侧并紧贴。
			float textCenterX = markerCenterX;
			if (markerCenterX + textWidth * 0.5f > kSpace - kMargin)
				textCenterX = ringLeft - kGap - textWidth * 0.5f;
			else if (markerCenterX - textWidth * 0.5f < kMargin)
				textCenterX = ringRight + kGap + textWidth * 0.5f;
			textCenterX = std::clamp(textCenterX, kMargin + textWidth * 0.5f, kSpace - kMargin - textWidth * 0.5f);

			// 垂直：优先在圆点下方，贴下边翻到上方。
			float textCenterY = ringBottom + kGap + kDistH * 0.5f;
			if (textCenterY + kDistH * 0.5f > kSpace - kMargin)
				textCenterY = ringTop - kGap - kDistH * 0.5f;
			textCenterY = std::clamp(textCenterY, kMargin + kDistH * 0.5f, kSpace - kMargin - kDistH * 0.5f);

			// 容器中心对齐文字中心；可见文字已被上面的 clamp 限制在屏内，
			// 容器超出屏幕的部分不产生可见内容（UI 无父节点裁剪）。
			distance.SetRect(textCenterX - kDistW * 0.5f, textCenterY - kDistH * 0.5f, kDistW, kDistH);
			if (distanceText != m_lastObjectiveDistance)
			{
				m_lastObjectiveDistance = distanceText;
				distance.SetText(m_lastObjectiveDistance);
			}
		}
	}
}
