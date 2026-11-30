#include "Systems/TetrisSystem.h"
#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "CommonSystems.h"
#include "Systems/ScriptSystem.h"
#include "UI/UiDom.h"
#include "Factory/ParticleEmitterFactory.h"
#include "Audio/Systems/AudioSystem.h"


void TetrisModule::Register(sol::state_view lua, sol::usertype<Entity>& entityType)
{
	sol::table Tetris = lua["Tetris"].get_or_create<sol::table>();

	// ---- UI 桥：脚本按视图名 + 节点名改界面（C++ 侧同款用法见 UiRouter）----
	// viewName 是实体上 engine.uiview 的 viewName（本项目场景里是 "GameUI"）
	Tetris.set_function("set_ui_text",
		[this](const std::string& viewName, const std::string& nodeName, const std::string& text) -> bool {
			if (!_world)
				return false;
			UI::Doc doc = UI::FindDoc(*_world, viewName);
			if (!doc.Valid())
				return false;
			doc.Get(nodeName).SetText(text);
			return true;
		});

	Tetris.set_function("set_ui_visible",
		[this](const std::string& viewName, const std::string& nodeName, bool visible) -> bool {
			if (!_world)
				return false;
			UI::Doc doc = UI::FindDoc(*_world, viewName);
			if (!doc.Valid())
				return false;
			doc.Get(nodeName).SetVisible(visible);
			return true;
		});

	// ---- 整行消除特效：粒子沿 width 宽度整行出生、向外飞散 + 上抛弧线 ----
	// position 传行中心，width 用世界单位（俄罗斯方块棋盘宽 10），scale 控制规模
	Tetris.set_function("clear_row_fx",
		[this](const glm::vec3& position, const glm::vec3& color, float width, const sol::optional<float>& scale) -> bool {
			if (!_world)
				return false;
			ParticleEmitterFactory::CreateClearRowEmitter(*_world, position, color, width, scale.value_or(1.0f));
			return true;
		});

	// ---- 一次性音效：reference 支持资产路径或 GUID（resolver 双解析），音效配置在 Lua 侧，换资产改 Lua 不改 C++ ----
	Tetris.set_function("play_sfx",
		[this](const std::string& reference, const sol::optional<float>& volume, const sol::optional<float>& pitch) -> bool {
			if (!_world || reference.empty())
				return false;
			auto* audioSystem = _world->getSystem<AudioSystem>();
			if (!audioSystem)
				return false;
			return audioSystem->PlayOneShot(reference, (AudioChannelID)AudioChannelDef::SoundEffects_Channel,
				volume.value_or(1.0f), pitch.value_or(1.0f));
		});
}

void TetrisSystem::onAttach(World& world)
{
	if (auto scriptSystem = world.getSystem<ScriptSystem>())
		scriptSystem->RegisterScriptModule("TetrisModule", std::make_unique<TetrisModule>(&world));
}

void TetrisSystem::update(float deltaTime)
{}
