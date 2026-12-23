#include "Systems/CharacterStateSystem.h"
#include "Components/CharacterState.h"
#include "Components/Health.h"
#include "Components/Movement.h"
#include "ECSCore/World.h"
#include "GamePlayEventDef.h"
#include "Helper/AnimatorEventHelper.h"
#include "Render/Components/SkeletonAnimatorGroup.h"

#include <algorithm>

namespace
{
    void StopMovement(Entity entity)
    {
        if (auto* movement = entity.tryGetComponent<Movement>())
        {
            movement->setCurrentMoveDirection(glm::vec3(0.0f));
            movement->SetCurrentJump(false);
        }
    }

    const char* ClipFor(CharacterMotionState state)
    {
        switch (state)
        {
        case CharacterMotionState::Idle: return "Idle";
        case CharacterMotionState::Walk: return "Walk";
        case CharacterMotionState::Hit: return "Hit";
        case CharacterMotionState::Dead: return "Death";
        }
        return "Idle";
    }

    bool HasClip(SkeletonAnimatorGroup& group, const char* name)
    {
        const auto data = group.GetAnimatorData(name);
        return data && data->animator;
    }

    void ApplyClip(Entity entity, CharacterState& state)
    {
        auto* group = entity.tryGetComponent<SkeletonAnimatorGroup>();
        if (!group) return;

        const char* clip = ClipFor(state.state);
        if (!HasClip(*group, clip))
        {
            // Missing locomotion or hit clips can use Idle. Never replay Idle on death.
            if (state.state != CharacterMotionState::Dead && HasClip(*group, "Idle"))
                clip = "Idle";
            else
            {
                if (!state.appliedClip.empty())
                {
                    AnimatorEventHelper::ResetAnimatorGroup(entity);
                    state.appliedClip.clear();
                }
                return;
            }
        }

        const bool restart = state.restartHit && state.state == CharacterMotionState::Hit
            && std::string(clip) == "Hit";
        if (state.appliedClip != clip || restart)
        {
            AnimatorEventHelper::ResetAnimatorGroup(entity);
            const bool oneShot = std::string(clip) == "Hit" || std::string(clip) == "Death";
            AnimatorEventHelper::PlayAnimator(entity, clip, oneShot ? 1 : 0);
            state.appliedClip = clip;
        }
    }
}

void CharacterStateSystem::onAttach(World& world)
{
    world.Subscribe<CharacterStateSystem, HealthChangedEvent>(
        [this](const HealthChangedEvent& event) { OnHealthChanged(event); });
    world.Subscribe<CharacterStateSystem, EntityDeathEvent>(
        [this](const EntityDeathEvent& event) { OnDeath(event); });
}

void CharacterStateSystem::OnHealthChanged(const HealthChangedEvent& event)
{
    if (!event.entity) return;
    auto* state = event.entity.tryGetComponent<CharacterState>();
    if (!state) return;
    const int previous = state->lastHealth >= 0 ? state->lastHealth : event.maxHealth;
    if (event.currentHealth > 0 && event.currentHealth < previous)
    {
        state->hitRemaining = std::max(0.0f, state->hitSeconds);
        state->restartHit = state->hitRemaining > 0.0f;
    }
    state->lastHealth = event.currentHealth;
}

void CharacterStateSystem::OnDeath(const EntityDeathEvent& event)
{
    if (!event.entity) return;
    auto* state = event.entity.tryGetComponent<CharacterState>();
    if (!state) return;
    state->state = CharacterMotionState::Dead;
    state->hitRemaining = 0.0f;
    state->restartHit = false;
    StopMovement(event.entity);
    ApplyClip(event.entity, *state);
}

void CharacterStateSystem::update(float deltaMilliseconds)
{
    const float dt = std::max(0.0f, deltaMilliseconds) * 0.001f;
    World& world = getWorld();
    for (Entity entity : world.getEntitiesWith<CharacterState, Health>())
    {
        auto& state = world.getComponent<CharacterState>(entity);
        const auto& health = world.getComponent<Health>(entity);
        state.lastHealth = health.currentHealth;

        if (!health.isAlive())
        {
            state.state = CharacterMotionState::Dead;
            state.hitRemaining = 0.0f;
            StopMovement(entity);
        }
        else if (state.hitRemaining > 0.0f)
        {
            state.state = CharacterMotionState::Hit;
            StopMovement(entity);
        }
        else
        {
            const auto* movement = world.tryGetComponent<Movement>(entity);
            const bool walking = movement && glm::dot(movement->currentMoveDirection,
                movement->currentMoveDirection) > 0.0001f;
            state.state = walking ? CharacterMotionState::Walk : CharacterMotionState::Idle;
        }

        ApplyClip(entity, state);
        state.restartHit = false;
        state.hitRemaining = std::max(0.0f, state.hitRemaining - dt);
    }
}
