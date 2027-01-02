#pragma once
#include "ECSCore/Entity.h"
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct EffectDefinition;
struct WeaponShootEvent;
class StaticModel;
class SkinnedModel;
struct AnimationController;

// One encounter per demo world. The flow owns its lifetime, including pending salvos.
class LockdownEncounter
{
public:
    void Preload();
    float IntroSeconds() const;
    bool Start(World& world, Entity player, glm::vec3 center);
    bool Update(float dt);
    void Cancel();
    void CollectFinished();
    bool Shoot(WeaponShootEvent& shot, float range, int damage);
    std::string Hint() const;
    Entity Boss() const { return boss; }
    int Phase() const;

private:
    enum class State { Drop, Land, Ready, Rail, Fire, Salvo, Jump, Touchdown, Pulse, Stagger,
                       Align, Opening, Exposed, Closing, Death, Done };
    struct Missile
    {
        glm::vec3 start, target;
        float age = 0;
        Entity model, flame, trail, warning;
    };
    World* world = nullptr;
    Entity boss, player;
    State state = State::Drop;
    glm::vec3 pad{}, from{}, target{}, locked{};
    float time = 0, exposure = 3;
    int phase = 1, turn = 0, attacks = 0, launched = 0;
    int wing[2]{200,200};
    bool interrupted = false;
    std::vector<Missile> missiles;
    std::vector<Entity> effects, fresh, active, jets;
    std::unordered_map<std::string, std::shared_ptr<const EffectDefinition>> library;
    std::shared_ptr<StaticModel> rocket, wreck;
    std::shared_ptr<SkinnedModel> model;
    std::shared_ptr<AnimationController> prepared;
    bool attempted = false, turning = false;
    float turnPhase = 0;
    Entity aim, charge, smoke, indicators[2];
    void MarkWeakPoints();
    void Enter(State next);
    void Play(int clip);
    float HeadingError() const;
    bool TurnTowardPlayer(float dt);
    glm::vec3 Socket(const char* name) const;
    glm::vec3 Position(Entity entity) const;
    Entity Fx(const char* name, glm::vec3 pos, float scale = 1);
    void StopAttack();
    void Damage(int amount);
    void Launch();
    void UpdateMissiles(float dt);
    void Aim(bool fire);
    void Landing(bool jump);
    void SetJets(bool on);
    void FollowJets();
    void FinishAttack();
};
