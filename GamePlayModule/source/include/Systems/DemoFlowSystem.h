#pragma once

#include "ECSCore/System.h"
#include <string>

enum class DemoStage { Intro, StreetA, StreetB, BossIntro, BossFight, Victory, Defeat };

struct EntityDeathEvent;

class DemoFlowSystem : public System
{
public:
    void onAttach(World& world) override;
    void update(float deltaMilliseconds) override;
    DemoStage Stage() const { return m_stage; }

private:
    void Enter(DemoStage stage);
    void onDeath(const EntityDeathEvent& event);
    DemoStage m_stage = DemoStage::Intro;
    float m_elapsed = 0.0f;
    float m_totalSeconds = 0.0f;
    int m_kills = 0;
    bool m_started = false;
    bool m_resultShown = false;
    std::string m_lastHint;
};

HY_DECLARE_ECS_TYPE(DemoFlowSystem, "hy.gameplay.system.DemoFlow");
