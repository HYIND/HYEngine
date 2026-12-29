#include "UiRouter.h"

#include "Components/CameraComponent.h"
#include "Components/Controller.h"
#include "Components/UIView.h"
#include "ECSCore/World.h"
#include "Input/EngineKey.h"
#include "SceneCodec/ModuleHostServices.h"
#include "UI/EngineCommands.h"
#include "UI/UiDom.h"
#include "UI/UiTypes.h"
#include "UserSettings.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <windows.h>

#include <nlohmann/json.hpp>

namespace
{
	// 场景资源在工程资产库里的路径（与 .project 里登记的 path 一致）。
	const char* const kMenuScene = "Scene\\menu.scene";
	const char* const kGameScene = "Scene\\cyber_street.scene";
	const char* const kTransitionUi = "UI\\transition_loading.ui";

	const char* const kCommands[] = {
		"flow.restart", "flow.menu",
		"menu.start_game", "menu.open_settings", "menu.quit",
		"pause.resume", "pause.open_settings", "pause.back_to_menu", "pause.quit",
		"settings.tab_video", "settings.tab_audio", "settings.tab_game", "settings.back",
		"settings.fps", "settings.master_volume", "settings.music_volume", "settings.sound_volume",
		"settings.mouse_sensitivity", "settings.fov", "settings.ads_mode",
		"settings.display_mode", "settings.resolution",
		"settings.bloom", "settings.ssr", "settings.ssgi", "settings.ddgi", "settings.rtr", "settings.rtgi",
		"settings.volume_light", "settings.fxaa",
	};

