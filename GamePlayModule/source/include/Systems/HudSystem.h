#pragma once

#include "ECSCore/System.h"

#include <string>

struct WeaponShootEvent;

// HUD（Demo M2）：读取玩家 Health 与当前武器的 WeaponState，驱动 hud.ui 界面。
// 界面实体由 DemoBootstrapSystem 在关卡场景运行时创建（viewName = "Hud"）。
class HudSystem : public System
{
public:
	virtual void onAttach(World& world) override;
	virtual void postUpdate(float deltaTime) override;

private:
	void onWeaponShoot(const WeaponShootEvent& event);

	float m_hitMarkerRemaining = 0.0f;
	bool m_hitMarkerVisible = false;
	bool m_reloadHintVisible = false;
	bool m_initialized = false;

	std::string m_lastHealthText;
	std::string m_lastAmmoText;
	std::string m_lastReloadText;
	int m_lastHealthBarValue = -1;
};

HY_DECLARE_ECS_TYPE(HudSystem, "hy.gameplay.system.Hud");
