#pragma once

#include "ECSCore/IComponent.h"
#include "glm/glm.hpp"

// The second waypoint is an X/Z offset from the initial world position.
struct PatrolAgent : public IComponent
{
    float offsetX = 0.0f;
    float offsetZ = 3.0f;
    float speed = 1.6f;
    float waitSeconds = 1.0f;
    float turnRadiansPerSecond = 4.0f;
    float probeDistance = 0.9f;
    bool enabled = true;

    // Runtime state is not serialized.
    bool initialized = false;
    bool towardEnd = true;
    bool walking = false;
    glm::vec3 start{ 0.0f };
    float waitRemaining = 0.0f;
    float blockedSeconds = 0.0f;
};

HY_DECLARE_ECS_TYPE(PatrolAgent, "gameplay.patrol_agent");
