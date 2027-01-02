// Run from repository root. Use the imported skeleton/clips, without a Vulkan device.
#include "Systems/LockdownEncounter.h"
#include "Systems/HealthSystem.h"
#include "Systems/PhysicsSystem.h"
#include "Systems/DemoFlowSystem.h"
#include "Systems/HelicopterSystem.h"
#include "Systems/CutsceneSystem.h"
#include "Components/CameraComponent.h"
#include "Components/DemoFlow.h"
#include "UiRouter.h"
#include "GamePlayEventDef.h"
#include "Helper/AssetHelper.h"
#include "ECSCore/World.h"
#include "Project/ProjectManager.h"
#include "Project/AssetObject.h"
#include "SceneCodec/ModuleHostServices.h"
#include "SceneCodec/EffectCodec.h"
#include "Render/Systems/AnimationSystem.h"
#include "Render/Systems/EffectSystem.h"
#include "Render/Components/AnimationController.h"
#include "Render/Components/SkeletonPose.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    int resolves = 0;
    auto root = std::filesystem::absolute("bin/temp/project2");
    std::shared_ptr<void> Resolve(void* owner, const char* path, AssetType type)
    {
        ++resolves;
        auto& project = *static_cast<ProjectManager*>(owner);
        auto meta = project.GetDatabase()->GetAssetMetaByPath(path);
        if (!meta || meta->type != type) throw std::runtime_error(path);
        if (type == AssetType::SkinnedModel) return std::make_shared<SkinnedModel>();
        if (type == AssetType::StaticModel) return nullptr;
        if (type == AssetType::Effect)
        {
            auto fx = std::make_shared<EffectDefinition>();
            if (!NEffectCodec::Decode(nlohmann::json::parse(std::ifstream(root / path)), *fx))
                throw std::runtime_error(path);
            return fx;
        }
        auto asset = project.LoadAsset(meta->guid);
        if (type == AssetType::Skeleton) return asset->AsSkeleton();
        return asset->AsAnimationClip();
    }
}

// No menu or result document in the test world.
UiRouter& GetUiRouter() { static UiRouter router; return router; }
void UiRouter::ShowFlowResult(World&) {}
void UiRouter::SetCutsceneMode(World&, bool) {}
void UiRouter::SetOpeningMode(World&, bool) {}

int CheckRoute(bool enabled, bool defeat)
{
    World w;
    auto& flow = w.registerSystem<DemoFlowSystem>(200);
    w.registerSystem<HelicopterSystem>(190);
    w.registerSystem<CutsceneSystem>(180);
    auto camera = w.createEntity();
    camera.addComponent<Transform>(glm::vec3(0,1.7f,13));
    camera.addComponent<CameraComponent>();
    w.SetMainCamera(camera);
    w.registerSystem<AnimationSystem>();
    w.registerSystem<EffectSystem>();
    auto hero = w.createEntity();
    hero.addComponent<TagPlayer>();
    hero.addComponent<Transform>(glm::vec3(0,.9f,0));
    hero.addComponent<Health>();
    auto& config = w.createEntity().addComponent<DemoFlow>();
    config.lockdown = enabled;
    config.streetBZ = config.introSeconds = config.bossIntroSeconds = 0;
    auto guard = w.createEntity();
    guard.addComponent<TagDemoBoss>();
    guard.addComponent<Health>().currentHealth = 0;
    auto body = w.createEntity();
    body.addComponent<Transform>(glm::vec3(0,0,25));
    body.addComponent<Helicopter>();
    w.start();
    auto advance = [&](int n) { while(n--) w.update(20.f); };
    advance(10);
    if (flow.Stage() != (enabled ? DemoStage::Approach : DemoStage::Extraction)) return 10;
    const int beforeArrival = resolves;
    hero.getComponent<Transform>().position.z = 13;
    advance(10);
    if (enabled)
    {
        if (flow.Stage() != DemoStage::Lockdown || body.getComponent<Transform>().position.y < 50) return 11;
        if (w.GetMainCameraEntity() == camera || resolves != beforeArrival) return 20;
        hero.getComponent<Transform>().position.z = 25;
        advance(20);
        if (flow.Stage() != DemoStage::Lockdown) return 12;
        if (defeat)
        {
            hero.getComponent<Health>().currentHealth = 0;
            advance(100);
            return flow.Stage() == DemoStage::Defeat && w.GetMainCameraEntity() == camera ? 0 : 13;
        }
        hero.getComponent<Transform>().position.z = 13;
        advance(120);
        if (w.GetMainCameraEntity() != camera || resolves != beforeArrival) return 21;
        flow.Encounter().Boss().getComponent<Health>().currentHealth = 0;
        advance(220);
        if (flow.Stage() != DemoStage::Landing) return 14;
        advance(410);
        if (flow.Stage() != DemoStage::Extraction || body.getComponent<Transform>().position.y > .001f) return 15;
    }
    hero.getComponent<Transform>().position.z = 25;
    advance(2);
    if (flow.Stage() != DemoStage::Evacuation) return 16;
    advance(850);
    return flow.Stage() == DemoStage::Victory ? 0 : 17;
}

