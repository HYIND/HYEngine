#pragma once

#include <string>
#include <utility>
#include <vector>

class World;
namespace UI { struct UiEvent; struct Message; }
namespace NComponentCodec { struct ModuleHostServices; }

// 单机菜单流程路由：主菜单 / 暂停菜单 / 设置（主菜单与暂停共用同一份设置界面）。
//
// 界面显隐统一改文档 Root 节点的 visible 状态，而不是 UIView::enabled：
// 场景里的 UIView 实体保持 enabled，只由这里控制 Root 显隐。
// 输入相关状态通过 ModuleHostServices 的 request* 族向宿主提请求，
// 引擎 UI 输入开关通过 engine.ui_input_enabled 命令设置，究竟是否转发由宿主裁决。
class UiRouter
{
public:
	enum class Screen { MainMenu, Settings, PauseMenu };

	void Register(const NComponentCodec::ModuleHostServices& services, const std::string& moduleId);
	void SetHostServices(const NComponentCodec::ModuleHostServices* services) { m_services = services; }

	static const char* ViewName(Screen screen);

	// 场景启动后调一次：根据场景里有没有 MainMenu 视图判断是主菜单还是关卡，并重置暂停/设置状态。
	void OnWorldStarted(World& world);
	// 每帧调（无待办时直接返回）：首帧文档还没加载好时，后续帧继续补上界面显隐。
	void Update(World& world);
	// 当前场景是否是主菜单场景（没有 MainMenu 视图即视为关卡）。
	bool InMenu() const { return m_inMenu; }
	void ShowFlowResult(World& world);

	// 当前是否阻塞玩法输入：主菜单 / 暂停 / 设置 / 结算 / 过场期间，键鼠状态仍要留给 UI 和 ESC，
	// 但玩法系统（移动、武器）不能把同一份输入当成操作。每次由路由状态推导，切场景自然重置。
	bool GameplayInputBlocked() const;
	// 从 UI/过场返回玩法后，需要等左键松开才允许开火：触发返回的那次点击可能还在按着。
	bool GameplayFireSuppressed() const { return m_suppressFireUntilRelease; }
	void ClearGameplayFireSuppression() { m_suppressFireUntilRelease = false; }

	// 过场镜头期间冻结玩法输入、隐藏 HUD；AI 通过 InCutscene() 自行停止决策。
	bool InCutscene() const { return m_inputMode == InputMode::Cutscene; }
	void SetCutsceneMode(World& world, bool active);
	void SetOpeningMode(World& world, bool active);

private:
	enum class InputMode { Gameplay, Menu, Pause, Cutscene };

	void Handle(const UI::UiEvent& event, World& world);
	void OnKeyState(const UI::Message& message, World& world);
	static void OnUiCommand(void* handlerOwner, const UI::Message& source, UI::Message& dest, World& world);
	static void OnKeyStateMessage(void* handlerOwner, const UI::Message& source, UI::Message& dest, World& world);
	static void OnSceneLoadedMessage(void* handlerOwner, const UI::Message& source, UI::Message& dest, World& world);
	void OnEscape(World& world);

	void Pause(World& world);
	void Resume(World& world);
	void OpenSettings(World& world);
	void CloseSettings(World& world);
	void SelectSettingsTab(World& world, int tab);

	bool HasView(World& world, Screen screen) const;
	bool ViewsReady(World& world) const;
	void ApplyVisibility(World& world) const;
	void ApplySettingsTab(World& world) const;
	void SyncSettingsValues(World& world) const;
	void ApplyGameplaySettings(World& world) const;
	bool ApplyAndSaveSettings() const;

	void SetTimeScale(float scale) const;
	void ApplyInputMode(InputMode mode);
	void RequestSceneChange(const char* sceneAsset, const char* uiPath = nullptr) const;
	void RequestQuit() const;

	const NComponentCodec::ModuleHostServices* m_services = nullptr;
	InputMode m_inputMode = InputMode::Gameplay;
	bool m_inMenu = true;
	bool m_paused = false;
	bool m_flowFinished = false;
	bool m_openingActive = false;
	bool m_settingsOpen = false;
	bool m_visibilityPending = false;
	bool m_sceneChangePending = false;   // 已报名切场景、等宿主切完（防连点重复切）
	int m_activeTab = 0;   // 0 视频 / 1 音频 / 2 游戏
	// 回到玩法后抑制左键开火，直到看到一次左键松开；切场景在 OnWorldStarted 里清零。
	bool m_suppressFireUntilRelease = false;
	// 当前显示器支持的分辨率列表（打开设置页时动态枚举），下标即 ResolutionCombo 的选项值
	mutable std::vector<std::pair<int, int>> m_resolutionOptions;
};

// 模块内单例：GamePlayModule 初始化时注册命令；DemoBootstrapSystem 在场景首帧通知世界已启动。
UiRouter& GetUiRouter();
