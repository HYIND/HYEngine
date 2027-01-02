#include "GamePlayModule.h"

#include "GamePlayComponents.h"
#include "Components/DemoFlow.h"
#include "Components/DemoGate.h"
#include "Components/Helicopter.h"
#include "Components/CharacterState.h"
#include "Systems/CharacterStateSystem.h"
#include "Systems/HelicopterSystem.h"
#include "Systems/DemoFlowSystem.h"
#include "CommonComponent.h"
#include "EngineSystemPriority.h"
#include "GamePlaySystems.h"
#include "SceneCodec/ComponentCodec.h"
#include "SceneCodec/ModuleHostServices.h"
#include "UiRouter.h"
#include "UserSettings.h"
#include "Helper/AssetHelper.h"

#include <cmath>

namespace
{
    using NComponentCodec::Json;

    std::string EntityKey(Entity entity)
    {
        return entity ? std::to_string(entity.getId()) : std::string{};
    }

    bool ResolveEntity(const Json& value, const std::unordered_map<std::string, Entity>& entities, Entity& out)
    {
        if (!value.is_string())
            return false;
        const auto key = value.get<std::string>();
        if (key.empty())
        {
            out = Entity{};
            return true;
        }
        const auto found = entities.find(key);
        if (found == entities.end())
            return false;
        out = found->second;
        return true;
    }

    template<typename T>
    void RegisterEmptyComponent(NComponentCodec::IComponentCodecRegistry& registry, const std::string& type, const std::string& name)
    {
        NComponentCodec::RegisterComponentCodec<T>(
            registry,
            type,
            name,
            [](const T&) { return Json::object(); },
            [](T&, const Json& data) { return data.is_object(); });
    }
}

