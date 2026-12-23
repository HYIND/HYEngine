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
    int lastHealth = -1;
    bool restartHit = false;
    std::string appliedClip;
};

HY_DECLARE_ECS_TYPE(CharacterState, "gameplay.character_state");
