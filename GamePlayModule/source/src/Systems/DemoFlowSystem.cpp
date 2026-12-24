#include "Systems/DemoFlowSystem.h"
#include "Components/DemoFlow.h"
#include "Components/DemoGate.h"
#include "Components/Physics.h"
#include "Components/Transform.h"
#include "Components/Health.h"
#include "GamePlayEventDef.h"
#include "GamePlayTags.h"
#include "ECSCore/World.h"
#include "UI/UiDom.h"
#include "UiRouter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace
{
    constexpr const char* kResultGuid = "d6a6b850-9c59-4a18-a9ce-c356814f7281";

    bool AtCheckpoint(World& world, Entity player, float x, float z, float radius)
    {
        glm::vec3 position, scale;
        glm::quat rotation;
        if (!world.GetWorldTransformNow(player, position, rotation, scale))
            return false;
        const float dx = position.x - x;
        const float dz = position.z - z;
        return dx * dx + dz * dz <= radius * radius;
    }

    void UpdateGates(World& world, DemoStage stage, float dt)
    {
        for (Entity entity : world.getEntitiesWith<DemoGate, Transform>())
        {
            auto& gate = world.getComponent<DemoGate>(entity);
            if (!gate.initialized)
            {
                if (!world.GetWorldTransformNow(entity, gate.closedPosition, gate.rotation, gate.scale)) continue;
                gate.initialized = true;
            }
            const bool open = stage != DemoStage::Defeat
                && static_cast<int>(stage) >= std::clamp(gate.opensAtStage, 0, 4);
            const float target = open ? 1.0f : 0.0f;
            const float step = dt / std::max(0.05f, gate.seconds);
            const float previous = gate.progress;
            gate.progress = open ? std::min(target, gate.progress + step) : std::max(target, gate.progress - step);
            if (gate.progress == previous) continue;
            const float t = gate.progress * gate.progress * (3.0f - 2.0f * gate.progress);
            const glm::vec3 offset(gate.openX, gate.openY, gate.openZ);
            world.SetWorldTransform(entity, gate.closedPosition + offset * t, gate.rotation, gate.scale);
            if (auto* physics = world.tryGetComponent<Physics>(entity))
                physics->forceSyncTransform = true;
        }
    }

    const char* StageHint(DemoStage stage)
    {
        switch (stage)
        {
        case DemoStage::Intro: return "夜间行动 · 准备进入街区";
        case DemoStage::StreetA: return "街区 A · 前往第一个路口";
        case DemoStage::StreetB: return "街区 B · 继续前往广场";
        case DemoStage::BossIntro: return "广场 · 准备迎战重装守卫";
        case DemoStage::BossFight: return "广场 · 击败重装守卫";
        case DemoStage::Victory: return "任务完成";
        case DemoStage::Defeat: return "行动失败";
        }
        return "";
    }
}

void DemoFlowSystem::onAttach(World& world)
{
    m_world->Subscribe<DemoFlowSystem, EntityDeathEvent>(
        [this](const EntityDeathEvent& event) { onDeath(event); });
}

void DemoFlowSystem::onDeath(const EntityDeathEvent& event)
{
    if (!event.entity || !event.entity.isValid())
        return;
    // 击杀统计只算敌人（Boss 同样是 TagEnemy）
    if (event.entity.hasComponent<TagEnemy>())
        ++m_kills;
}

void DemoFlowSystem::Enter(DemoStage stage)
{
    m_stage = stage;
    m_elapsed = 0.0f;
}

void DemoFlowSystem::update(float deltaMilliseconds)
{
    World& world = getWorld();
    const auto flows = world.getEntitiesWith<DemoFlow>();
    if (flows.empty())
        return;
    const auto* config = world.tryGetComponent<DemoFlow>(*flows.begin());
    if (!config)
        return;

    // Preload the result view while the world is running so it can be displayed when paused.
    if (!m_started)
    {
        m_started = true;
        UI::CreateView(world, kResultGuid, "DemoResult", 100);
    }

    Entity player;
    for (Entity entity : world.getEntitiesWith<TagPlayer, Health>())
    {
        player = entity;
        break;
    }

    if (player && m_stage != DemoStage::Victory && m_stage != DemoStage::Defeat)
    {
        const auto* health = world.tryGetComponent<Health>(player);
        if (health && !health->isAlive())
            Enter(DemoStage::Defeat);
    }

    m_elapsed += std::max(0.0f, deltaMilliseconds) * 0.001f;
    m_totalSeconds += std::max(0.0f, deltaMilliseconds) * 0.001f;
    if (player)
    {
        const float radius = std::max(0.01f, config->radius);
        switch (m_stage)
        {
        case DemoStage::Intro:
            if (m_elapsed >= std::max(0.0f, config->introSeconds)) Enter(DemoStage::StreetA);
            break;
        case DemoStage::StreetA:
            if (AtCheckpoint(world, player, config->streetAX, config->streetAZ, radius)) Enter(DemoStage::StreetB);
            break;
        case DemoStage::StreetB:
            if (AtCheckpoint(world, player, config->streetBX, config->streetBZ, radius)) Enter(DemoStage::BossIntro);
            break;
        case DemoStage::BossIntro:
            if (m_elapsed >= std::max(0.0f, config->bossIntroSeconds)) Enter(DemoStage::BossFight);
            break;
        case DemoStage::BossFight:
            if (config->useExitForVictory)
            {
                if (AtCheckpoint(world, player, config->exitX, config->exitZ, radius)) Enter(DemoStage::Victory);
            }
            else
            {
                // An absent objective must never count as a victory.
                const auto bosses = world.getEntitiesWith<TagDemoBoss, Health>();
                bool allDefeated = !bosses.empty();
                for (Entity boss : bosses)
                {
                    const auto* health = world.tryGetComponent<Health>(boss);
                    if (!health || health->isAlive()) allDefeated = false;
                }
                if (allDefeated) Enter(DemoStage::Victory);
            }
            break;
        default: break;
        }
    }

    UpdateGates(world, m_stage, std::max(0.0f, deltaMilliseconds) * 0.001f);
    const char* hint = StageHint(m_stage);
    if (m_lastHint != hint)
    {
        UI::Doc hud = UI::FindDoc(world, "Hud");
        if (hud.Valid())
        {
            UI::Element text = hud.Get("FlowHint");
            if (text.Valid())
            {
                text.SetText(hint);
                m_lastHint = hint;
            }
        }
    }

    const bool finished = m_stage == DemoStage::Victory || m_stage == DemoStage::Defeat;
    UI::Doc result = UI::FindDoc(world, "DemoResult");
    if (!result.Valid())
        return;
    UI::Element root = result.Get("Root");
    if (!root.Valid())
        return;
    if (!finished)
    {
        root.SetVisible(false);
        return;
    }
    if (!m_resultShown)
    {
        UI::Element title = result.Get("ResultTitle");
        if (title.Valid()) title.SetText(m_stage == DemoStage::Victory ? "任务完成" : "行动失败");
        UI::Element stats = result.Get("ResultStats");
        if (stats.Valid())
        {
            const int total = std::max(0, static_cast<int>(m_totalSeconds));
            char buffer[128] = {};
            std::snprintf(buffer, sizeof(buffer), "击杀 %d  ·  用时 %02d:%02d", m_kills, total / 60, total % 60);
            stats.SetText(buffer);
        }
        root.SetVisible(true);
        m_resultShown = true;
        GetUiRouter().ShowFlowResult(world);
    }
}
