#pragma once

#include "ECSCore/System.h"

struct HealthChangedEvent;
struct EntityDeathEvent;

class CharacterStateSystem : public System
{
public:
    void onAttach(World& world) override;
    void update(float deltaMilliseconds) override;

private:
    void OnHealthChanged(const HealthChangedEvent& event);
    void OnDeath(const EntityDeathEvent& event);
};

HY_DECLARE_ECS_TYPE(CharacterStateSystem, "hy.gameplay.system.CharacterState");
