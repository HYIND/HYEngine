#pragma once

#include "ECSCore/IComponent.h"
#include <string>

enum class CharacterMotionState { Idle, Walk, Hit, Dead };

struct CharacterState : public IComponent
{
    float hitSeconds = 0.35f;

    // Runtime state is not serialized.
    CharacterMotionState state = CharacterMotionState::Idle;
    float hitRemaining = 0.0f;
    float shootRemaining = 0.0f;      // >0 时优先播 Shoot clip（若存在），播完回到移动/待机
    int lastHealth = -1;
    bool restartHit = false;
    bool fallbackToppled = false;     // 缺少 Death 动画时已执行程序化倒地
    std::string appliedClip;
};

HY_DECLARE_ECS_TYPE(CharacterState, "gameplay.character_state");
