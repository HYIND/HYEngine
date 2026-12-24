#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"

#include <glm/glm.hpp>

// 过场镜头（Demo M5）：目前只做 Boss 登场的短镜头（DemoStage::BossIntro）。
// - 进入 BossIntro 时临时创建一台过场相机并切为主相机，镜头从广场侧前方缓慢推近 Boss；
// - 期间通过 UiRouter 的过场模式冻结玩法输入并隐藏 HUD，EnemyAISystem 通过 InCutscene() 停止决策；
// - 阶段离开 BossIntro（进入 BossFight）后销毁过场相机并切回原主相机。
// 镜头路径/注视点先以 C++ 数据写死在模块里，后续如需多段过场再扩成镜头表。
class CutsceneSystem : public System
{
public:
	void update(float deltaMilliseconds) override;

private:
	void BeginBossIntro(World& world, float durationSeconds);
	void End(World& world);

	bool m_active = false;
	float m_elapsed = 0.0f;
	float m_duration = 2.0f;
	Entity m_camera;
	Entity m_previousCamera;
	glm::vec3 m_startPosition{ 0.0f };
	glm::vec3 m_endPosition{ 0.0f };
	glm::vec3 m_lookAt{ 0.0f };
};

HY_DECLARE_ECS_TYPE(CutsceneSystem, "hy.gameplay.system.Cutscene");
