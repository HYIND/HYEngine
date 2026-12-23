#pragma once

#include "ECSCore/System.h"
#include <string>

enum class DemoStage { Intro, StreetA, StreetB, BossIntro, BossFight, Victory, Defeat };

class DemoFlowSystem : public System
{
public:
    void update(float deltaMilliseconds) override;

private:
    void Enter(DemoStage stage);
    DemoStage m_stage = DemoStage::Intro;
    float m_elapsed = 0.0f;
    bool m_started = false;
    bool m_resultShown = false;
    std::string m_lastHint;
};

HY_DECLARE_ECS_TYPE(DemoFlowSystem, "hy.gameplay.system.DemoFlow");
