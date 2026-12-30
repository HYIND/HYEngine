#include "Systems/CharacterStateSystem.h"
#include "Components/CharacterState.h"
#include "Components/Health.h"
#include "Components/Movement.h"
#include "ECSCore/World.h"
#include "GamePlayEventDef.h"
 #include "Render/Components/AnimationController.h"

#include <algorithm>
#include <glm/gtc/quaternion.hpp>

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

    bool HasStateClip(const AnimationController& ctrl, const char* name)
    {
        if (!ctrl.graph) return false;
        const int32_t idx = ctrl.graph->FindStateIndex(name);
        if (idx < 0 || static_cast<std::size_t>(idx) >= ctrl.graph->states.size()) return false;
        return ctrl.GetClip(ctrl.graph->states[idx].clipGuid) != nullptr;
    }

    // 缺少 Death 动画时的程序化倒地：绕本地 X 轴向后倒下，抬高一点避免半截埋进地面。
    void Topple(Entity entity)
    {
        World* world = entity.getWorld();
        if (!world) return;
        glm::vec3 position, scale;
        glm::quat rotation;
        if (!world->GetWorldTransformNow(entity, position, rotation, scale))
            return;
        const glm::quat fallen = rotation * glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        position.y += 0.28f;
        world->SetWorldTransform(entity, position, fallen, scale);
    }

    void ApplyClip(Entity entity, CharacterState& state)
    {
        auto* ctrl = entity.tryGetComponent<AnimationController>();
        if (!ctrl) return;

        if (state.state == CharacterMotionState::Dead && !HasStateClip(*ctrl, "Death"))
        {
            if (!state.fallbackToppled)
            {
                state.fallbackToppled = true;
                ctrl->SetBool("IsMoving", false);
                ctrl->SetBool("IsDead", true);
                state.appliedClip.clear();
                Topple(entity);
            }
            return;
        }

        const char* clip = ClipFor(state.state);
        if (state.shootRemaining > 0.0f && state.state != CharacterMotionState::Dead
            && state.state != CharacterMotionState::Hit && HasStateClip(*ctrl, "Shoot"))
            clip = "Shoot";

        ctrl->SetBool("IsMoving", state.state == CharacterMotionState::Walk);
        ctrl->SetBool("IsDead", state.state == CharacterMotionState::Dead);

        const bool restart = state.restartHit && state.state == CharacterMotionState::Hit
            && std::string(clip) == "Hit";
        if (state.appliedClip != clip || restart)
        {
            if (std::string(clip) == "Hit")
                ctrl->SetTrigger("Hit");
            else if (std::string(clip) == "Shoot")
                ctrl->SetTrigger("Shoot");
            else if (std::string(clip) == "Death")
                ctrl->SetTrigger("Death");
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
        state.shootRemaining = std::max(0.0f, state.shootRemaining - dt);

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
