#include "Systems/CharacterStateSystem.h"
#include "Components/CharacterState.h"
#include "Components/Health.h"
#include "Components/Movement.h"
#include "ECSCore/World.h"
#include "GamePlayEventDef.h"
#include "Helper/AnimatorEventHelper.h"
#include "Render/Components/SkeletonAnimatorGroup.h"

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

    bool HasClip(SkeletonAnimatorGroup& group, const char* name)
    {
        const auto data = group.GetAnimatorData(name);
        return data && data->animator;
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
        auto* group = entity.tryGetComponent<SkeletonAnimatorGroup>();
        if (!group) return;

        const char* clip = ClipFor(state.state);
        if (state.state == CharacterMotionState::Dead)
        {
            // 死亡后锁住倒地姿态：不再回 Idle，也不回 Default 第 0 帧（站立），
            // 由 AnimationSystem 在 Death 播完后停在最后一帧。
            group->holdLastFrame = true;
            group->idleAnimator.clear();
            group->defaultAnimator.clear();
        }
        // 有 Shoot 动画资源时，开火后短暂覆盖移动/待机动画（一次性，播完自然回 Idle）
        if (state.shootRemaining > 0.0f && state.state != CharacterMotionState::Dead
            && state.state != CharacterMotionState::Hit && HasClip(*group, "Shoot"))
            clip = "Shoot";

        if (!HasClip(*group, clip))
        {
            if (state.state == CharacterMotionState::Dead)
            {
                // 缺少 Death clip：停住骨骼动画并程序化倒地（资源补齐后自动走上面的 Death 分支）
                if (!state.fallbackToppled)
                {
                    state.fallbackToppled = true;
                    for (auto& [name, data] : group->animatorDatas)
                        if (data) data->enable = false;
                    group->idleAnimator.clear();
                    if (group->defaultAnimator == "Idle") group->defaultAnimator.clear();
                    AnimatorEventHelper::ResetAnimatorGroup(entity);
                    state.appliedClip.clear();
                    Topple(entity);
                }
                return;
            }
            // Missing locomotion or hit clips can use Idle. Never replay Idle on death.
            if (HasClip(*group, "Idle"))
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
            const std::string clipName(clip);
            const bool oneShot = clipName == "Hit" || clipName == "Death" || clipName == "Shoot";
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
