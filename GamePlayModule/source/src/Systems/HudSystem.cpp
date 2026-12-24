#include "stdafx.h"
#include "Systems/HudSystem.h"

#include "ECSCore/World.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"
#include "Components/DemoFlow.h"
#include "Systems/DemoFlowSystem.h"
#include "UI/UiDom.h"

#include <algorithm>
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
		return;

	m_hitMarkerRemaining = kHitMarkerDuration;
}

void HudSystem::postUpdate(float deltaTime)
{
	World& world = getWorld();

	UI::Doc doc = UI::FindDoc(world, "Hud");
	if (!doc.Valid())
		return;

	if (!m_initialized)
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

	const auto* owner = player ? player.tryGetComponent<WeaponOwner>() : nullptr;
	if (owner)
	{
		Entity weapon = owner->getCurrentWeapon();
		if (weapon && weapon.isValid())
		{
			const auto* basic = weapon.tryGetComponent<WeaponBasic>();
			const auto* state = weapon.tryGetComponent<WeaponState>();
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
}
