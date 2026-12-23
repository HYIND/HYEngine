#pragma once

#include <string>

class World;
namespace UI { class MessageBus; struct UiEvent; }
namespace NComponentCodec { struct ModuleHostServices; }

// 单机菜单流程路由：主菜单 / 暂停菜单 / 设置（主菜单与暂停共用同一份设置界面）。
//
// 界面显隐统一改文档 Root 节点的 visible 状态，而不是 UIView::enabled：
// 暂停时世界时间缩放为 0，RenderSystem::ProcessUI 不再收集视图，但渲染线程每帧仍按
// 实例状态绘制最后一次收集到的视图列表——Root.visible 在渲染线程每帧现读，所以暂停菜单
// 与设置界面仍能即时显示/切换/接收点击。
// 场景里的 UIView 实体因此保持 enabled，只由这里控制 Root 显隐。
class UiRouter
{
public:
	enum class Screen { MainMenu, Settings, PauseMenu };

	void Register(UI::MessageBus& bus, const std::string& moduleId);
	void SetHostServices(const NComponentCodec::ModuleHostServices* services) { m_services = services; }

	static const char* ViewName(Screen screen);

	// 场景启动后调一次：根据场景里有没有 MainMenu 视图判断是主菜单还是关卡，并重置暂停/设置状态。
	void OnWorldStarted(World& world);
	// 每帧调（无待办时直接返回）：首帧文档还没加载好时，后续帧继续补上界面显隐。
	void Update(World& world);
	// 当前场景是否是主菜单场景（没有 MainMenu 视图即视为关卡）。
	bool InMenu() const { return m_inMenu; }

private:
	void Handle(const UI::UiEvent& event, World& world);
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
	void SetCursorCaptured(bool captured) const;
	void RequestSceneChange(const char* sceneAsset) const;
	void RequestQuit() const;

	const NComponentCodec::ModuleHostServices* m_services = nullptr;
	bool m_inMenu = true;
	bool m_paused = false;
	bool m_settingsOpen = false;
	bool m_visibilityPending = false;
	bool m_sceneChangePending = false;   // 已报名切场景、等宿主切完（防连点重复切）
	int m_activeTab = 0;   // 0 视频 / 1 音频 / 2 游戏
};

// 模块内单例：GamePlayModule 初始化时注册命令；DemoBootstrapSystem 在场景首帧通知世界已启动。
UiRouter& GetUiRouter();
