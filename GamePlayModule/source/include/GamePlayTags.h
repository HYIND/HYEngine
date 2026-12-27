#pragma once

#include "ECSCore/IComponent.h"

struct TagPlayer :public IComponent {};
struct TagCharacter :public IComponent {};

struct TagWeapon :public IComponent {};
struct TagEnemy :public IComponent {};

HY_DECLARE_ECS_TYPE(TagPlayer, "gameplay.tag_player");
HY_DECLARE_ECS_TYPE(TagCharacter, "gameplay.tag_character");
HY_DECLARE_ECS_TYPE(TagWeapon, "gameplay.tag_weapon");
HY_DECLARE_ECS_TYPE(TagEnemy, "gameplay.tag_enemy");
