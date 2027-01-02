#include "Systems/LockdownEncounter.h"
#include "ECSCore/World.h"
#include "GamePlayEventDef.h"
#include "Helper/AssetHelper.h"
#include "Render/Components/AnimationController.h"
#include "Render/Components/SkeletonPose.h"
#include "Render/Components/RenderSkinnedModel.h"
#include "Render/Components/RenderStaticModel.h"
#include "Render/Systems/EffectSystem.h"
#include "Systems/PhysicsSystem.h"
#include <algorithm>
#include <iostream>

namespace
{
    using V = glm::vec3;
    constexpr V up(0, 1, 0);
    enum class Region { Armor, Core, Shield, Interrupt };
    struct Box
    {
        const char* bone;
        Region region;
        V center, size;
        glm::quat rotation;
    };
    const Box boxes[] = {
#include "LockdownBoxes.inl"
    };
    constexpr const char* clips[] = {
        "Idle","Walk","Turn","Drop","Landing","RailgunCharge","RailgunFire","MissileLaunch",
        "JumpStart","Airborne","JumpLand","Overheat","OverheatIdle","Recover","PulseCharge","Stagger","Death"
    };
    constexpr const char* exhaust[] = {"FX_Exhaust_FL","FX_Exhaust_FR","FX_Exhaust_BL","FX_Exhaust_BR"};

    void Stop(Entity entity)
    {
        if (entity && entity.isValid())
            if (auto* fx = entity.tryGetComponent<EffectComponent>()) fx->Stop();
    }

    float FlatDistance(V a, V b)
    {
        return glm::length(glm::vec2(a.x - b.x, a.z - b.z));
    }

    bool Intersect(const glm::mat4& matrix, V size, const WeaponShootEvent& shot, float& nearest, V& normal)
    {
        const auto inverse = glm::inverse(matrix);
        const V origin = inverse * glm::vec4(shot.origin, 1);
        const V dir = inverse * glm::vec4(shot.direction, 0);
        float nearT = 0, farT = nearest;
        V face = -dir;
        for (int i = 0; i < 3; ++i)
        {
            const float half = size[i] * .5f;
            if (std::abs(dir[i]) < 1e-7f)
            {
                if (std::abs(origin[i]) > half) return false;
                continue;
            }
            float a = (-half - origin[i]) / dir[i], b = (half - origin[i]) / dir[i];
            if (a > b) std::swap(a, b);
            if (a > nearT)
            {
                nearT = a;
                face = V(0);
                face[i] = dir[i] > 0 ? -1.f : 1.f;
            }
            farT = std::min(farT, b);
            if (nearT > farT) return false;
        }
        if (nearT >= nearest) return false;
        nearest = nearT;
        normal = glm::normalize(glm::transpose(glm::mat3(inverse)) * face);
        return true;
    }

    // Clip the visual and the shot against the same solid. The player can leave the locked line.
    V Trace(World& world, Entity player, V start, V end, bool& hit, bool ignorePlayer = false)
    {
        hit = false;
        if (auto* physics = world.getSystem<PhysicsSystem>())
            for (const auto& h : physics->raycastAll(start, end))
            {
                if (!h.hit || !h.hitEntity || (ignorePlayer && h.hitEntity == player)) continue;
                if (auto* p = h.hitEntity.tryGetComponent<Physics>(); p && p->isSensor) continue;
                hit = h.hitEntity == player;
                return h.hitPoint;
            }
        return end;
    }
}

