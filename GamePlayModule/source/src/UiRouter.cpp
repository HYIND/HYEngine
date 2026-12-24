#include "UiRouter.h"

#include "Components/CameraComponent.h"
#include "Components/Controller.h"
#include "Components/UIView.h"
#include "ECSCore/World.h"
#include "Input/EngineKey.h"
#include "SceneCodec/ModuleHostServices.h"
#include "UI/EngineCommands.h"
#include "UI/MessageBus.h"
#include "UI/UiDom.h"
#include "UI/UiTypes.h"
#include "UserSettings.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace
{
	// 场景资源在工程资产库里的路径（与 .project 里登记的 path 一致）。
	const char* const kMenuScene = "Scene\\menu.scene";
	const char* const kGameScene = "Scene\\street_demo.scene";

	const char* const kCommands[] = {
		"flow.restart", "flow.menu",
		"menu.start_game", "menu.open_settings", "menu.quit",
		"pause.resume", "pause.open_settings", "pause.back_to_menu", "pause.quit",
		"settings.tab_video", "settings.tab_audio", "settings.tab_game", "settings.back",
		"settings.fps", "settings.master_volume", "settings.music_volume", "settings.sound_volume",
		"settings.mouse_sensitivity", "settings.fov",
	};
}

UiRouter& GetUiRouter()
{
	static UiRouter router;
	return router;
}

const char* UiRouter::ViewName(Screen screen)
{
	switch (screen)
	{
	case Screen::MainMenu: return "MainMenu";
	case Screen::Settings: return "Settings";
	case Screen::PauseMenu: return "PauseMenu";
	}
	return "";
}

void UiRouter::Register(UI::MessageBus& bus, const std::string& moduleId)
{
	for (const char* command : kCommands)
	{
		bus.RegisterUiCommand(moduleId, command,
			[this](const UI::UiEvent& event, World& world) { Handle(event, world); });
	}

	// ESC 等按键由引擎广播状态变化事件，DLL 自己决定语义；宿主不参与解释。
	bus.Register(moduleId, UI::EngineEvents::KeyState,
		[this](const UI::Message& message, World& world) { OnKeyState(message, world); });
}

bool UiRouter::HasView(World& world, Screen screen) const
{
	const std::string name = ViewName(screen);
	for (Entity entity : world.getEntitiesWith<UIView>())
	{
		const UIView* view = world.tryGetComponent<UIView>(entity);
		if (view && view->viewName == name)
			return true;
	}
	return false;
}

bool UiRouter::ViewsReady(World& world) const
{
	for (Entity entity : world.getEntitiesWith<UIView>())
	{
		const UIViewRuntime* runtime = world.tryGetComponent<UIViewRuntime>(entity);
		if (!runtime)
			return false;
		if (runtime->faulted)
			continue;
		if (!runtime->instance)
			return false;
	}
	return true;
}

void UiRouter::OnWorldStarted(World& world)
{
	m_inMenu = HasView(world, Screen::MainMenu);
	m_paused = false;
	m_flowFinished = false;
	m_settingsOpen = false;
	m_activeTab = 0;
	m_visibilityPending = true;
	m_sceneChangePending = false;

	// 切场景/重新进关时恢复逻辑与输入默认状态，避免上一个场景残留的暂停缩放/请求带进来。
	ApplyInputMode(m_inMenu ? InputMode::Menu : InputMode::Gameplay);
	Update(world);
}

void UiRouter::Update(World& world)
{
	if (!m_visibilityPending)
		return;
	if (!ViewsReady(world))
		return;

	ApplyVisibility(world);
	if (m_settingsOpen)
	{
		SyncSettingsValues(world);
		ApplySettingsTab(world);
	}
	m_visibilityPending = false;
}

void UiRouter::ApplyVisibility(World& world) const
{
	const bool showSettings = m_settingsOpen;
	const bool showMain = m_inMenu && !showSettings;
	const bool showPause = !m_inMenu && m_paused && !showSettings;

	auto apply = [&](Screen screen, bool visible)
	{
		UI::Doc doc = UI::FindDoc(world, ViewName(screen));
		if (!doc.Valid())
			return;
		UI::Element root = doc.Get("Root");
		if (root.Valid())
			root.SetVisible(visible);
	};

	if (HasView(world, Screen::MainMenu))
		apply(Screen::MainMenu, showMain);
	if (HasView(world, Screen::PauseMenu))
		apply(Screen::PauseMenu, showPause);
	if (HasView(world, Screen::Settings))
		apply(Screen::Settings, showSettings);

	// HUD 是运行时创建的视图：菜单/暂停/设置/过场打开时藏起来，回到游戏再显示。
	if (UI::Doc hud = UI::FindDoc(world, "Hud"); hud.Valid())
	{
		if (UI::Element root = hud.Get("Root"); root.Valid())
			root.SetVisible(!m_inMenu && !showSettings && !showPause && m_inputMode != InputMode::Cutscene);
	}
}

