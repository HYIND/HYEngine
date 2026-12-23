#pragma once

#include "ECSCore/IComponent.h"
#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"

// A scene entity with Transform and a static Physics body.
struct DemoGate : public IComponent
{
    // 2 opens at StreetB, 4 opens at BossFight.
    int opensAtStage = 2;
    float openX = 0.0f;
    float openY = 4.0f;
    float openZ = 0.0f;
    float seconds = 1.0f;

    bool initialized = false;
    float progress = 0.0f;
    glm::vec3 closedPosition{ 0.0f };
    glm::quat rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec3 scale{ 1.0f };
};

HY_DECLARE_ECS_TYPE(DemoGate, "gameplay.demo_gate");