void LockdownEncounter::Preload()
{
    if (attempted) return;
    attempted = true;
    const std::string base = "Asset\\Enemy\\Lockdown\\Model\\";
    const std::string suffix = "_LD09_Skinned.fbx.meta";
    model = AssetHelper::ResolveSkinnedModel((base + "SkinnedModel_1" + suffix).c_str());
    auto skeleton = AssetHelper::ResolveSkeleton((base + "Skeleton_1" + suffix).c_str());
    if (!model || !skeleton) return;

    AnimationController controller;
    controller.SetSkeleton(skeleton, {});
    auto graph = std::make_shared<AnimationGraph>();
    for (int i = 0; i < std::size(clips); ++i)
    {
        const auto path = base + "AnimationClip_" + std::to_string(i + 1) + suffix;
        auto clip = AssetHelper::ResolveAnimationClip(path.c_str());
        if (!clip) return;
        controller.SetClip(path, clip);
        const bool loop = i <= 2 || i == 12;
        graph->states.push_back({clips[i], path, 1.f, loop ? 0 : 1});
    }
    // The planted feet in Turn compensate 14 degrees per second of clip time.
    // Drive the clip by signed angular travel so a left pivot plays it backwards.
    graph->states[2].speed = 0;
    graph->defaultState = 3;
    graph->ResolveIndices();
    controller.SetGraph(graph, {});
    rocket = AssetHelper::ResolveStaticModel("Asset\\Enemy\\Lockdown\\Missile\\StaticModel_1_LD09_Missile.fbx.meta");
    wreck = AssetHelper::ResolveStaticModel("Asset\\Enemy\\Lockdown\\Debris\\StaticModel_1_LD09_Wreck.fbx.meta");
    prepared = std::make_shared<AnimationController>(std::move(controller));
    for (const char* name : {
        "Thruster", "LandingDust", "LandingDebris", "LandingShockwave", "Footstep",
        "OverheatSteam", "RailgunAim", "RailgunCharge", "RailgunFire", "RailgunImpact",
        "MissileLaunch", "MissileWarning", "MissileFlame", "MissileTrail", "MissileExplosion",
        "ArmorHit", "CoreHit", "JumpWarning", "PulseCharge", "Pulse", "ElectricLeak",
        "DamageSmoke", "DeathExplosion", "WreckFire"})
    {
        auto path = std::string("Asset\\Effect\\Lockdown\\FX_LD09_") + name + ".meta";
        if (auto effect = AssetHelper::ResolveEffect(path.c_str()))
            library.emplace(name, std::move(effect));
    }
}

bool LockdownEncounter::Start(World& w, Entity hero, V center)
{
    Preload();
    if (!prepared) return false;
    world = &w;
    player = hero;
    pad = center;
    // The aircraft origin includes landing gear clearance. Trace only the surface below it.
    if (auto* physics = w.getSystem<PhysicsSystem>())
        for (const auto& h : physics->raycastAll(center + up * .2f, center - up))
        {
            if (!h.hit || !h.hitEntity || h.hitEntity == hero) continue;
            const auto* body = h.hitEntity.tryGetComponent<Physics>();
            if (!body || body->isSensor || body->bodyType != Physics::BodyType::Static) continue;
            pad.y = h.hitPoint.y;
            break;
        }
    boss = w.createEntity();
    boss.addComponent<Transform>(pad + up * 32.f);
    boss.addComponent<RenderSkinnedModel>().model = model;
    boss.addComponent<AnimationController>() = std::move(*prepared);
    prepared.reset();
    boss.addComponent<Health>(9000);
    auto& hp = hero.getComponent<Health>();
    hp.heal(hp.maxHealth);
    if (auto* owner = hero.tryGetComponent<WeaponOwner>())
        for (auto weapon : owner->weapons)
            if (weapon && weapon.hasComponent<WeaponState>() && weapon.hasComponent<WeaponBasic>())
                weapon.getComponent<WeaponState>().currentAmmo = weapon.getComponent<WeaponBasic>().maxAmmo;
    boss.getComponent<Transform>().rotation = glm::angleAxis(HeadingError(), up);
    return true;
}

V LockdownEncounter::Position(Entity entity) const
{
    return V(world->GetWorldMatrixNow(entity)[3]);
}

float LockdownEncounter::IntroSeconds() const
{
    if (state == State::Drop) return time;
    if (state == State::Land) return 1.5f + time;
    return -1.f;
}

float LockdownEncounter::HeadingError() const
{
    V d = Position(player) - Position(boss);
    d.y = 0;
    if (glm::length(d) < .1f) return 0;
    const V forward = boss.getComponent<Transform>().rotation * V(0,0,1);
    return std::atan2(glm::cross(forward,d).y, glm::dot(forward,d));
}