static void RegisterGamePlayCodecs(NComponentCodec::IComponentCodecRegistry& registry, const NComponentCodec::EngineModuleContext&)
{
    using NComponentCodec::Json;

    NComponentCodec::RegisterComponentCodec<Health>(
        registry,
        "gameplay.health",
        "Health",
        [](const Health& value) {
            return Json{ {"currentHealth", value.currentHealth}, {"maxHealth", value.maxHealth}, {"isInvulnerable", value.isInvulnerable},
                {"regenDelaySeconds", value.regenDelaySeconds}, {"regenPerSecond", value.regenPerSecond} };
        },
        [](Health& value, const Json& data) {
            if (!data.is_object() || !data.contains("currentHealth") || !data["currentHealth"].is_number_integer()
                || !data.contains("maxHealth") || !data["maxHealth"].is_number_integer()
                || !data.contains("isInvulnerable") || !data["isInvulnerable"].is_boolean())
                return false;
            value.currentHealth = data["currentHealth"].get<int>();
            value.maxHealth = data["maxHealth"].get<int>();
            value.isInvulnerable = data["isInvulnerable"].get<bool>();
            value.regenDelaySeconds = data.value("regenDelaySeconds", 0.0f);
            value.regenPerSecond = data.value("regenPerSecond", 0.0f);
            return value.maxHealth >= 0 && value.currentHealth >= 0 && value.currentHealth <= value.maxHealth
                && std::isfinite(value.regenDelaySeconds) && std::isfinite(value.regenPerSecond)
                && value.regenDelaySeconds >= 0.0f && value.regenDelaySeconds <= 60.0f
                && value.regenPerSecond >= 0.0f && value.regenPerSecond <= 1000.0f;
        }, {}, {}, {}, 1, {
            NComponentCodec::MakeComponentProperty<Health>("currentHealth", "Current Health", &Health::currentHealth, NComponentCodec::EditorPropertyKind::Integer, false, 0, 1000000, 1),
            NComponentCodec::MakeComponentProperty<Health>("maxHealth", "Maximum Health", &Health::maxHealth, NComponentCodec::EditorPropertyKind::Integer, false, 0, 1000000, 1),
            NComponentCodec::MakeComponentProperty<Health>("isInvulnerable", "Invulnerable", &Health::isInvulnerable, NComponentCodec::EditorPropertyKind::Boolean),
            NComponentCodec::MakeComponentProperty<Health>("regenDelaySeconds", "Regen Delay (s)", &Health::regenDelaySeconds, NComponentCodec::EditorPropertyKind::Float, false, 0, 60, 0.1),
            NComponentCodec::MakeComponentProperty<Health>("regenPerSecond", "Regen Per Second", &Health::regenPerSecond, NComponentCodec::EditorPropertyKind::Float, false, 0, 1000, 0.5)
        }
            );

    NComponentCodec::RegisterComponentCodec<LightFollow>(registry,
        "gameplay.light_follow",
        "LightFollow",
        [](const LightFollow& value) { return Json{ {"target", EntityKey(value.target)} }; },
        [](LightFollow&, const Json& data) { return data.is_object() && data.contains("target") && data["target"].is_string(); },
        {}, {},
        [](LightFollow& value, const Json& data, const std::unordered_map<std::string, Entity>& entities) {
            return ResolveEntity(data.at("target"), entities, value.target);
        });

    NComponentCodec::RegisterComponentCodec<WeaponBasic>(registry,
        "gameplay.weapon_basic",
        "WeaponBasic",
        [](const WeaponBasic& value) {
            return Json{ {"weaponName", value.weaponName}, {"damage", value.damage}, {"maxAmmo", value.maxAmmo},
                {"maxReserveAmmo", value.maxReserveAmmo}, {"infiniteAmmo", value.infiniteAmmo},
                {"fireRate", value.fireRate}, {"reloadTime", value.reloadTime},
                {"range", value.range}, {"spreadAngle", value.spreadAngle}, {"recoilPitch", value.recoilPitch},
                {"fireMode", static_cast<int>(value.fireMode)} };
        },
        [](WeaponBasic& value, const Json& data) {
            if (!data.is_object() || !data.contains("weaponName") || !data["weaponName"].is_string()
                || !data.contains("damage") || !data["damage"].is_number_integer()
                || !data.contains("maxAmmo") || !data["maxAmmo"].is_number_integer()
                || !data.contains("maxReserveAmmo") || !data["maxReserveAmmo"].is_number_integer()
                || !data.contains("fireRate") || !data["fireRate"].is_number_integer()
                || !data.contains("reloadTime") || !data["reloadTime"].is_number_integer()
                || !data.contains("range") || !data["range"].is_number()
                || !data.contains("fireMode") || !data["fireMode"].is_number_integer())
                return false;
            const int mode = data["fireMode"].get<int>();
            if (mode < WeaponBasic::Single || mode > WeaponBasic::Burst)
                return false;
            value.weaponName = data["weaponName"].get<std::string>();
            value.damage = data["damage"].get<int>();
            value.maxAmmo = data["maxAmmo"].get<int>();
            value.maxReserveAmmo = data["maxReserveAmmo"].get<int>();
            value.infiniteAmmo = data.value("infiniteAmmo", false);
            value.fireRate = data["fireRate"].get<int64_t>();
            value.reloadTime = data["reloadTime"].get<int64_t>();
            value.range = data["range"].get<float>();
            value.spreadAngle = data.value("spreadAngle", 0.6f);
            value.recoilPitch = data.value("recoilPitch", 0.42f);
            value.fireMode = static_cast<WeaponBasic::Mode>(mode);
            return std::isfinite(value.range) && std::isfinite(value.spreadAngle) && std::isfinite(value.recoilPitch)
                && value.spreadAngle >= 0.0f && value.spreadAngle <= 45.0f
                && value.recoilPitch >= 0.0f && value.recoilPitch <= 20.0f;
        }, {}, {}, {}, 1, {
            NComponentCodec::MakeComponentProperty<WeaponBasic>("weaponName", "Weapon Name", &WeaponBasic::weaponName, NComponentCodec::EditorPropertyKind::String),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("damage", "Damage", &WeaponBasic::damage, NComponentCodec::EditorPropertyKind::Integer, false, 0, 1000000, 1),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("maxAmmo", "Magazine Capacity", &WeaponBasic::maxAmmo, NComponentCodec::EditorPropertyKind::Integer, false, 0, 1000000, 1),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("maxReserveAmmo", "Reserve Capacity", &WeaponBasic::maxReserveAmmo, NComponentCodec::EditorPropertyKind::Integer, false, 0, 1000000, 1),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("infiniteAmmo", "Infinite Ammo", &WeaponBasic::infiniteAmmo, NComponentCodec::EditorPropertyKind::Boolean),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("fireRate", "Fire Interval (ms)", &WeaponBasic::fireRate, NComponentCodec::EditorPropertyKind::Integer64, false, 0, 0, 10),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("reloadTime", "Reload Time (ms)", &WeaponBasic::reloadTime, NComponentCodec::EditorPropertyKind::Integer64, false, 0, 0, 10),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("range", "Range", &WeaponBasic::range, NComponentCodec::EditorPropertyKind::Float, false, 0, 1000000, 1),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("spreadAngle", "Spread Angle", &WeaponBasic::spreadAngle, NComponentCodec::EditorPropertyKind::Float, false, 0, 45, 0.05),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("recoilPitch", "Recoil Pitch", &WeaponBasic::recoilPitch, NComponentCodec::EditorPropertyKind::Float, false, 0, 20, 0.05),
            NComponentCodec::MakeComponentProperty<WeaponBasic>("fireMode", "Fire Mode", &WeaponBasic::fireMode, NComponentCodec::EditorPropertyKind::Enumeration, false, 0, 0, 1,
                {{WeaponBasic::Single, "Single"}, {WeaponBasic::Auto, "Automatic"}, {WeaponBasic::Burst, "Burst"}})
        }
            );

    NComponentCodec::RegisterComponentCodec<WeaponState>(registry,
        "gameplay.weapon_state",
        "WeaponState",
        [](const WeaponState& value) {
            return Json{ {"currentAmmo", value.currentAmmo}, {"reserveAmmo", value.reserveAmmo}, {"isReloading", value.isReloading} };
        },
        [](WeaponState& value, const Json& data) {
            if (!data.is_object() || !data.contains("currentAmmo") || !data["currentAmmo"].is_number_integer()
                || !data.contains("reserveAmmo") || !data["reserveAmmo"].is_number_integer()
                || !data.contains("isReloading") || !data["isReloading"].is_boolean())
                return false;
            value.currentAmmo = data["currentAmmo"].get<int>();
            value.reserveAmmo = data["reserveAmmo"].get<int>();
            value.isReloading = data["isReloading"].get<bool>();
            // 运行时计时字段不序列化，读档后从 0 开始
            value.fireCooldown = 0.0f;
            value.reloadRemaining = 0.0f;
            value.fireHeldLastFrame = false;
            value.reloadHeldLastFrame = false;
            return value.currentAmmo >= 0 && value.reserveAmmo >= 0;
        }
    );

    NComponentCodec::RegisterComponentCodec<WeaponOwner>(registry,
        "gameplay.weapon_owner",
        "WeaponOwner",
        [](const WeaponOwner& value) {
            Json weapons = Json::array();
            for (auto weapon : value.weapons)
                weapons.push_back(EntityKey(weapon));
            return Json{ {"weapons", std::move(weapons)}, {"switchCoolDown", value.switchCoolDown},
                {"curSwitchCoolDown", value.curSwitchCoolDown}, {"currentIndex", value.currentIndex},
                {"weaponSocket", EntityKey(value.weaponSocket)} };
        },
        [](WeaponOwner& value, const Json& data) {
            return data.is_object() && data.contains("weapons") && data["weapons"].is_array()
                && data.contains("switchCoolDown") && data["switchCoolDown"].is_number()
                && data.contains("curSwitchCoolDown") && data["curSwitchCoolDown"].is_number()
                && data.contains("currentIndex") && data["currentIndex"].is_number_integer()
                && data.contains("weaponSocket") && data["weaponSocket"].is_string();
        },
        {}, {},
        [](WeaponOwner& value, const Json& data, const std::unordered_map<std::string, Entity>& entities) {
            value.weapons.clear();
            for (const auto& key : data.at("weapons"))
            {
                Entity weapon;
                if (!ResolveEntity(key, entities, weapon) || !weapon)
                    return false;
                value.weapons.push_back(weapon);
            }
            value.switchCoolDown = data.at("switchCoolDown").get<float>();
            value.curSwitchCoolDown = data.at("curSwitchCoolDown").get<float>();
            value.currentIndex = data.at("currentIndex").get<int>();
            if (!ResolveEntity(data.at("weaponSocket"), entities, value.weaponSocket))
                return false;
            return std::isfinite(value.switchCoolDown) && std::isfinite(value.curSwitchCoolDown);
        });

    RegisterEmptyComponent<TagPlayer>(registry, "gameplay.tag_player", "TagPlayer");
    RegisterEmptyComponent<TagCharacter>(registry, "gameplay.tag_character", "TagCharacter");
    RegisterEmptyComponent<TagWeapon>(registry, "gameplay.tag_weapon", "TagWeapon");
    RegisterEmptyComponent<TagEnemy>(registry, "gameplay.tag_enemy", "TagEnemy");
    RegisterEmptyComponent<TagDemoBoss>(registry, "gameplay.tag_demo_boss", "TagDemoBoss");
    RegisterEmptyComponent<PlayerSpawnPoint>(registry, "gameplay.player_spawn_point", "PlayerSpawnPoint");
    NComponentCodec::RegisterComponentCodec<DemoGate>(registry, "gameplay.demo_gate", "DemoGate",
        [](const DemoGate& g) {
            return Json{{"opensAtStage", g.opensAtStage}, {"openX", g.openX}, {"openY", g.openY},
                {"openZ", g.openZ}, {"seconds", g.seconds}};
        },
        [](DemoGate& g, const Json& data) {
            if (!data.is_object()) return false;
            if (data.contains("opensAtStage"))
            {
                if (!data["opensAtStage"].is_number_integer()) return false;
                g.opensAtStage = data["opensAtStage"].get<int>();
            }
            auto read = [&data](const char* key, float& value) {
                if (!data.contains(key)) return true;
                if (!data[key].is_number()) return false;
                value = data[key].get<float>();
                return std::isfinite(value);
            };
            g.initialized = false;
            g.progress = 0.0f;
            return read("openX", g.openX) && read("openY", g.openY) && read("openZ", g.openZ)
                && read("seconds", g.seconds) && g.opensAtStage >= 0 && g.opensAtStage <= 4 && g.seconds > 0;
        }, {}, {}, {}, 1, {
            NComponentCodec::MakeComponentProperty<DemoGate>("opensAtStage", "Opens At Stage", &DemoGate::opensAtStage, NComponentCodec::EditorPropertyKind::Integer, false, 0, 4),
            NComponentCodec::MakeComponentProperty<DemoGate>("openX", "Open Offset X", &DemoGate::openX, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoGate>("openY", "Open Offset Y", &DemoGate::openY, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoGate>("openZ", "Open Offset Z", &DemoGate::openZ, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoGate>("seconds", "Open Seconds", &DemoGate::seconds, NComponentCodec::EditorPropertyKind::Float, false, 0.05, 10, 0.05)
        });
    NComponentCodec::RegisterComponentCodec<CharacterState>(registry, "gameplay.character_state", "CharacterState",
        [](const CharacterState& state) { return Json{{"hitSeconds", state.hitSeconds}}; },
        [](CharacterState& state, const Json& data) {
            if (!data.is_object()) return false;
            if (data.contains("hitSeconds"))
            {
                if (!data["hitSeconds"].is_number()) return false;
                state.hitSeconds = data["hitSeconds"].get<float>();
            }
            return std::isfinite(state.hitSeconds) && state.hitSeconds >= 0.0f;
        }, {}, {}, {}, 1, {
            NComponentCodec::MakeComponentProperty<CharacterState>("hitSeconds", "Hit Duration",
                &CharacterState::hitSeconds, NComponentCodec::EditorPropertyKind::Float, false, 0, 10, 0.05)
        });
    NComponentCodec::RegisterComponentCodec<DemoFlow>(registry, "gameplay.demo_flow", "DemoFlow",
        [](const DemoFlow& v) {
            return Json{{"streetAX", v.streetAX}, {"streetAZ", v.streetAZ},
                {"streetBX", v.streetBX}, {"streetBZ", v.streetBZ}, {"exitX", v.exitX}, {"exitZ", v.exitZ},
                {"radius", v.radius}, {"introSeconds", v.introSeconds},
                {"bossIntroSeconds", v.bossIntroSeconds}, {"playOpeningIntro", v.playOpeningIntro}, {"lockdown", v.lockdown},
                {"useExitForVictory", v.useExitForVictory}};
        },
        [](DemoFlow& v, const Json& data) {
            if (!data.is_object()) return false;
            auto read = [&data](const char* key, float& value) {
                if (!data.contains(key)) return true;
                if (!data[key].is_number()) return false;
                value = data[key].get<float>();
                return std::isfinite(value);
            };
            if (!read("streetAX", v.streetAX) || !read("streetAZ", v.streetAZ)
                || !read("streetBX", v.streetBX) || !read("streetBZ", v.streetBZ)
                || !read("exitX", v.exitX) || !read("exitZ", v.exitZ)
                || !read("radius", v.radius) || !read("introSeconds", v.introSeconds)
                || !read("bossIntroSeconds", v.bossIntroSeconds)) return false;
            if (data.contains("useExitForVictory"))
            {
                if (!data["useExitForVictory"].is_boolean()) return false;
                v.useExitForVictory = data["useExitForVictory"].get<bool>();
            }
            if (data.contains("lockdown"))
            {
                if (!data["lockdown"].is_boolean()) return false;
                v.lockdown = data["lockdown"].get<bool>();
            }
            if (data.contains("playOpeningIntro"))
            {
                if (!data["playOpeningIntro"].is_boolean()) return false;
                v.playOpeningIntro = data["playOpeningIntro"].get<bool>();
            }
            return v.radius > 0 && v.introSeconds >= 0 && v.bossIntroSeconds >= 0;
        }, {}, {}, {}, 1, {
            NComponentCodec::MakeComponentProperty<DemoFlow>("streetAX", "Street A X", &DemoFlow::streetAX, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("streetAZ", "Street A Z", &DemoFlow::streetAZ, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("streetBX", "Street B X", &DemoFlow::streetBX, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("streetBZ", "Street B Z", &DemoFlow::streetBZ, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("exitX", "Exit X", &DemoFlow::exitX, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("exitZ", "Exit Z", &DemoFlow::exitZ, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("radius", "Checkpoint Radius", &DemoFlow::radius, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("introSeconds", "Intro Seconds", &DemoFlow::introSeconds, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("bossIntroSeconds", "Boss Intro Seconds", &DemoFlow::bossIntroSeconds, NComponentCodec::EditorPropertyKind::Float),
            NComponentCodec::MakeComponentProperty<DemoFlow>("lockdown", "Helipad Boss", &DemoFlow::lockdown, NComponentCodec::EditorPropertyKind::Boolean),
            NComponentCodec::MakeComponentProperty<DemoFlow>("playOpeningIntro", "Play Opening Intro", &DemoFlow::playOpeningIntro, NComponentCodec::EditorPropertyKind::Boolean),
            NComponentCodec::MakeComponentProperty<DemoFlow>("useExitForVictory", "Use Exit For Victory", &DemoFlow::useExitForVictory, NComponentCodec::EditorPropertyKind::Boolean)
        });

    // 撤离直升机机身配置：挂在机身根实体上（场景里没有直升机时 DemoFlow 保持旧流程，Boss 死后直接结算）。
    NComponentCodec::RegisterComponentCodec<Helicopter>(registry, "gameplay.helicopter", "Helicopter",
        [](const Helicopter& v) {
            return Json{{"triggerRadius", v.triggerRadius}, {"idleRotorSpeed", v.idleRotorSpeed},
                {"takeoffRotorSpeed", v.takeoffRotorSpeed}, {"spoolSeconds", v.spoolSeconds},
                {"liftSeconds", v.liftSeconds}, {"liftHeight", v.liftHeight},
                {"orbitCenterX", v.orbitCenterX}, {"orbitCenterZ", v.orbitCenterZ},
                {"orbitSeconds", v.orbitSeconds}, {"orbitTurns", v.orbitTurns},
                {"orbitRadiusEnd", v.orbitRadiusEnd}, {"orbitClimb", v.orbitClimb},
                {"bankAngle", v.bankAngle}, {"departDistance", v.departDistance},
                {"departClimb", v.departClimb}, {"evacuationSeconds", v.evacuationSeconds}};
        },
        [](Helicopter& v, const Json& data) {
            if (!data.is_object()) return false;
            auto read = [&data](const char* key, float& value) {
                if (!data.contains(key)) return true;
                if (!data[key].is_number()) return false;
                value = data[key].get<float>();
                return std::isfinite(value);
            };
            if (!read("triggerRadius", v.triggerRadius) || !read("idleRotorSpeed", v.idleRotorSpeed)
                || !read("takeoffRotorSpeed", v.takeoffRotorSpeed) || !read("spoolSeconds", v.spoolSeconds)
                || !read("liftSeconds", v.liftSeconds) || !read("liftHeight", v.liftHeight)
                || !read("orbitCenterX", v.orbitCenterX) || !read("orbitCenterZ", v.orbitCenterZ)
                || !read("orbitSeconds", v.orbitSeconds) || !read("orbitTurns", v.orbitTurns)
                || !read("orbitRadiusEnd", v.orbitRadiusEnd) || !read("orbitClimb", v.orbitClimb)
                || !read("bankAngle", v.bankAngle) || !read("departDistance", v.departDistance)
                || !read("departClimb", v.departClimb) || !read("evacuationSeconds", v.evacuationSeconds))
                return false;
            return v.triggerRadius > 0.0f && v.idleRotorSpeed >= 0.0f && v.takeoffRotorSpeed >= 0.0f
                && v.spoolSeconds >= 0.0f && v.liftSeconds > 0.0f && v.liftHeight >= 0.0f
                && v.orbitSeconds > 0.0f && v.orbitRadiusEnd >= 0.0f && v.orbitClimb >= 0.0f
                && v.bankAngle >= 0.0f && v.departDistance >= 0.0f && v.departClimb >= 0.0f
                && v.evacuationSeconds >= 0.5f;
        }, {}, {}, {}, 1, {
            NComponentCodec::MakeComponentProperty<Helicopter>("triggerRadius", "Trigger Radius", &Helicopter::triggerRadius, NComponentCodec::EditorPropertyKind::Float, false, 0.5, 30, 0.1),
            NComponentCodec::MakeComponentProperty<Helicopter>("idleRotorSpeed", "Idle Rotor Speed", &Helicopter::idleRotorSpeed, NComponentCodec::EditorPropertyKind::Float, false, 0, 60, 0.1),
            NComponentCodec::MakeComponentProperty<Helicopter>("takeoffRotorSpeed", "Takeoff Rotor Speed", &Helicopter::takeoffRotorSpeed, NComponentCodec::EditorPropertyKind::Float, false, 0, 120, 0.5),
            NComponentCodec::MakeComponentProperty<Helicopter>("spoolSeconds", "Spool Seconds", &Helicopter::spoolSeconds, NComponentCodec::EditorPropertyKind::Float, false, 0, 5, 0.05),
            NComponentCodec::MakeComponentProperty<Helicopter>("liftSeconds", "Lift Seconds", &Helicopter::liftSeconds, NComponentCodec::EditorPropertyKind::Float, false, 0.05, 8, 0.05),
            NComponentCodec::MakeComponentProperty<Helicopter>("liftHeight", "Lift Height", &Helicopter::liftHeight, NComponentCodec::EditorPropertyKind::Float, false, 0, 100, 0.5),
            NComponentCodec::MakeComponentProperty<Helicopter>("orbitCenterX", "Orbit Center X", &Helicopter::orbitCenterX, NComponentCodec::EditorPropertyKind::Float, false, -200, 200, 0.5),
            NComponentCodec::MakeComponentProperty<Helicopter>("orbitCenterZ", "Orbit Center Z", &Helicopter::orbitCenterZ, NComponentCodec::EditorPropertyKind::Float, false, -200, 200, 0.5),
            NComponentCodec::MakeComponentProperty<Helicopter>("orbitSeconds", "Orbit Seconds", &Helicopter::orbitSeconds, NComponentCodec::EditorPropertyKind::Float, false, 1, 30, 0.1),
            NComponentCodec::MakeComponentProperty<Helicopter>("orbitTurns", "Orbit Turns", &Helicopter::orbitTurns, NComponentCodec::EditorPropertyKind::Float, false, -3, 3, 0.05),
            NComponentCodec::MakeComponentProperty<Helicopter>("orbitRadiusEnd", "Orbit Radius End", &Helicopter::orbitRadiusEnd, NComponentCodec::EditorPropertyKind::Float, false, 0, 150, 0.5),
            NComponentCodec::MakeComponentProperty<Helicopter>("orbitClimb", "Orbit Climb", &Helicopter::orbitClimb, NComponentCodec::EditorPropertyKind::Float, false, 0, 150, 0.5),
            NComponentCodec::MakeComponentProperty<Helicopter>("bankAngle", "Bank Angle", &Helicopter::bankAngle, NComponentCodec::EditorPropertyKind::Float, false, 0, 45, 0.5),
            NComponentCodec::MakeComponentProperty<Helicopter>("departDistance", "Depart Distance", &Helicopter::departDistance, NComponentCodec::EditorPropertyKind::Float, false, 0, 500, 1),
            NComponentCodec::MakeComponentProperty<Helicopter>("departClimb", "Depart Climb", &Helicopter::departClimb, NComponentCodec::EditorPropertyKind::Float, false, 0, 150, 0.5),
            NComponentCodec::MakeComponentProperty<Helicopter>("evacuationSeconds", "Evacuation Seconds", &Helicopter::evacuationSeconds, NComponentCodec::EditorPropertyKind::Float, false, 1, 40, 0.1)
        });

    // 旋翼：挂在机身下的旋翼子实体上，本地轴自转（待机慢转、撤离加速）。
    NComponentCodec::RegisterComponentCodec<HelicopterRotor>(registry, "gameplay.helicopter_rotor", "HelicopterRotor",
        [](const HelicopterRotor& v) {
            return Json{{"axis", v.axis}, {"direction", v.direction}, {"speedScale", v.speedScale}};
        },
        [](HelicopterRotor& v, const Json& data) {
            if (!data.is_object()) return false;
            if (data.contains("axis"))
            {
                if (!data["axis"].is_number_integer()) return false;
                v.axis = data["axis"].get<int>();
            }
            auto read = [&data](const char* key, float& value) {
                if (!data.contains(key)) return true;
                if (!data[key].is_number()) return false;
                value = data[key].get<float>();
                return std::isfinite(value);
            };
            if (!read("direction", v.direction) || !read("speedScale", v.speedScale)) return false;
            return v.axis >= 0 && v.axis <= 2 && v.speedScale >= 0.0f;
        }, {}, {}, {}, 1, {
            NComponentCodec::MakeComponentProperty<HelicopterRotor>("axis", "Spin Axis", &HelicopterRotor::axis, NComponentCodec::EditorPropertyKind::Enumeration, false, 0, 2, 1,
                {{0, "X"}, {1, "Y"}, {2, "Z"}}),
            NComponentCodec::MakeComponentProperty<HelicopterRotor>("direction", "Direction", &HelicopterRotor::direction, NComponentCodec::EditorPropertyKind::Float, false, -1, 1, 0.1),
            NComponentCodec::MakeComponentProperty<HelicopterRotor>("speedScale", "Speed Scale", &HelicopterRotor::speedScale, NComponentCodec::EditorPropertyKind::Float, false, 0, 10, 0.1)
        });

    NComponentCodec::RegisterComponentCodec<EnemyAI>(registry, "gameplay.enemy_ai", "EnemyAI",
        [](const EnemyAI& ai) {
            return Json{
                {"enabled", ai.enabled}, {"visionRange", ai.visionRange},
                {"sightRange", ai.sightRange}, {"sightAngle", ai.sightAngle},
                {"loseSightTime", ai.loseSightTime}, {"attackRange", ai.attackRange},
                {"preferredRange", ai.preferredRange}, {"moveSpeed", ai.moveSpeed}, {"turnSpeed", ai.turnSpeed},
                {"alertSeconds", ai.alertSeconds}, {"fireInterval", ai.fireInterval},
                {"fireDamage", ai.fireDamage}, {"bulletSpreadDegrees", ai.bulletSpreadDegrees},
                {"staggerThreshold", ai.staggerThreshold}, {"staggerTime", ai.staggerTime},
                {"searchTime", ai.searchTime},
                {"patrolOffsetX", ai.patrolOffsetX}, {"patrolOffsetZ", ai.patrolOffsetZ},
                {"patrolWaitSeconds", ai.patrolWaitSeconds},
                {"isBoss", ai.isBoss}, {"phaseTwoHealthRatio", ai.phaseTwoHealthRatio}
            };
        },
        [](EnemyAI& ai, const Json& data) {
            if (!data.is_object()) return false;
            auto readFloat = [&data](const char* key, float& value, float minValue, float maxValue) {
                if (!data.contains(key)) return true;
                if (!data[key].is_number()) return false;
                const float v = data[key].get<float>();
                if (!std::isfinite(v) || v < minValue || v > maxValue) return false;
                value = v;
                return true;
            };
            auto readBool = [&data](const char* key, bool& value) {
                if (!data.contains(key)) return true;
                if (!data[key].is_boolean()) return false;
                value = data[key].get<bool>();
                return true;
            };
            if (!readBool("enabled", ai.enabled) || !readBool("isBoss", ai.isBoss)) return false;
            if (data.contains("fireDamage"))
            {
                if (!data["fireDamage"].is_number_integer()) return false;
                ai.fireDamage = data["fireDamage"].get<int>();
                if (ai.fireDamage < 0 || ai.fireDamage > 100000) return false;
            }
            if (!readFloat("visionRange", ai.visionRange, 0.0f, 500.0f)
                || !readFloat("sightRange", ai.sightRange, 0.0f, 500.0f)
                || !readFloat("sightAngle", ai.sightAngle, 0.0f, 180.0f)
                || !readFloat("loseSightTime", ai.loseSightTime, 0.0f, 60.0f)
                || !readFloat("attackRange", ai.attackRange, 0.0f, 500.0f)
                || !readFloat("preferredRange", ai.preferredRange, 0.0f, 500.0f)
                || !readFloat("moveSpeed", ai.moveSpeed, 0.0f, 50.0f)
                || !readFloat("turnSpeed", ai.turnSpeed, 0.0f, 3600.0f)
                || !readFloat("alertSeconds", ai.alertSeconds, 0.0f, 10.0f)
                || !readFloat("fireInterval", ai.fireInterval, 0.05f, 60.0f)
                || !readFloat("bulletSpreadDegrees", ai.bulletSpreadDegrees, 0.0f, 45.0f)
                || !readFloat("staggerThreshold", ai.staggerThreshold, 0.0f, 100000.0f)
                || !readFloat("staggerTime", ai.staggerTime, 0.0f, 10.0f)
                || !readFloat("searchTime", ai.searchTime, 0.0f, 120.0f)
                || !readFloat("patrolOffsetX", ai.patrolOffsetX, -500.0f, 500.0f)
                || !readFloat("patrolOffsetZ", ai.patrolOffsetZ, -500.0f, 500.0f)
                || !readFloat("patrolWaitSeconds", ai.patrolWaitSeconds, 0.0f, 60.0f)
                || !readFloat("phaseTwoHealthRatio", ai.phaseTwoHealthRatio, 0.0f, 1.0f))
                return false;

            // 运行时状态不序列化，读档后从头开始
            ai.state = EnemyAIState::Patrol;
            ai.target = Entity();
            ai.initialized = false;
            ai.home = glm::vec3(0.0f);
            ai.homeYaw = 0.0f;
            ai.stateTime = 0.0f;
            ai.fireCooldown = 0.0f;
            ai.lostSightTimer = 0.0f;
            ai.staggerDamage = 0.0f;
            ai.patrolWaitRemaining = 0.0f;
            ai.patrolTowardEnd = true;
            ai.hasLastSeen = false;
            ai.lastSeenPosition = glm::vec3(0.0f);
            ai.phase = 1;
            return true;
        }, {}, {}, {}, 1, {
            NComponentCodec::MakeComponentProperty<EnemyAI>("enabled", "Enabled", &EnemyAI::enabled, NComponentCodec::EditorPropertyKind::Boolean),
            NComponentCodec::MakeComponentProperty<EnemyAI>("visionRange", "Vision Range", &EnemyAI::visionRange, NComponentCodec::EditorPropertyKind::Float, false, 0, 500, 0.5),
            NComponentCodec::MakeComponentProperty<EnemyAI>("sightRange", "Sight Range", &EnemyAI::sightRange, NComponentCodec::EditorPropertyKind::Float, false, 0, 500, 0.5),
            NComponentCodec::MakeComponentProperty<EnemyAI>("sightAngle", "Sight Angle", &EnemyAI::sightAngle, NComponentCodec::EditorPropertyKind::Float, false, 0, 180, 1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("loseSightTime", "Lose Sight Time", &EnemyAI::loseSightTime, NComponentCodec::EditorPropertyKind::Float, false, 0, 60, 0.1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("attackRange", "Attack Range", &EnemyAI::attackRange, NComponentCodec::EditorPropertyKind::Float, false, 0, 500, 0.5),
            NComponentCodec::MakeComponentProperty<EnemyAI>("preferredRange", "Preferred Range", &EnemyAI::preferredRange, NComponentCodec::EditorPropertyKind::Float, false, 0, 500, 0.5),
            NComponentCodec::MakeComponentProperty<EnemyAI>("moveSpeed", "Move Speed", &EnemyAI::moveSpeed, NComponentCodec::EditorPropertyKind::Float, false, 0, 50, 0.1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("turnSpeed", "Turn Speed", &EnemyAI::turnSpeed, NComponentCodec::EditorPropertyKind::Float, false, 0, 3600, 5),
            NComponentCodec::MakeComponentProperty<EnemyAI>("alertSeconds", "Alert Seconds", &EnemyAI::alertSeconds, NComponentCodec::EditorPropertyKind::Float, false, 0, 10, 0.05),
            NComponentCodec::MakeComponentProperty<EnemyAI>("fireInterval", "Fire Interval", &EnemyAI::fireInterval, NComponentCodec::EditorPropertyKind::Float, false, 0.05, 60, 0.05),
            NComponentCodec::MakeComponentProperty<EnemyAI>("fireDamage", "Fire Damage", &EnemyAI::fireDamage, NComponentCodec::EditorPropertyKind::Integer, false, 0, 100000, 1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("bulletSpreadDegrees", "Bullet Spread", &EnemyAI::bulletSpreadDegrees, NComponentCodec::EditorPropertyKind::Float, false, 0, 45, 0.1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("staggerThreshold", "Stagger Threshold", &EnemyAI::staggerThreshold, NComponentCodec::EditorPropertyKind::Float, false, 0, 100000, 1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("staggerTime", "Stagger Time", &EnemyAI::staggerTime, NComponentCodec::EditorPropertyKind::Float, false, 0, 10, 0.05),
            NComponentCodec::MakeComponentProperty<EnemyAI>("searchTime", "Search Time", &EnemyAI::searchTime, NComponentCodec::EditorPropertyKind::Float, false, 0, 120, 0.5),
            NComponentCodec::MakeComponentProperty<EnemyAI>("patrolOffsetX", "Patrol Offset X", &EnemyAI::patrolOffsetX, NComponentCodec::EditorPropertyKind::Float, false, -500, 500, 0.1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("patrolOffsetZ", "Patrol Offset Z", &EnemyAI::patrolOffsetZ, NComponentCodec::EditorPropertyKind::Float, false, -500, 500, 0.1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("patrolWaitSeconds", "Patrol Wait Seconds", &EnemyAI::patrolWaitSeconds, NComponentCodec::EditorPropertyKind::Float, false, 0, 60, 0.1),
            NComponentCodec::MakeComponentProperty<EnemyAI>("isBoss", "Is Boss", &EnemyAI::isBoss, NComponentCodec::EditorPropertyKind::Boolean),
            NComponentCodec::MakeComponentProperty<EnemyAI>("phaseTwoHealthRatio", "Phase Two Health Ratio", &EnemyAI::phaseTwoHealthRatio, NComponentCodec::EditorPropertyKind::Float, false, 0, 1, 0.05)
        });
}

static void RegisterGamePlayModuleSystems(World& world, const NComponentCodec::EngineModuleContext& context)
{
    // These are module-owned priorities. The Engine enum only supplies
    // scheduling anchors; project systems choose positions relative to them.
    constexpr int movementPriority = ToSystemPriority(EngineSystemPriority::Input) - 500;
    // 武器在 postUpdate 且优先级低于 CameraFollow：相机本帧朝向已写出，射线瞄准不滞后一帧
    constexpr int weaponPriority = ToSystemPriority(EngineSystemPriority::CameraFollow) - 100;
    constexpr int hudPriority = ToSystemPriority(EngineSystemPriority::CameraFollow) - 150;
    constexpr int feedbackPriority = ToSystemPriority(EngineSystemPriority::CameraFollow) - 160;
    constexpr int fallProtectionPriority = ToSystemPriority(EngineSystemPriority::Physics) + 50;

    auto& movement = world.registerSystem<MovementSystem>();
    auto& health = world.registerSystem<HealthSystem>();
    auto& cameraFollow = world.registerSystem<CameraFollowSystem>();
    auto& enemy = world.registerSystem<EnemySystem>();
    auto& weapon = world.registerSystem<WeaponSystem>();
    auto& hud = world.registerSystem<HudSystem>();
    auto& feedback = world.registerSystem<FeedbackSystem>();
    // 敌人 AI 在 update 阶段、物理固定步进之前写移动意图 / 开火
    constexpr int enemyAIPriority = ToSystemPriority(EngineSystemPriority::Physics) + 250;
    auto& enemyAI = world.registerSystem<EnemyAISystem>();
    // 玩家受击镜头震动：postUpdate 排在 CameraFollowSystem 之后叠加偏移
    constexpr int cameraShakePriority = ToSystemPriority(EngineSystemPriority::CameraFollow) - 50;
    auto& cameraShake = world.registerSystem<CameraShakeSystem>();
    // 跌落保护：所有宿主（编辑器 Play 与 Game）都启用
    auto& fallProtection = world.registerSystem<FallProtectionSystem>();

    world.registerSystem<CharacterStateSystem>(movementPriority - 100);
    movement.setPriority(movementPriority);
    weapon.setPriority(weaponPriority);
    hud.setPriority(hudPriority);
    feedback.setPriority(feedbackPriority);
    cameraFollow.setPriority(ToSystemPriority(EngineSystemPriority::CameraFollow));
    enemyAI.setPriority(enemyAIPriority);
    cameraShake.setPriority(cameraShakePriority);
    fallProtection.setPriority(fallProtectionPriority);

    // 运行时创建第一人称玩家、相机与 UI 路由状态；编辑器 Play 模式和 Game 宿主都要跑，
    // 否则编辑器 Play 时路由从未初始化，所有 UIView 文档都按默认可见叠在一起、按钮回调也不生效。
    // 编辑器编辑态不调用系统 update，不会走到这里，场景实体不会被改动。
    // 优先级排在 UIViewSystem（Render + 100）之后、RenderSystem（Render）之前：
    // 首帧就能拿到已加载的 UI 文档实例，在渲染收集前把菜单/暂停界面的显隐定下来。
    auto& demoBootstrap = world.registerSystem<DemoBootstrapSystem>(ToSystemPriority(EngineSystemPriority::Render) + 75);
    world.registerSystem<DemoFlowSystem>(ToSystemPriority(EngineSystemPriority::Render) + 65);
    // 直升机在 DemoFlow 之后读阶段（同帧响应进入 Evacuation），在 Cutscene 之前更新机身位姿供镜头读取
    auto& helicopter = world.registerSystem<HelicopterSystem>(ToSystemPriority(EngineSystemPriority::Render) + 62);
    // 过场镜头在 DemoFlow / Helicopter 之后读阶段与机身位姿，渲染收集之前切主相机
    world.registerSystem<CutsceneSystem>(ToSystemPriority(EngineSystemPriority::Render) + 60);
}

namespace
{
    const NComponentCodec::ModuleHostServices* g_hostServices = nullptr;
}

static void InitializeGamePlayModule(const NComponentCodec::EngineModuleContext& context)
{
    auto* services = static_cast<NComponentCodec::ModuleHostServices*>(context.hostServices);
    if (!services || !services->registerMessageHandler || !services->postMessage
        || !services->sendMessage || !services->requestSceneChange)
        return;   // 宿主没开 UI 服务：静默降级，模块其它功能照常

    g_hostServices = services;
    // 资产解析族即使 UI 服务没开也可以单独提供；这里和 UiRouter 一起绑定，供枪械模型/骨骼动画加载用
    AssetHelper::SetHostServices(services);

    UiRouter& uiRouter = GetUiRouter();
    uiRouter.SetHostServices(services);
    uiRouter.Register(*services, context.moduleId);

    UserSettings& settings = GetUserSettings();
    settings.Load();
    settings.Apply(*services);
}

HY_ENGINE_MODULE_EXPORT const NComponentCodec::EngineModuleAPI* GetEngineModuleAPI(uint32_t requestedApiVersion)
{
    static const NComponentCodec::EngineModuleAPI api{
        NComponentCodec::EngineModuleApiVersion,
        "hy.gameplay",
        &RegisterGamePlayCodecs,
        &InitializeGamePlayModule,
        &RegisterGamePlayModuleSystems,
        nullptr
    };
    return requestedApiVersion == api.apiVersion ? &api : nullptr;
}
