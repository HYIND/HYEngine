#pragma once

#include "ECSCore/System.h"

class PatrolSystem : public System
{
public:
    void update(float deltaMilliseconds) override;
};

HY_DECLARE_ECS_TYPE(PatrolSystem, "hy.gameplay.system.Patrol");