bool LockdownEncounter::TurnTowardPlayer(float dt)
{
    const float error = HeadingError();
    if (std::abs(error) < glm::radians(turning ? 1.f : 4.f))
    {
        if (turning) Play(0);
        turning = false;
        return true;
    }
    if (!turning) Play(2);
    turning = true;
    const float limit = glm::radians(42.f) * dt;
    const float step = std::clamp(error, -limit, limit);
    auto& rotation = boss.getComponent<Transform>().rotation;
    rotation = glm::normalize(glm::angleAxis(step, up) * rotation);
    turnPhase = glm::fract(turnPhase + step / glm::radians(14.f));
    boss.getComponent<AnimationController>().runtime.localTimesSec[2] = turnPhase;
    return std::abs(error - step) < glm::radians(1.f);
}

V LockdownEncounter::Socket(const char* name) const
{
    const auto& ctrl = boss.getComponent<AnimationController>();
    auto index = ctrl.skeleton->FindUniqueNodeByName(name);
    const auto* pose = boss.tryGetComponent<SkeletonPose>();
    if (pose && index < pose->globalTransforms.size())
        return V((world->GetWorldMatrixNow(boss) * pose->globalTransforms[index])[3]);
    return Position(boss) + up * 3.f;
}

Entity LockdownEncounter::Fx(const char* name, V position, float scale)
{
    auto [it, inserted] = library.try_emplace(name);
    if (inserted)
    {
        auto path = std::string("Asset\\Effect\\Lockdown\\FX_LD09_") + name + ".meta";
        it->second = AssetHelper::ResolveEffect(path.c_str());
        if (!it->second) std::cerr << "Missing effect " << path << '\n';
    }
    if (!it->second) return {};
    Entity fx = world->createEntity();
    fx.addComponent<Transform>(position).scale = V(scale);
    fx.addComponent<EffectComponent>().effect = *it->second;
    fresh.push_back(fx);
    return fx;
}

void LockdownEncounter::CollectFinished()
{
    if (!world) return;
    auto* system = world->getSystem<EffectSystem>();
    if (!system) return;
    std::erase_if(effects, [&](Entity e) {
        if (!e || !e.isValid()) return true;
        if (!system->IsFinished(e.getId())) return false;
        world->destroyEntityLater(e);
        return true;
    });
    effects.insert(effects.end(), fresh.begin(), fresh.end());
    fresh.clear();
}

bool LockdownEncounter::Shoot(WeaponShootEvent& shot, float range, int damage)
{
    if (!boss || !boss.isValid() || state == State::Death || state == State::Done) return false;
    auto* pose = boss.tryGetComponent<SkeletonPose>();
    if (!pose || !boss.getComponent<Health>().isAlive()) return false;
    const auto& sk = *boss.getComponent<AnimationController>().skeleton;
    const auto root = world->GetWorldMatrixNow(boss);
    float nearest = range;
    V normal{};
    const Box* hit = nullptr;
    for (const auto& box : boxes)
    {
        auto i = sk.FindUniqueNodeByName(box.bone);
        if (i >= pose->globalTransforms.size()) continue;
        auto matrix = root * pose->globalTransforms[i] * sk.nodes[i].inverseBindTransform;
        matrix = glm::translate(matrix, box.center) * glm::mat4_cast(box.rotation);
        if (Intersect(matrix, box.size, shot, nearest, normal)) hit = &box;
    }
    if (!hit) return false;
    shot.hit = true;
    shot.hitEntity = boss;
    shot.hitNormal = normal;
    shot.hitPoint = shot.origin + nearest * shot.direction;
    const bool core = hit->region == Region::Core && state == State::Exposed;
    const bool vent = hit->region == Region::Interrupt &&
        (state == State::Rail || state == State::Pulse || (state == State::Salvo && launched < 3));
    if (vent && (wing[std::string_view(hit->bone) == "Radiator_L" ? 0 : 1] -= damage) <= 0)
        interrupted = true;
    Fx(core || vent ? "CoreHit" : "ArmorHit", shot.hitPoint);
    world->Emit(DamageEvent{boss, shot.source, core ? damage * 2 : vent ? damage : std::max(1, damage / 10)});
    return true;
}

void LockdownEncounter::Damage(int amount)
{
    world->Emit(DamageEvent{player, boss, amount});
}

void LockdownEncounter::SetJets(bool on)
{
    for (auto e : jets) Stop(e);
    jets.clear();
    if (on)
        for (auto name : exhaust)
            jets.push_back(Fx("Thruster", Socket(name), 2.2f));
}