	std::wstring GetCurrentDisplayDevice()
	{
		MONITORINFOEXW info{};
		info.cbSize = sizeof(info);
		const HMONITOR monitor = ::MonitorFromWindow(::GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
		return ::GetMonitorInfoW(monitor, &info) ? std::wstring(info.szDevice) : std::wstring();
	}

	std::pair<int, int> GetDesktopResolution()
	{
		DEVMODEW dm{};
		dm.dmSize = sizeof(dm);
		const std::wstring device = GetCurrentDisplayDevice();
		if (::EnumDisplaySettingsW(device.empty() ? nullptr : device.c_str(), ENUM_CURRENT_SETTINGS, &dm))
			return { static_cast<int>(dm.dmPelsWidth), static_cast<int>(dm.dmPelsHeight) };
		return { 1600, 900 };
	}

	// 以当前显示器原生分辨率为基准，筛选系统支持的同宽高比档位（不小于原生一半），
	// 去掉近似重复项并按宽/高降序；换屏或 4K/超宽屏都能自动适配。
	std::vector<std::pair<int, int>> EnumerateDisplayResolutions()
	{
		const auto desktop = GetDesktopResolution();
		const float nativeAspect = static_cast<float>(desktop.first) / static_cast<float>(desktop.second);
		const int minWidth = std::min(desktop.first, std::max(1280, desktop.first / 2));
		const int minHeight = std::min(desktop.second, std::max(720, desktop.second / 2));

		const std::wstring device = GetCurrentDisplayDevice();
		const wchar_t* deviceName = device.empty() ? nullptr : device.c_str();
		std::vector<std::pair<int, int>> modes;
		DEVMODEW dm{};
		dm.dmSize = sizeof(dm);
		for (DWORD i = 0; ::EnumDisplaySettingsW(deviceName, i, &dm); ++i)
		{
			const int w = static_cast<int>(dm.dmPelsWidth);
			const int h = static_cast<int>(dm.dmPelsHeight);
			if (w < minWidth || h < minHeight || w > desktop.first || h > desktop.second)
				continue;
			const float aspect = static_cast<float>(w) / static_cast<float>(h);
			if (std::abs(aspect - nativeAspect) / nativeAspect > 0.02f)
				continue;
			modes.emplace_back(w, h);
		}
		std::sort(modes.begin(), modes.end(), [](const auto& a, const auto& b) {
			return a.first != b.first ? a.first > b.first : a.second > b.second;
		});
		// 宽高各相差不到 5% 的近似模式（如 1366×768 与 1360×768）只保留较大的一档
		std::vector<std::pair<int, int>> filtered;
		for (const auto& mode : modes)
		{
			const bool nearDuplicate = std::any_of(filtered.begin(), filtered.end(), [&mode](const auto& kept) {
				return std::abs(kept.first - mode.first) < kept.first * 0.05f
					&& std::abs(kept.second - mode.second) < kept.second * 0.05f;
			});
			if (!nearDuplicate)
				filtered.push_back(mode);
		}
		// 原生分辨率始终排首位（枚举表缺失时也保证有一项可选）
		if (filtered.empty() || filtered.front() != desktop)
		{
			auto it = std::find(filtered.begin(), filtered.end(), desktop);
			if (it != filtered.end())
				filtered.erase(it);
			filtered.insert(filtered.begin(), desktop);
		}
		return filtered;
	}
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

void UiRouter::Register(const NComponentCodec::ModuleHostServices& services, const std::string& moduleId)
{
	if (!services.registerMessageHandler)
		return;
	for (const char* command : kCommands)
		services.registerMessageHandler(services.serviceOwner, moduleId.c_str(), command, this, &UiRouter::OnUiCommand);

	// ESC 等按键由引擎广播状态变化事件，DLL 自己决定语义；宿主不参与解释。
	services.registerMessageHandler(services.serviceOwner, moduleId.c_str(), UI::EngineEvents::KeyState,
		this, &UiRouter::OnKeyStateMessage);
	// 场景加载完（引擎已应用场景自身的 RenderOption）后，重新套用玩家保存的渲染开关。
	services.registerMessageHandler(services.serviceOwner, moduleId.c_str(), UI::EngineEvents::SceneLoaded,
		this, &UiRouter::OnSceneLoadedMessage);
}

void UiRouter::OnUiCommand(void* handlerOwner, const UI::Message& source, UI::Message&, World& world)
{
	if (auto* router = static_cast<UiRouter*>(handlerOwner))
		router->Handle(UI::ToUiEvent(source), world);
}

void UiRouter::OnKeyStateMessage(void* handlerOwner, const UI::Message& source, UI::Message&, World& world)
{
	if (auto* router = static_cast<UiRouter*>(handlerOwner))
		router->OnKeyState(source, world);
}

void UiRouter::OnSceneLoadedMessage(void* handlerOwner, const UI::Message&, UI::Message&, World&)
{
	if (auto* router = static_cast<UiRouter*>(handlerOwner))
	{
		// 这一条消息是在 Pump 派发上下文里执行的，可以同步 Send 渲染设置命令。
		router->m_sceneChangePending = false;
		if (router->m_services)
		{
			UserSettings& settings = GetUserSettings();
			// 先记下场景自身的原始开关作为基线，再套用玩家覆盖与优先级收敛。
			settings.CaptureSceneRenderBaseline(*router->m_services);
			settings.ApplySetting3D(*router->m_services);
		}
	}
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

bool UiRouter::GameplayInputBlocked() const
{
	return m_inputMode != InputMode::Gameplay || m_inMenu || m_paused || m_settingsOpen || m_flowFinished;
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
	m_openingActive = false;
	m_settingsOpen = false;
	m_activeTab = 0;
	m_visibilityPending = true;
	m_sceneChangePending = false;
	// 新场景一律从干净输入开始；旧场景残留的 UI 点击抑制不能带到新关卡。
	m_suppressFireUntilRelease = false;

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
		const bool showDocument = !m_inMenu && !showSettings && !showPause;
		if (UI::Element root = hud.Get("Root"); root.Valid())
			root.SetVisible(showDocument);
		if (UI::Element gameplay = hud.Get("GameplayLayer"); gameplay.Valid())
			gameplay.SetVisible(showDocument && m_inputMode != InputMode::Cutscene);
		if (UI::Element opening = hud.Get("OpeningLayer"); opening.Valid())
			opening.SetVisible(showDocument && m_openingActive);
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
	doc.Get("AdsModeCombo").SetValue(static_cast<float>(settings.AdsMode()));
	doc.Get("DisplayModeCombo").SetValue(static_cast<float>(settings.DisplayMode()));
	// 无边框全屏跟随显示器原生分辨率，此时分辨率选择置灰
	doc.Get("ResolutionCombo").SetEnabled(settings.DisplayMode() == 0);

	// 分辨率选项运行时按当前显示器能力填充，选中值用列表下标
	m_resolutionOptions = EnumerateDisplayResolutions();
	std::vector<UI::UiOption> resolutionOptions;
	resolutionOptions.reserve(m_resolutionOptions.size());
	int resolutionIndex = -1;
	for (size_t i = 0; i < m_resolutionOptions.size(); ++i)
	{
		const auto [w, h] = m_resolutionOptions[i];
		UI::UiOption option;
		option.text = std::to_string(w) + "×" + std::to_string(h) + (i == 0 ? "（原生）" : "");
		option.value = static_cast<int>(i);
		resolutionOptions.push_back(std::move(option));
		if (w == settings.ResolutionWidth() && h == settings.ResolutionHeight())
			resolutionIndex = static_cast<int>(i);
	}
	doc.Get("ResolutionCombo").SetOptions(std::move(resolutionOptions));

	if (resolutionIndex < 0 && !m_resolutionOptions.empty())
	{
		// 旧配置或换屏后分辨率不在当前显示器支持列表里：回退到桌面原生并同步回设置
		const auto desktop = GetDesktopResolution();
		GetUserSettings().SetResolution(desktop.first, desktop.second);
		for (size_t i = 0; i < m_resolutionOptions.size(); ++i)
		{
			if (m_resolutionOptions[i] == desktop)
			{
				resolutionIndex = static_cast<int>(i);
				break;
			}
		}
		if (resolutionIndex < 0)
			resolutionIndex = 0;
	}
	doc.Get("ResolutionCombo").SetValue(static_cast<float>(resolutionIndex));

	// 开关显示只看「玩家请求态」（场景基线 + 玩家覆盖），不回读引擎生效态：
	// 引擎里的值已经被优先级收敛过，拿它回显会把被压掉的场景开关显示成关闭。
	const UserSettings::RenderSwitchState requested = settings.RequestedRenderSwitches();

	// 置灰规则只取决于请求态里更高优先级是否开启，置灰不改勾选值、不改玩家保存的选择：
	// 反射 RTR > SSR；间接光 RTGI > DDGI > SSGI（RTGI 开 → DDGI/SSGI 灰；DDGI 开 → SSGI 灰）。
	doc.Get("BloomToggle").SetToggled(requested.bloom);
	doc.Get("SSRToggle").SetToggled(requested.ssr);
	doc.Get("SSRToggle").SetEnabled(!requested.rtr);
	doc.Get("RTRToggle").SetToggled(requested.rtr);
	doc.Get("SSGIToggle").SetToggled(requested.ssgi);
	doc.Get("SSGIToggle").SetEnabled(!requested.ddgi && !requested.rtgi);
	doc.Get("DDGIToggle").SetToggled(requested.ddgi);
	doc.Get("DDGIToggle").SetEnabled(!requested.rtgi);
	doc.Get("RTGIToggle").SetToggled(requested.rtgi);
	doc.Get("VolumeLightToggle").SetToggled(requested.volumeLight);
	doc.Get("FXAACombo").SetValue(static_cast<float>(requested.fxaaMode));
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
	// 点“继续游戏”的那次左键可能还按着，或输入帧里还冻结着按下状态：
	// 先挂起开火，等 WeaponSystem 看到左键松开后再放行。
	m_suppressFireUntilRelease = true;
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
	// 过场结束回到玩法：过场中残留/按住的左键先按到松开为止，不立刻开火。
	if (!active)
		m_suppressFireUntilRelease = true;
	m_visibilityPending = true;
	ApplyVisibility(world);
}

void UiRouter::SetOpeningMode(World& world, bool active)
{
	m_openingActive = active;
	m_visibilityPending = true;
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
			RequestSceneChange(command == "flow.restart" ? kGameScene : kMenuScene, kTransitionUi);
		}
		return;
	}

	// ---- 主菜单 ----
	if (command == "menu.start_game")
	{
		if (m_inMenu && !m_sceneChangePending)
		{
			m_sceneChangePending = true;
			RequestSceneChange(kGameScene, kTransitionUi);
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
		RequestSceneChange(kMenuScene, kTransitionUi);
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
	if (command == "settings.ads_mode")
	{
		// 机瞄切换方式：0 = 按住右键，1 = 右键点击切换。WeaponSystem 每帧读取，无需推送到实体。
		settings.SetAdsMode(static_cast<int>(std::lround(event.value)));
		ApplyAndSaveSettings();
		return;
	}
	if (command == "settings.display_mode")
	{
		// 0 = 窗口化，1 = 全屏（无边框）；窗口由 Game 宿主创建，经消息总线转交执行。
		settings.SetDisplayMode(static_cast<int>(std::lround(event.value)));
		ApplyAndSaveSettings();
		if (m_services)
			settings.ApplyDisplaySettings(*m_services);
		SyncSettingsValues(world);
		return;
	}
	if (command == "settings.resolution")
	{
		// 选项在打开设置页时按显示器动态枚举，这里按下标解析出实际宽高
		const int index = static_cast<int>(std::lround(event.value));
		if (index >= 0 && index < static_cast<int>(m_resolutionOptions.size()))
		{
			settings.SetResolution(m_resolutionOptions[index].first, m_resolutionOptions[index].second);
			ApplyAndSaveSettings();
			if (m_services)
				settings.ApplyDisplaySettings(*m_services);
		}
		SyncSettingsValues(world);
		return;
	}

	// 渲染开关事件处于消息派发上下文，Send 立即应用；切场景后由 engine.scene_loaded 再套用一次。
	auto setRenderToggle = [&](void (UserSettings::*setter)(int))
	{
		(settings.*setter)(event.value > 0.5f ? 1 : 0);
		ApplyAndSaveSettings();
		if (m_services)
			settings.ApplySetting3D(*m_services);
		SyncSettingsValues(world);
	};
	if (command == "settings.bloom") { setRenderToggle(&UserSettings::SetBloomOn); return; }
	if (command == "settings.ssr") { setRenderToggle(&UserSettings::SetSSROn); return; }
	if (command == "settings.rtr") { setRenderToggle(&UserSettings::SetRTROn); return; }
	if (command == "settings.ssgi") { setRenderToggle(&UserSettings::SetSSGIOn); return; }
	if (command == "settings.ddgi") { setRenderToggle(&UserSettings::SetDDGIOn); return; }
	if (command == "settings.rtgi") { setRenderToggle(&UserSettings::SetRTGIOn); return; }
	if (command == "settings.volume_light") { setRenderToggle(&UserSettings::SetVolumeLightOn); return; }
	if (command == "settings.fxaa")
	{
		// 抗锯齿模式：0 = None，1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA。与渲染开关一样立即下发并刷新界面。
		settings.SetFXAAMode(static_cast<int>(std::lround(event.value)));
		ApplyAndSaveSettings();
		if (m_services)
			settings.ApplySetting3D(*m_services);
		SyncSettingsValues(world);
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
	const UI::Message message = UI::EngineCommands::MakeUiInputEnabled(uiInput);
	m_services->Post(message);

	SetTimeScale(mode == InputMode::Pause ? 0.0f : 1.0f);
}

void UiRouter::RequestSceneChange(const char* sceneAsset, const char* uiPath) const
{
	if (m_services && m_services->requestSceneChange && sceneAsset)
		m_services->requestSceneChange(m_services->serviceOwner, sceneAsset, uiPath ? uiPath : "");
}

void UiRouter::RequestQuit() const
{
	if (m_services && m_services->requestQuit)
		m_services->requestQuit(m_services->serviceOwner);
}