int CheckTurn(float side)
{
    World w;
    w.registerSystem<AnimationSystem>();
    w.registerSystem<EffectSystem>();
    auto hero = w.createEntity();
    hero.addComponent<Transform>(glm::vec3(0,.9f,12));
    hero.addComponent<Health>();
    w.start();
    LockdownEncounter fight;
    if (!fight.Start(w,hero,glm::vec3(0))) return 22;
    auto boss = fight.Boss();
    bool stepped = false;
    for (int i = 0; i < 540; ++i)
    {
        if (i == 300) hero.getComponent<Transform>().position = {12*side,.9f,0};
        auto prev = boss.getComponent<Transform>().rotation;
        fight.CollectFinished();
        fight.Update(.02f);
        w.update(20.f);
        auto rot = boss.getComponent<Transform>().rotation;
        if (glm::angle(rot * glm::inverse(prev)) > glm::radians(.86f)) return 23;
        auto& rt = boss.getComponent<AnimationController>().runtime;
        if (rt.currentState == 2 && rt.localTimesSec[2] > .05f) stepped = true;
    }
    auto dir = boss.getComponent<Transform>().rotation * glm::vec3(0,0,1);
    return stepped && dir.x * side > .995f ? 0 : 24;
}

int CheckRail(bool cover)
{
    World w;
    w.registerSystem<AnimationSystem>();
    w.registerSystem<EffectSystem>();
    w.registerSystem<HealthSystem>();
    w.registerSystem<PhysicsSystem>();
    auto hero = w.createEntity();
    hero.addComponent<Transform>(glm::vec3(0,.9f,12));
    hero.addComponent<Health>();
    auto& body = hero.addComponent<Physics>();
    body.bodyType = Physics::BodyType::Static;
    body.collisionShape.AddCapsuleShape(.35f,1.1f);
    if (cover)
    {
        auto wall = w.createEntity();
        wall.addComponent<Transform>(glm::vec3(0,2,9));
        auto& solid = wall.addComponent<Physics>();
        solid.bodyType = Physics::BodyType::Static;
        solid.collisionShape.AddBoxShape({5,3,.2f});
    }
    w.start();
    LockdownEncounter fight;
    if (!fight.Start(w,hero,glm::vec3(0))) return 18;
    for (int i=0; i<560; ++i)
    {
        fight.CollectFinished();
        fight.Update(.02f);
        w.update(20.f);
    }
    return hero.getComponent<Health>().currentHealth == (cover ? 100 : 65) ? 0 : 19;
}

int main()
{
    ProjectManager project;
    if (!project.OpenProject((root / "TestFPSDemo.project").string())) return 1;
    NComponentCodec::ModuleHostServices host{};
    host.serviceOwner = &project;
    host.resolveAsset = Resolve;
    AssetHelper::SetHostServices(&host);
    World w;
    w.registerSystem<HealthSystem>();
    w.registerSystem<AnimationSystem>();
    w.registerSystem<EffectSystem>();
    auto hero = w.createEntity();
    hero.addComponent<Transform>(glm::vec3(0,.9f,12));
    hero.addComponent<Health>();
    w.start();
    LockdownEncounter fight;
    if (!fight.Start(w, hero, glm::vec3(0))) return 2;
    auto boss = fight.Boss();
    auto frame = [&] {
        fight.CollectFinished();
        bool done = fight.Update(.02f);
        w.update(20.f);
        return done;
    };
    auto advance = [&](int steps) { while (steps--) frame(); };
    auto& hp = boss.getComponent<Health>();
    auto shoot = [&](const char* bone, glm::vec3 bind, float limit) {
        auto& skeleton = *boss.getComponent<AnimationController>().skeleton;
        auto i = skeleton.FindUniqueNodeByName(bone);
        auto& pose = boss.getComponent<SkeletonPose>();
        auto point = glm::vec3(w.GetWorldMatrixNow(boss) * pose.globalTransforms.at(i) *
            skeleton.nodes.at(i).inverseBindTransform * glm::vec4(bind,1));
        WeaponShootEvent shot;
        shot.source = hero;
        shot.origin = {0,1.7f,12};
        shot.direction = glm::normalize(point - shot.origin);
        int before = hp.currentHealth;
        fight.Shoot(shot, limit, 25);
        return before - hp.currentHealth;
    };
    advance(225);
    const glm::vec3 core(0,3.005f,1.942f);
    if (shoot("Core",core,2) || shoot("Core",core,50) != 50) return 3;
    advance(235);
    if (shoot("Core",core,50) != 2) return 4;
    for (int i=0; i<8; ++i)
        if (shoot("Radiator_L", {-1.913284f,5.189968f,-.502838f},50) != 25) return 5;
    advance(100);
    if (shoot("Core",core,50) != 50) return 6;
    hp.currentHealth = 5500;
    advance(400);
    if (fight.Phase() != 2) return 7;
    hp.currentHealth = 2100;
    bool pulse = false, missile = false;
    for (int i=0; i<1500; ++i)
    {
        frame();
        auto state = boss.getComponent<AnimationController>().runtime.currentState;
        if (state == 14) pulse = true;
        if (pulse && state == 7) { missile = true; break; }
    }
    if (!missile) return 8;
    advance(50);
    hp.currentHealth = 0;
    int before = hero.getComponent<Health>().currentHealth;
    advance(210);
    if (!frame() || hero.getComponent<Health>().currentHealth != before) return 9;
    if (int status = CheckRoute(false,false)) return status;
    if (int status = CheckRoute(true,true)) return status;
    if (int status = CheckRoute(true,false)) return status;
    if (int status = CheckTurn(1)) return status;
    if (int status = CheckTurn(-1)) return status;
    if (int status = CheckRail(false)) return status;
    if (int status = CheckRail(true)) return status;
    std::cout << "LD09 combat passed\n";
}