void LockdownEncounter::FollowJets()
{
    for (size_t i = 0; i < jets.size(); ++i)
        if (jets[i]) jets[i].getComponent<Transform>().position = Socket(exhaust[i]);
}

void LockdownEncounter::Landing(bool jump)
{
    SetJets(false);
    V p = Position(boss);
    Fx("LandingShockwave", p);
    Fx("LandingDust", p);
    Fx("LandingDebris", p);
    for (auto name : {"FX_Sole_FL","FX_Sole_FR","FX_Sole_BL","FX_Sole_BR"})
        Fx("Footstep", Socket(name));
    if (jump && FlatDistance(p, Position(player)) <= 4.f) Damage(40);
}

void LockdownEncounter::Aim(bool fire)
{
    V muzzle = Socket("FX_Rail_Muzzle");
    if (time < 1.2f && !fire) locked = Position(player);
    V d = locked - muzzle;
    if (glm::length(d) < .001f) return;
    bool hit = false;
    V end = Trace(*world, player, muzzle, muzzle + glm::normalize(d) * 90.f, hit, !fire);
    Entity line = fire ? Fx("RailgunFire", muzzle) : aim;
    if (line && line.isValid())
    {
        auto& t = line.getComponent<Transform>();
        t.position = muzzle;
        t.rotation = glm::rotation(V(0,0,1), glm::normalize(d));
        t.scale.z = std::max(.001f, glm::length(end - muzzle) / 12.f);
        if (!fire && charge && charge.isValid())
        {
            auto& c = charge.getComponent<Transform>();
            c.position = muzzle;
            c.rotation = t.rotation;
        }
    }
    if (fire)
    {
        Fx("RailgunImpact", end);
        if (hit) Damage(35);
    }
}

void LockdownEncounter::Launch()
{
    const char* tubes[] = {"FX_Tube_L_01","FX_Tube_R_01","FX_Tube_L_02"};
    Missile m;
    m.start = Socket(tubes[launched++]);
    m.target = Position(player);
    m.target.y = pad.y;
    Fx("MissileLaunch", m.start);
    m.warning = Fx("MissileWarning", m.target);
    m.model = world->createEntity();
    m.model.addComponent<Transform>(m.start);
    if (rocket) m.model.addComponent<RenderStaticModel>(rocket);
    m.flame = Fx("MissileFlame", m.start, .75f);
    m.trail = Fx("MissileTrail", m.start);
    missiles.push_back(m);
}

void LockdownEncounter::UpdateMissiles(float dt)
{
    std::erase_if(missiles, [&](Missile& m) {
        m.age += dt;
        float t = std::min(1.f, m.age / 1.4f);
        V p = glm::mix(m.start, m.target, t) + up * (32*t*(1-t));
        V forward = glm::normalize(m.target - m.start + up * (32 - 64*t));
        auto& tr = m.model.getComponent<Transform>();
        tr.position = p;
        tr.rotation = glm::rotation(V(0,0,1), forward);
        if (m.flame)
        {
            auto& f = m.flame.getComponent<Transform>();
            f.position = p - forward * .64f;
            f.rotation = glm::rotation(up, forward);
        }
        if (m.trail) m.trail.getComponent<Transform>().position = p - forward * .64f;
        if (t < 1) return false;
        Stop(m.flame); Stop(m.trail); Stop(m.warning);
        world->destroyEntityLater(m.model);
        Fx("MissileExplosion", m.target);
        if (FlatDistance(Position(player), m.target) <= 2.3f) Damage(18);
        return true;
    });
}

void LockdownEncounter::MarkWeakPoints()
{
    const bool core = state == State::Exposed;
    const bool vents = state == State::Pulse || state == State::Rail || (state == State::Salvo && launched < 3);
    for (int i = 0; i < 2; ++i)
    {
        Entity& indicator = indicators[i];
        if (!vents && !(core && i == 0))
        {
            Stop(indicator);
            indicator = {};
            continue;
        }
        if (!indicator)
        {
            indicator = world->createEntity();
            indicator.addComponent<Transform>().scale = V(1.35f);
            auto& emitter = indicator.addComponent<EffectComponent>().effect.emitters.front();
            emitter.single = true;
            auto& output = emitter.renderers.front();
            ParticleBillboardRenderer glow;
            glow.mask = ParticleMask::SoftDisc;
            output.renderer = glow;
            output.tint = V(1.f,.42f,.04f);
            fresh.push_back(indicator);
        }
        V p = Socket(core ? "FX_Reactor" : i ? "FX_Vent_R" : "FX_Vent_L");
        V delta = Position(player) - p;
        if (glm::length(delta) > .3f) p += glm::normalize(delta) * .3f;
        indicator.getComponent<Transform>().position = p;
    }
}

