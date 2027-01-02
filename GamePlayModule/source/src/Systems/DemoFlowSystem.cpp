#include "Systems/DemoFlowSystem.h"
#include "Components/DemoFlow.h"
#include "Components/DemoGate.h"
#include "Components/Helicopter.h"
#include "Components/Physics.h"
#include "Components/Transform.h"
#include "Components/Health.h"
#include "GamePlayEventDef.h"
#include "GamePlayTags.h"
#include "ECSCore/World.h"
#include "Systems/HelicopterSystem.h"
#include "UI/UiDom.h"
#include "UiRouter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <iostream>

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
        case DemoStage::Approach: return "前往停机坪 · 接应正在进场";
        case DemoStage::Lockdown: return "封锁者";
        case DemoStage::Landing: return "防空解除 · 等待直升机降落";
        case DemoStage::Extraction: return "撤离 · 前往停机坪登机";
        case DemoStage::Evacuation: return "撤离 · 登机起飞中";
        case DemoStage::Victory: return "任务完成";
        case DemoStage::Defeat: return "行动失败";
        }
        return "";
    }

    // 撤离直升机配置（场景里没有直升机 / 未挂组件时返回 nullptr）。
    const Helicopter* FindHelicopterConfig(World& world)
    {
        const Entity body = HelicopterQuery::FindBody(world);
        return body ? world.tryGetComponent<Helicopter>(body) : nullptr;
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
    if (event.entity.hasComponent<TagEnemy>() || event.entity == m_encounter.Boss())
        ++m_kills;
    if (event.entity.hasComponent<TagDemoBoss>())
    {
        const EntityID id = event.entity.getId();
        m_bossEntities.insert(id);
        m_defeatedBosses.insert(id);
    }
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

    m_encounter.CollectFinished();
    if (config->lockdown && !config->useExitForVictory && !m_padReady)
    {
        const Entity body = HelicopterQuery::FindBody(world);
        if (body && world.GetWorldTransformNow(body, m_pad, m_bodyRotation, m_bodyScale))
        {
            m_padReady = true;
            // Resolve model, clips and renderer dependencies before the first playable frame.
            m_encounter.Preload();
            world.SetWorldTransform(body, m_pad + glm::vec3(0, 180, 0), m_bodyRotation, m_bodyScale);
        }
    }

    // The opening camera move is opt-in per scene. Other scenes keep the regular Intro timer.
    if (m_stage == DemoStage::Intro && !config->playOpeningIntro)
        m_openingComplete = true;

    // Remember objective state while the boss exists. Dead bodies are removed after
    // their corpse lifetime, so querying only live scene entities loses completion.
    for (Entity boss : world.getEntitiesWith<TagDemoBoss, Health>())
    {
        const EntityID id = boss.getId();
        m_bossEntities.insert(id);
        const auto* health = world.tryGetComponent<Health>(boss);
        if (health && !health->isAlive())
            m_defeatedBosses.insert(id);
    }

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
        {
            if (m_stage == DemoStage::Lockdown) m_encounter.Cancel();
            Enter(DemoStage::Defeat);
        }
    }

    const float frameSeconds = std::max(0.0f, deltaMilliseconds) * 0.001f;
    if (m_stage != DemoStage::Intro || m_openingComplete)
        m_elapsed += frameSeconds;
    // 撤离过场（Evacuation）时间不计入结算用时
    if (m_stage != DemoStage::Evacuation && (m_stage != DemoStage::Intro || m_openingComplete))
        m_totalSeconds += frameSeconds;
    if (player)
    {
        const float radius = std::max(0.01f, config->radius);
        switch (m_stage)
        {
        case DemoStage::Intro:
            if (m_openingComplete && m_elapsed >= std::max(0.0f, config->introSeconds)) Enter(DemoStage::StreetA);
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
                // A boss killed before reaching this stage still completes the objective,
                // even if its corpse has already been destroyed.
                bool allDefeated = !m_bossEntities.empty();
                for (EntityID id : m_bossEntities)
                    if (!m_defeatedBosses.contains(id)) allDefeated = false;
                // 有撤离直升机 → 先走到停机坪（Extraction）再起飞撤离；没有则保持旧流程直接结算。
                if (allDefeated)
                    Enter(!FindHelicopterConfig(world) ? DemoStage::Victory :
                        m_padReady ? DemoStage::Approach : DemoStage::Extraction);
            }
            break;
        case DemoStage::Approach:
            if (AtCheckpoint(world, player, m_pad.x, m_pad.z, 16.f))
            {
                if (m_encounter.Start(world, player, m_pad)) Enter(DemoStage::Lockdown);
                else
                {
                    std::cerr << "LD09 model or animation missing, continuing extraction\n";
                    Enter(DemoStage::Landing);
                }
            }
            break;
        case DemoStage::Lockdown:
            if (m_encounter.Update(std::min(frameSeconds, .1f))) Enter(DemoStage::Landing);
            break;
        case DemoStage::Landing:
        {
            const Entity body = HelicopterQuery::FindBody(world);
            if (!body) { Enter(DemoStage::Victory); break; }
            const float t = HelicopterMotion::Smooth01((m_elapsed - 2.f) / 6.f);
            const float height = 180.f * (1-t) * (1-t);
            world.SetWorldTransform(body, m_pad + glm::vec3(0,height,0), m_bodyRotation, m_bodyScale);
            if (t >= 1.f) Enter(DemoStage::Extraction);
            break;
        }
        case DemoStage::Extraction:
        {
            const Entity body = HelicopterQuery::FindBody(world);
            const auto* helicopter = body ? world.tryGetComponent<Helicopter>(body) : nullptr;
            if (!body || !helicopter)
            {
                Enter(DemoStage::Victory);
                break;
            }
            glm::vec3 bodyPosition, bodyScale;
            glm::quat bodyRotation;
            if (world.GetWorldTransformNow(body, bodyPosition, bodyRotation, bodyScale))
            {
                const float trigger = std::max(0.1f, helicopter->triggerRadius);
                if (AtCheckpoint(world, player, bodyPosition.x, bodyPosition.z, trigger))
                    Enter(DemoStage::Evacuation);
            }
            break;
        }
        case DemoStage::Evacuation:
        {
            const auto* helicopter = FindHelicopterConfig(world);
            const float duration = std::max(0.5f, helicopter ? helicopter->evacuationSeconds : 16.4f);
            if (m_elapsed >= duration) Enter(DemoStage::Victory);
            break;
        }
        default: break;
        }
    }

    UpdateGates(world, m_stage, std::max(0.0f, deltaMilliseconds) * 0.001f);
    const std::string hint = m_stage == DemoStage::Lockdown ? m_encounter.Hint() : StageHint(m_stage);
    if (m_lastHint != hint)
    {
        UI::Doc hud = UI::FindDoc(world, "Hud");
        if (hud.Valid())
        {
            UI::Element text = hud.Get("FlowHint");
            if (text.Valid())
            {
                text.SetText(hint.c_str());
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
