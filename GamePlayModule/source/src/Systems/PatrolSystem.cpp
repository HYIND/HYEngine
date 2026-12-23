#include "Systems/PatrolSystem.h"
#include "Components/PatrolAgent.h"
#include "Components/Health.h"
#include "Components/Movement.h"
#include "Components/Physics.h"
#include "ECSCore/World.h"
#include "Systems/PhysicsSystem.h"
#include "Components/CharacterState.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace
{
    bool Blocked(PhysicsSystem* physics, Entity self, const glm::vec3& origin,
        const glm::vec3& direction, float distance)
    {
        if (!physics) return false;
        for (const auto& hit : physics->raycastAll(origin, origin + direction * distance))
        {
            if (hit.hitEntity && hit.hitEntity == self) continue;
            if (hit.hit) return true;
        }
        return false;
    }

    void SetWalking(PatrolAgent& patrol, bool walking)
    {
        patrol.walking = walking;
    }
}

void PatrolSystem::update(float deltaMilliseconds)
{
    const float dt = std::max(0.0f, deltaMilliseconds) * 0.001f;
    World& world = getWorld();
    auto* physicsSystem = world.getSystem<PhysicsSystem>();
    for (Entity entity : world.getEntitiesWith<PatrolAgent, Movement, Physics, Transform>())
    {
        auto& patrol = world.getComponent<PatrolAgent>(entity);
        auto& movement = world.getComponent<Movement>(entity);
        auto& physics = world.getComponent<Physics>(entity);
        movement.setCurrentMoveDirection(glm::vec3(0.0f));
        movement.SetCurrentJump(false);

        const auto* health = world.tryGetComponent<Health>(entity);
        if (health && !health->isAlive())
        {
            // Leave the death animation under the health/death system's control.
            patrol.walking = false;
            continue;
        }
        const auto* state = world.tryGetComponent<CharacterState>(entity);
        if (state && state->hitRemaining > 0.0f)
        {
            SetWalking(patrol, false);
            continue;
        }
        if (!patrol.enabled || !physics.isCharacter || patrol.speed <= 0.0f)
        {
            SetWalking(patrol, false);
            continue;
        }

        glm::vec3 position, scale;
        glm::quat rotation;
        if (!world.GetWorldTransformNow(entity, position, rotation, scale)) continue;
        if (!patrol.initialized)
        {
            patrol.initialized = true;
            patrol.start = position;
            patrol.towardEnd = true;
            patrol.waitRemaining = 0.0f;
            patrol.blockedSeconds = 0.0f;
        }

        if (patrol.waitRemaining > 0.0f)
        {
            patrol.waitRemaining = std::max(0.0f, patrol.waitRemaining - dt);
            SetWalking(patrol, false);
            continue;
        }

        glm::vec3 target = patrol.start;
        if (patrol.towardEnd) target += glm::vec3(patrol.offsetX, 0.0f, patrol.offsetZ);
        glm::vec3 direction = target - position;
        direction.y = 0.0f;
        const float distance = glm::length(direction);
        if (distance < 0.25f)
        {
            patrol.towardEnd = !patrol.towardEnd;
            patrol.waitRemaining = std::max(0.1f, patrol.waitSeconds);
            patrol.blockedSeconds = 0.0f;
            SetWalking(patrol, false);
            continue;
        }
        direction /= distance;

        const float probe = std::max(0.1f, patrol.probeDistance);
        if (Blocked(physicsSystem, entity, position, direction, probe))
        {
            const glm::vec3 side(-direction.z, 0.0f, direction.x);
            const glm::vec3 left = glm::normalize(direction + side);
            const glm::vec3 right = glm::normalize(direction - side);
            if (!Blocked(physicsSystem, entity, position, left, probe)) direction = left;
            else if (!Blocked(physicsSystem, entity, position, right, probe)) direction = right;
            else
            {
                patrol.blockedSeconds += dt;
                if (patrol.blockedSeconds >= 1.5f)
                {
                    patrol.towardEnd = !patrol.towardEnd;
                    patrol.waitRemaining = std::max(0.1f, patrol.waitSeconds);
                    patrol.blockedSeconds = 0.0f;
                }
                SetWalking(patrol, false);
                continue;
            }
        }
        patrol.blockedSeconds = 0.0f;

        const float yaw = std::atan2(direction.x, direction.z);
        const glm::quat desired = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
        const float cosine = std::clamp(std::abs(glm::dot(glm::normalize(rotation), desired)), 0.0f, 1.0f);
        const float angle = 2.0f * std::acos(cosine);
        const float turn = std::max(0.0f, patrol.turnRadiansPerSecond) * dt;
        const float blend = angle > 0.0001f ? std::min(1.0f, turn / angle) : 1.0f;
        const glm::quat facing = glm::normalize(glm::slerp(rotation, desired, blend));
        world.SetWorldTransform(entity, position, facing, scale);
        physics.walkSpeed = std::min(patrol.speed, distance / std::max(dt, 0.0001f));
        // Physics applies world rotation to the local movement direction.
        movement.setCurrentMoveDirection(glm::inverse(facing) * direction);
        SetWalking(patrol, true);
    }
}