void LockdownEncounter::StopAttack()
{
    for (auto e : active) Stop(e);
    active.clear();
    for (auto& m : missiles)
    {
        Stop(m.flame); Stop(m.trail); Stop(m.warning);
        world->destroyEntityLater(m.model);
    }
    missiles.clear();
    SetJets(false);
    interrupted = false;
}

void LockdownEncounter::Cancel()
{
    StopAttack();
    for (auto e : fresh) Stop(e);
    for (auto e : effects) Stop(e);
    state = State::Done;
}

void LockdownEncounter::Play(int clip)
{
    boss.getComponent<AnimationController>().CrossFade(clips[clip], 85.f);
}

int LockdownEncounter::Phase() const
{
    if (!boss || !boss.isValid()) return phase;
    float hp = boss.getComponent<Health>().getHealthPercentage();
    return hp <= .30f ? 3 : hp <= .65f ? 2 : 1;
}

void LockdownEncounter::Enter(State next)
{
    if (next == State::Opening && state != State::Align && std::abs(HeadingError()) > glm::radians(4.f))
        next = State::Align;
    turning = false;
    state = next;
    time = 0;
    const auto p = Position(boss);
    switch (next)
    {
    case State::Land:
        Play(4);
        Landing(false);
        break;
    case State::Ready:
        Play(0);
        break;
    case State::Rail:
        Play(5);
        locked = Position(player);
        aim = Fx("RailgunAim", Socket("FX_Rail_Muzzle"));
        charge = Fx("RailgunCharge", Socket("FX_Rail_Muzzle"));
        active = {aim, charge};
        Aim(false);
        break;
    case State::Fire:
        Play(6);
        Aim(true);
        StopAttack();
        break;
    case State::Salvo:
        Play(7);
        launched = 0;
        break;
    case State::Jump:
        Play(8);
        from = p;
        target = pad + glm::clamp(Position(player) - pad, V(-7,0,-7), V(7,0,7));
        active = {Fx("JumpWarning", target)};
        break;
    case State::Touchdown:
        Play(10);
        Landing(true);
        break;
    case State::Pulse:
        Play(14);
        wing[0] = wing[1] = 200;
        active = {Fx("PulseCharge", p + .06f * up)};
        break;
    case State::Stagger:
        StopAttack();
        Play(15);
        Fx("ElectricLeak", Socket("FX_Reactor"));
        break;
    case State::Align:
        StopAttack();
        break;
    case State::Opening:
        StopAttack();
        Play(11);
        attacks = 0;
        break;
    case State::Exposed:
        Play(12);
        for (auto name : {"FX_Vent_L","FX_Vent_R"})
            active.push_back(Fx("OverheatSteam", Socket(name)));
        break;
    case State::Closing:
        StopAttack();
        Play(13);
        wing[0] = wing[1] = 200;
        exposure = 3.5f;
        break;
    case State::Death:
        StopAttack();
        Stop(smoke);
        Play(16);
        from = p;
        target = pad + V(-7,0,8);
        Fx("ElectricLeak", Socket("FX_Reactor"));
        break;
    default: break;
    }
}

void LockdownEncounter::FinishAttack()
{
    StopAttack();
    Enter(++attacks >= 2 ? State::Opening : State::Ready);
}

