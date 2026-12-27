#pragma once

#include "ECSCore/IComponent.h"

// Marks a scene transform as the runtime player's camera spawn pose.
// Its world position and rotation are used directly for the initial camera view.
struct PlayerSpawnPoint : public IComponent {};

HY_DECLARE_ECS_TYPE(PlayerSpawnPoint, "gameplay.player_spawn_point");
