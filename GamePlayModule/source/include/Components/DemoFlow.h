#pragma once

#include "ECSCore/IComponent.h"

// World-space X/Z checkpoints for the demo route.
struct DemoFlow : public IComponent
{
    float streetAX = 0.0f;
    float streetAZ = 0.0f;
    float streetBX = 0.0f;
    float streetBZ = 6.0f;
    float exitX = 0.0f;
    float exitZ = 12.0f;
    float radius = 2.0f;
    float introSeconds = 1.5f;
    float bossIntroSeconds = 2.0f;
    bool playOpeningIntro = false;
    bool lockdown = false;
    // Allows the placeholder route to be tested before a boss is placed.
    bool useExitForVictory = false;
};

struct TagDemoBoss : public IComponent {};

HY_DECLARE_ECS_TYPE(DemoFlow, "gameplay.demo_flow");
HY_DECLARE_ECS_TYPE(TagDemoBoss, "gameplay.tag_demo_boss");