void UiRouter::ApplySettingsTab(World& world) const
{
	UI::Doc doc = UI::FindDoc(world, ViewName(Screen::Settings));
	if (!doc.Valid())
		return;

	doc.Get("VideoPanel").SetVisible(m_activeTab == 0);
	doc.Get("AudioPanel").SetVisible(m_activeTab == 1);
	doc.Get("GamePanel").SetVisible(m_activeTab == 2);
}

void UiRouter::SyncSettingsValues(World& world) const
{
	UI::Doc doc = UI::FindDoc(world, ViewName(Screen::Settings));
	if (!doc.Valid())
		return;

	const UserSettings& settings = GetUserSettings();
	doc.Get("FpsCombo").SetValue(static_cast<float>(settings.TargetFps()));
	doc.Get("MasterVolume").SetValue(static_cast<float>(settings.MasterVolume()));
	doc.Get("MusicVolume").SetValue(static_cast<float>(settings.MusicVolume()));
	doc.Get("SoundVolume").SetValue(static_cast<float>(settings.SfxVolume()));
	doc.Get("MouseSensitivity").SetValue(settings.MouseSensitivity());
	doc.Get("CameraFov").SetValue(static_cast<float>(settings.CameraFov()));
}

void UiRouter::ApplyGameplaySettings(World& world) const
{
	const UserSettings& settings = GetUserSettings();

	for (Entity entity : world.getEntitiesWith<Controller>())
	{
		if (Controller* controller = world.tryGetComponent<Controller>(entity))
			controller->mouseSensitivity = settings.MouseSensitivity();
	}

	const Entity camera = world.GetMainCameraEntity();
	if (camera)
	{
		if (CameraComponent* cameraComponent = world.tryGetComponent<CameraComponent>(camera))
			cameraComponent->fov = static_cast<float>(settings.CameraFov());
	}
}

bool UiRouter::ApplyAndSaveSettings() const
{
	UserSettings& settings = GetUserSettings();
	if (m_services)
		settings.Apply(*m_services);
	return settings.Save();
}

void UiRouter::Pause(World& world)
{
	m_paused = true;
	ApplyVisibility(world);
	ApplyInputMode(InputMode::Pause);
}

void UiRouter::Resume(World& world)
{
	m_paused = false;
	m_settingsOpen = false;
	ApplyVisibility(world);
	ApplyInputMode(InputMode::Gameplay);
}

void UiRouter::OpenSettings(World& world)
{
	if (!HasView(world, Screen::Settings))
		return;

	m_settingsOpen = true;
	m_activeTab = 0;
	ApplyVisibility(world);
	SyncSettingsValues(world);
	ApplySettingsTab(world);
}

void UiRouter::CloseSettings(World& world)
{
	m_settingsOpen = false;
	ApplyVisibility(world);
}

void UiRouter::SelectSettingsTab(World& world, int tab)
{
	m_activeTab = tab;
	ApplySettingsTab(world);
}

void UiRouter::SetCutsceneMode(World& world, bool active)
{
	// 菜单 / 暂停 / 结算期间不切过场状态，避免覆盖当前输入模式
	if (m_inMenu || m_paused || m_flowFinished)
		return;
	if (active == (m_inputMode == InputMode::Cutscene))
		return;
	ApplyInputMode(active ? InputMode::Cutscene : InputMode::Gameplay);
	ApplyVisibility(world);
}

void UiRouter::ShowFlowResult(World& world)
{
	m_flowFinished = true;
	m_paused = true;
	m_settingsOpen = false;
	if (UI::Doc hud = UI::FindDoc(world, "Hud"); hud.Valid())
	{
		UI::Element root = hud.Get("Root");
		if (root.Valid()) root.SetVisible(false);
	}
	ApplyInputMode(InputMode::Pause);
}

void UiRouter::OnKeyState(const UI::Message& message, World& world)
{
	if (message.GetInteger("key") == static_cast<int64_t>(EngineKey::Escape) && message.GetFlag("down"))
		OnEscape(world);
}

void UiRouter::OnEscape(World& world)
{
	if (m_flowFinished)
		return;
	if (m_inputMode == InputMode::Cutscene)
		return;
	if (m_inMenu)
	{
		if (m_settingsOpen)
			CloseSettings(world);
		return;
	}

	if (m_settingsOpen)
	{
		// 暂停中打开的设置：ESC 先回暂停菜单（保持暂停）
		CloseSettings(world);
		return;
	}

	if (m_paused)
		Resume(world);
	else
		Pause(world);
}

