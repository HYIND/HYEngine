#include "stdafx.h"
#include "Systems/HudSystem.h"

#include "ECSCore/World.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"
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

	std::string FormatAmmo(int current, int reserve)
	{
		char buffer[64] = {};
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
				const std::string ammoText = FormatAmmo(state->currentAmmo, state->reserveAmmo);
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
				else if (state->currentAmmo <= 0 && state->reserveAmmo <= 0)
				{
					showReloadHint = true;
					reloadHintText = "弹药耗尽";
				}
				else if (state->currentAmmo <= 5 && state->reserveAmmo > 0)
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

	// ---- 命中标记计时 ----
	if (m_hitMarkerRemaining > 0.0f)
		m_hitMarkerRemaining = std::max(0.0f, m_hitMarkerRemaining - deltaTime);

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