bool LockdownEncounter::Update(float dt)
{
    if (state == State::Done) return true;
    if (state != State::Death && !boss.getComponent<Health>().isAlive()) Enter(State::Death);
    if (interrupted)
    {
        exposure = state == State::Pulse ? 5.f : 3.5f;
        Enter(State::Stagger);
    }
    if (Phase() == 3 && state != State::Death && !smoke)
        smoke = Fx("DamageSmoke", Socket("FX_Vent_R"));
    if (smoke && smoke.isValid() && state != State::Death)
        smoke.getComponent<Transform>().position = Socket("FX_Vent_R");
    const float previous = time;
    time += dt;
    UpdateMissiles(dt);
    FollowJets();
    switch (state)
    {
    case State::Drop:
        if (jets.empty()) SetJets(true);
        boss.getComponent<Transform>().position = pad + up * (32.f * std::max(0.f, 1 - time*time/2.25f));
        if (time >= 1.5f) Enter(State::Land);
        break;
    case State::Land:
        if (time >= 1.2f) Enter(State::Opening);
        break;
    case State::Ready:
        // Avoid an endless chase if a player circles faster than the chassis.
        if (!TurnTowardPlayer(dt) && time < 4.5f) break;
        if (time < .8f) break;
        if (phase != Phase()) { phase = Phase(); turn = 0; }
        {
            const State sequence[] = {State::Jump, State::Salvo, State::Rail};
            const int i = turn++;
            if (phase == 1) Enter(i % 2 ? State::Salvo : State::Rail);
            else if (phase == 2) Enter(sequence[i % 3]);
            else Enter(i % 2 ? sequence[(i / 2 + 1) % 3] : State::Pulse);
        }
        break;
    case State::Rail:
        // Once braced, only the targeting beam tracks the player.
        if (time < 2.f) Aim(false);
        else Enter(State::Fire);
        break;
    case State::Fire:
        if (time >= .5f) FinishAttack();
        break;
    case State::Salvo:
        if (launched < 3 && time >= .53f + .6f * launched) Launch();
        if (launched == 3 && missiles.empty()) FinishAttack();
        break;
    case State::Jump:
        if (previous < 1.2f && time >= 1.2f) { Play(9); SetJets(true); }
        if (time >= 1.2f)
        {
            float t = std::min(1.f, (time - 1.2f) / .8f);
            boss.getComponent<Transform>().position = glm::mix(from, target, t) + up * (24*t*(1-t));
        }
        if (time >= 2.f) Enter(State::Touchdown);
        break;
    case State::Touchdown:
        if (time >= .8f) Enter(State::Opening);
        break;
    case State::Pulse:
        if (time >= 4.f)
        {
            Fx("Pulse", Position(boss));
            bool hit;
            Trace(*world, player, Socket("FX_Reactor"), Position(player), hit);
            if (hit) Damage(50);
            Enter(State::Opening);
        }
        break;
    case State::Stagger:
        if (time >= .6f) Enter(State::Opening);
        break;
    case State::Align:
        if (TurnTowardPlayer(dt) || time >= 4.5f) Enter(State::Opening);
        break;
    case State::Opening:
        if (time >= 1.f) Enter(State::Exposed);
        break;
    case State::Exposed:
        if (time >= exposure) Enter(State::Closing);
        break;
    case State::Closing:
        if (time >= 1.f) Enter(State::Ready);
        break;
    case State::Death:
        boss.getComponent<Transform>().position = glm::mix(from, target, glm::smoothstep(0.f, 3.f, time));
        if (previous < 3.f && time >= 3.f) Fx("DeathExplosion", target);
        if (time >= 4.f)
        {
            world->destroyEntityLater(boss);
            if (wreck)
            {
                auto debris = world->createEntity();
                debris.addComponent<Transform>(target);
                debris.addComponent<RenderStaticModel>(wreck);
            }
            Fx("WreckFire", target + up, 2.f);
            state = State::Done;
        }
        break;
    default: break;
    }
    MarkWeakPoints();
    return state == State::Done;
}

std::string LockdownEncounter::Hint() const
{
    switch (state)
    {
    case State::Drop: case State::Land: return "封锁者空降 · 远离落点";
    case State::Rail: return time < 1.2f ? "轨道炮蓄力 · 击破散热翼" : "已锁定 · 横向闪避！";
    case State::Salvo: return "导弹来袭 · 离开红圈";
    case State::Jump: return "跃砸 · 离开红圈";
    case State::Pulse: return "封空脉冲 · 击破散热翼或躲到掩体后";
    case State::Exposed: return "核心暴露 · 集火胸口";
    case State::Death: return "防空解除 · 等待接应";
    default: return "封锁者 · 蓄力时攻击散热翼";
    }
}