void UiRouter::Handle(const UI::UiEvent& event, World& world)
{
	const std::string& command = event.command;

	if (command == "flow.restart" || command == "flow.menu")
	{
		if (m_flowFinished && !m_sceneChangePending)
		{
			m_sceneChangePending = true;
			ApplyInputMode(InputMode::Menu);
			RequestSceneChange(command == "flow.restart" ? kGameScene : kMenuScene);
		}
		return;
	}

	// ---- 主菜单 ----
	if (command == "menu.start_game")
	{
		if (m_inMenu && !m_sceneChangePending)
		{
			m_sceneChangePending = true;
			RequestSceneChange(kGameScene);
		}
		return;
	}
	if (command == "menu.open_settings")
	{
		if (m_inMenu)
			OpenSettings(world);
		return;
	}
	if (command == "menu.quit")
	{
		RequestQuit();
		return;
	}

	// ---- 暂停菜单 ----
	if (m_flowFinished)
		return;

	if (command == "pause.resume")
	{
		if (!m_inMenu && m_paused)
			Resume(world);
		return;
	}
	if (command == "pause.open_settings")
	{
		if (!m_inMenu && m_paused)
			OpenSettings(world);
		return;
	}
	if (command == "pause.back_to_menu")
	{
		if (m_inMenu || m_sceneChangePending)
			return;

		// 先恢复时间缩放/输入请求再切场景：新世界会继承宿主记录的时间缩放，
		// 若带着 0 切过去，主菜单场景的逻辑时间也不会推进。
		m_sceneChangePending = true;
		m_paused = false;
		m_settingsOpen = false;
		ApplyVisibility(world);
		ApplyInputMode(InputMode::Menu);
		RequestSceneChange(kMenuScene);
		return;
	}
	if (command == "pause.quit")
	{
		RequestQuit();
		return;
	}

	// ---- 设置 ----
	if (command == "settings.tab_video")
	{
		if (m_settingsOpen)
			SelectSettingsTab(world, 0);
		return;
	}
	if (command == "settings.tab_audio")
	{
		if (m_settingsOpen)
			SelectSettingsTab(world, 1);
		return;
	}
	if (command == "settings.tab_game")
	{
		if (m_settingsOpen)
			SelectSettingsTab(world, 2);
		return;
	}
	if (command == "settings.back")
	{
		if (m_settingsOpen)
			CloseSettings(world);
		return;
	}

	UserSettings& settings = GetUserSettings();

	if (command == "settings.fps")
	{
		settings.SetTargetFps(static_cast<int>(std::lround(event.value)));
		ApplyAndSaveSettings();
		return;
	}
	if (command == "settings.master_volume")
	{
		settings.SetMasterVolume(static_cast<int>(std::lround(event.value)));
		ApplyAndSaveSettings();
		return;
	}
	if (command == "settings.music_volume")
	{
		settings.SetMusicVolume(static_cast<int>(std::lround(event.value)));
		ApplyAndSaveSettings();
		return;
	}
	if (command == "settings.sound_volume")
	{
		settings.SetSfxVolume(static_cast<int>(std::lround(event.value)));
		ApplyAndSaveSettings();
		return;
	}
	if (command == "settings.mouse_sensitivity")
	{
		settings.SetMouseSensitivity(event.value);
		ApplyGameplaySettings(world);
		ApplyAndSaveSettings();
		return;
	}
	if (command == "settings.fov")
	{
		settings.SetCameraFov(static_cast<int>(std::lround(event.value)));
		ApplyGameplaySettings(world);
		ApplyAndSaveSettings();
		return;
	}
}

void UiRouter::SetTimeScale(float scale) const
{
	if (m_services && m_services->setWorldTimeScale)
		m_services->setWorldTimeScale(m_services->serviceOwner, scale);
}

void UiRouter::ApplyInputMode(InputMode mode)
{
	m_inputMode = mode;
	if (!m_services)
		return;

	const bool inGame = mode == InputMode::Gameplay;
	const bool cutscene = mode == InputMode::Cutscene;
	const bool uiInput = mode == InputMode::Menu || mode == InputMode::Pause;
	const bool inputEnabled = mode != InputMode::Cutscene;

	// 过场镜头需要锁定鼠标（像游玩一样捕获），但玩法输入关闭。
	// 请求族由宿主裁决；菜单态保持鼠标输入开启，UI 命中由引擎侧开关控制。
	if (m_services->requestCursorCaptured)
		m_services->requestCursorCaptured(m_services->serviceOwner, inGame || cutscene);
	if (m_services->requestInputEnabled)
		m_services->requestInputEnabled(m_services->serviceOwner, inputEnabled);
	if (m_services->messageBus)
		m_services->messageBus->Post(UI::EngineCommands::MakeUiInputEnabled(uiInput));

	SetTimeScale(mode == InputMode::Pause ? 0.0f : 1.0f);
}

void UiRouter::RequestSceneChange(const char* sceneAsset) const
{
	if (m_services && m_services->requestSceneChange && sceneAsset)
		m_services->requestSceneChange(m_services->serviceOwner, sceneAsset);
}

void UiRouter::RequestQuit() const
{
	if (m_services && m_services->requestQuit)
		m_services->requestQuit(m_services->serviceOwner);
}
