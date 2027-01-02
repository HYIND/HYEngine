#pragma once

#include "ECSCore/System.h"
#include "Systems/LockdownEncounter.h"
#include "ECSCore/Types.h"
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <unordered_set>

// Extraction：Boss 全灭后前往停机坪登机（场景里没有直升机时 BossFight 直接进 Victory）；
// Evacuation：已登机，旋翼加速 + 起飞前飞过场（时间由 Helicopter::evacuationSeconds 决定），结束后进入 Victory 结算。
enum class DemoStage { Intro, StreetA, StreetB, BossIntro, BossFight, Victory, Defeat, Extraction, Evacuation, Approach, Lockdown, Landing };

struct EntityDeathEvent;

class DemoFlowSystem : public System
{
public:
    void onAttach(World& world) override;
    void update(float deltaMilliseconds) override;
    DemoStage Stage() const { return m_stage; }
    LockdownEncounter& Encounter() { return m_encounter; }
    const LockdownEncounter& Encounter() const { return m_encounter; }
    bool OpeningComplete() const { return m_openingComplete; }
    void CompleteOpening() { m_openingComplete = true; m_elapsed = 0.0f; }

private:
    void Enter(DemoStage stage);
    void onDeath(const EntityDeathEvent& event);
    LockdownEncounter m_encounter;
    glm::vec3 m_pad{}, m_bodyScale{};
    glm::quat m_bodyRotation{};
    bool m_padReady = false;
    DemoStage m_stage = DemoStage::Intro;
    float m_elapsed = 0.0f;
    float m_totalSeconds = 0.0f;
    int m_kills = 0;
    // Boss corpses are destroyed after a short lifetime, so keep objective identity
    // and confirmed death state independently from the live ECS entity set.
    std::unordered_set<EntityID> m_bossEntities;
    std::unordered_set<EntityID> m_defeatedBosses;
    bool m_started = false;
    bool m_openingComplete = false;
    bool m_resultShown = false;
    std::string m_lastHint;
};

HY_DECLARE_ECS_TYPE(DemoFlowSystem, "hy.gameplay.system.DemoFlow");
