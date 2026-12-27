#pragma once

#include "EngineExport.h"
#include "ECSCore/World.h"
#include "SceneCodec/ComponentCodec.h"
#include "SceneCodec/ModuleHostServices.h"
#include "UI/MessageBus.h"

#include "Project/ProjectManager.h"
#include "Render/Image2DSource.h"

#include <glm/glm.hpp>
#include "VulkanRenderEngine/RenderOption.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

class AudioDevice;
class EngineInputContext;
class SceneCodec;
namespace Render { class Renderer; class Renderer3D; class Renderer2D; }
class VKRenderer3D;
namespace UI { struct ParseResult; struct UiInstanceState; }

enum class EngineHostType : uint32_t
{
	Editor,
	Game,
	Server,
};

enum class EngineRuntimeModule : uint32_t
{
	Audio,       // 音频设备与 AudioSystem
	Input,       // 输入上下文与 LocalInputSystem
	Render,      // 渲染服务：RenderUI、Render2D和Render3D
};

enum class HostInputRequestKind : uint8_t
{
	CursorCaptured,        // 鼠标显隐/捕获请求
	MouseInputEnabled,     // 鼠标输入开关请求
	KeyboardInputEnabled,  // 键盘输入开关请求
};

struct HostInputRequest
{
	HostInputRequestKind kind = HostInputRequestKind::CursorCaptured;
	bool value = false;
};

struct EngineRuntimeConfig
{
	EngineHostType hostType;

	std::vector<EngineRuntimeModule> modules = {
		EngineRuntimeModule::Audio,
		EngineRuntimeModule::Input,
		EngineRuntimeModule::Render,
	};

	bool HasModule(EngineRuntimeModule module) const
	{
		return std::find(modules.begin(), modules.end(), module) != modules.end();
	}
};

struct EngineRenderContextDesc
{
	std::vector<std::string> instanceExtensions;
	std::vector<std::string> deviceExtensions;

	// 离屏目标尺寸。填了就在建上下文时一并建离屏目标；
	// 留 0 表示只建设备，目标由宿主之后自己按窗口尺寸创建。
	uint32_t width = 0;
	uint32_t height = 0;
};

// 交给宿主的 Vulkan 上下文句柄：引擎拥有实例/设备/队列，宿主拿句柄去接自己的
// UI 后端或合成路径。句柄用不透明指针表达，这个头文件因此不依赖 Vulkan 类型，
// 宿主需要时自行转成 VkInstance / VkDevice 等。
struct EngineVulkanContext
{
	void* instance = nullptr;
	void* physicalDevice = nullptr;
	void* device = nullptr;
	void* graphicsQueue = nullptr;
	uint32_t graphicsQueueFamily = 0;
	void* computeQueue = nullptr;
	uint32_t computeQueueFamily = 0;
	void* descriptorPool = nullptr;
	bool valid = false;
};

class HY_ENGINE_API EngineRuntime
{
public:
	EngineRuntime();
	~EngineRuntime();
	EngineRuntime(const EngineRuntime&) = delete;
	EngineRuntime& operator=(const EngineRuntime&) = delete;

	bool Initialize(const EngineRuntimeConfig& config = {});
	void Shutdown();
	bool IsInitialized() const noexcept { return m_initialized; }


	bool CreateRenderContext(const EngineRenderContextDesc& desc, std::string* error = nullptr);
	// CreateRenderContext 的反操作：销毁引擎的 Vulkan 设备和实例（VKContext::Shutdown）。
	// 引擎没停的话先 Shutdown；宿主自己用这个设备建的东西（ImGui 后端、交换链、surface）要在这之前释放
	void DestroyRenderContext();
	EngineVulkanContext GetVulkanContext() const;	// 当前上下文句柄。引擎还没有上下文时 valid 为 false。

	Render::Renderer* GetRenderer();
	const Render::Renderer* GetRenderer() const;

	// 启动列表里没有 Renderer3D 时返回 nullptr，调用方需要自己判空。
	Render::Renderer3D* GetRenderer3D();
	const Render::Renderer3D* GetRenderer3D() const;

	// 2D 层（Vulkan）随 Renderer 一起创建，宿主不需要额外初始化
	Render::Renderer2D* GetRenderer2D();
	const Render::Renderer2D* GetRenderer2D() const;

	// 2D 层和 UI 共用的图像引用解析：只认资产（先资产路径、再 GUID；查到的必须类型对、能加载出来才算）
	Render2D::ImageSource ResolveImageReference(const std::string& reference);

	std::shared_ptr<AudioDevice> GetAudioDevice() const { return m_audioDevice; }

	// 场景正在引擎的场景线程上推进时为真（播放态）。
	bool IsSceneOpen() const noexcept { return m_world != nullptr; }
	bool IsSceneThreaded() const noexcept { return m_world && m_world->isRunning(); }

	void StartSceneThread(float logicDeltaMilliseconds, float fixedDeltaMilliseconds);
	void StopSceneThread();
	void StepEditorFrame(float deltaMilliseconds);

	// 3D 帧消费者的目标帧率（0 表示不限帧）
	void SetTargetFps(uint32_t fps);
	uint32_t GetTargetFps() const;

	void SetWorldTimeScale(float scale);
	float GetWorldTimeScale() const;

	// 玩法模块向宿主提出的输入请求（只登记，不裁决）。宿主每帧事件循环开头取走，
	// 自己记录状态并在事件循环里决定是否转发输入、是否锁定光标。取走即清空。
	size_t TakeHostInputRequests(HostInputRequest* out, size_t capacity);
	void ClearHostInputRequests();

	bool LoadModules(const std::string& directory, std::string* error = nullptr);

	// 热重载：仅允许在场景已关闭（编辑态下调用方先 CloseScene）时调用。
	// 内部等价于 UnloadModules() 再 LoadModules(directory)；不会自己管理场景生命周期。
	bool ReloadModules(const std::string& directory, std::string* error = nullptr);

	bool OpenProject(const std::string& projectFilePath, std::string* error = nullptr);
	void CloseProject();
	bool IsProjectOpen() const;
	ProjectManager* GetProjectManager() const;

	Scene3DRenderOption GetSceneRenderOption() const;
	void SetSceneRenderOption(const Scene3DRenderOption& option);

	void CaptureSceneRenderOption(SceneCodec& scene) const;
	// 以场景为准：文件里没记录就还原成引擎默认值，不沿用渲染器当前值。
	void ApplySceneRenderOption(const SceneCodec& scene);

	bool OpenEmptyScene(const std::function<bool(World&)>& initializeScene);

	struct SceneOpenHooks
	{
		std::function<bool(World&)> prepare;
		std::function<void(World&, const SceneCodec&)> finish;
	};

	// sceneAsset 既可以是场景资源的 GUID，也可以是工程内的资源路径。
	// 打开后如果宿主（在 prepare 里）没设主相机，就用场景里的相机；场景里一台都没有，
	// 按 settings.editorFreeCamera 记下的视角建一台静止的兜底相机，保证 3D 一定有相机可用。
	bool OpenScene(const std::string& sceneAsset, const SceneOpenHooks& hooks = {}, std::string* error = nullptr);
	bool OpenScene(const std::shared_ptr<SceneCodec>& scene, const SceneOpenHooks& hooks = {}, std::string* error = nullptr);

	// 场景主相机的统一选法（Game 打开场景、Editor 进 Play 都用它）：
	// 带 TagMainCamera 的优先，其次第一台 Transform + CameraComponent；exclude 返回 true 的实体跳过（编辑器用来排除自己的相机）。
	// 找不到返回无效 Entity。
	static Entity FindSceneMainCamera(World& world, const std::function<bool(Entity)>& exclude = {});

	void CloseScene();
	World* GetWorld() const noexcept { return m_world.get(); }

	// uiPath 非空时加载独立于 World 的转场 UI。UI 可用 bind.data 读取，并可用顶层 transition.minDisplayTimeMs 设置最短显示时长：
	// transition.state (preparing/loading_scene/building_world/finalizing/completed/failed),
	// transition.progress (0..100，当前为阶段进度), transition.message (阶段文本或错误)。
	void RequestSceneChange(const std::string& sceneAsset, const std::string& uiPath = {});
	bool HasPendingSceneChange() const noexcept { return m_hasPendingScene || m_sceneChangeInProgress.load(std::memory_order_acquire); }
	bool IsSceneChangeInProgress() const noexcept { return m_sceneChangeInProgress.load(std::memory_order_acquire); }
	void SetSceneChangeResumeSceneThread(bool resume);
	bool PumpSceneChanges(std::string* error = nullptr);	// 首次调用启动加载，后续调用收取完成结果；宿主每帧调一次，只有成功完成才返回 true。
	bool TakeSceneChangeRequest(std::string& sceneAsset);	// 只取走登记、不执行：宿主想走自己的打开流程时用它（编辑器要维护编辑相机、选中、播放快照）。
	bool TakeSceneChangeRequest(std::string& sceneAsset, std::string& uiPath);

	void RequestQuit();
	bool TakeQuitRequest();

	std::shared_ptr<EngineInputContext> GetInputContext() const noexcept { return m_inputContext; }

public: //消息总线
	UI::MessageBus& GetMessageBus() noexcept { return m_messages; }
	const UI::PumpReport& GetLastUiPumpReport() const noexcept { return m_lastPumpReport; }
	bool Post(const UI::Message& source);
	bool Send(const UI::Message& source, UI::Message& dest);
	bool Send(const UI::Message& source);

private:
	void RegisterBaseSystems(World& world);
	void BindVulkanRenderer(std::shared_ptr<VKRenderer3D> renderer);
	void SceneThreadLoop();
	// 查到的 meta 是否是可用的图像：类型是 Sprite / Texture / AnimatedImage 且能加载出贴图 / 帧；无效时 why 写原因
	Render2D::ImageSource LoadImageAsset(const AssetMeta& meta, std::string& why);

	void UnloadModules(); // 只在 Shutdown 里用：模块必须在它们供给的场景销毁之后才卸载。

	void OnUiEvents(const std::vector<UI::UiEvent>& events);  // 渲染线程的 sink 落点：只入队，不派发。
	void PumpUiEvents();    // 场景线程每帧调：把队列里的 UI 事件派发给模块的 handler。

	void RegisterEngineCommands();
	void ApplyEngineCommand(const UI::Message& message, UI::Message& dest, World& world);
	void PublishSceneLoaded(const std::string& scenePath, const std::string& sceneName);
	void PrepareSceneTransitionOverlay(const std::string& uiPath);
	void SetSceneTransitionData(const char* state, float progress, const std::string& message = {});
	void ClearSceneTransitionOverlay();
	bool OpenSceneInternal(const std::shared_ptr<SceneCodec>& scene, const SceneOpenHooks& hooks, const std::string& scenePath, std::string* error);

	void RequestHostInput(HostInputRequestKind kind, bool value);
	static void OnModuleRequestSceneChange(void* owner, const char* sceneAsset, const char* uiPath);
	static bool OnModuleRegisterMessageHandler(void* owner, const char* moduleId, const char* topic, void* handlerOwner, NComponentCodec::ModuleMessageHandler handler);
	static bool OnModulePostMessage(void* owner, const UI::Message* source);
	static bool OnModuleSendMessage(void* owner, const UI::Message* source, UI::Message* dest);
	static void OnModuleRequestQuit(void* owner);
	static void OnModuleRequestCursorCaptured(void* owner, bool captured);
	static void OnModuleRequestMouseInputEnabled(void* owner, bool enabled);
	static void OnModuleRequestKeyboardInputEnabled(void* owner, bool enabled);
	static void OnModuleRequestInputEnabled(void* owner, bool enabled);

	static void OnModuleSetWorldTimeScale(void* owner, float scale);
	static bool OnModuleIsKeyDown(void* owner, EngineKey key);

	static std::shared_ptr<void> OnModuleResolveAsset(void* owner, const char* assetRef, AssetType assetType);

private:

	EngineRuntimeConfig m_config;
	std::shared_ptr<World> m_world;
	std::shared_ptr<std::thread> m_sceneThread;
	std::atomic<bool> m_sceneStop{ true };
	std::unique_ptr<ProjectManager> m_project;
	std::shared_ptr<EngineInputContext> m_inputContext;
	std::shared_ptr<AudioDevice> m_audioDevice;
	std::unique_ptr<Render::Renderer> m_renderer;
	std::unique_ptr<NComponentCodec::EngineModuleManager> m_moduleManager;
	bool m_initialized = false;

	// UI 事件总线不随场景重建：模块的订阅不会因为换场景而丢。
	UI::MessageBus m_messages;
	UI::PumpReport m_lastPumpReport;

	// 交给模块的宿主服务
	NComponentCodec::ModuleHostServices m_hostServices;

	// 待执行的场景切换。登记和执行分开，中间只隔一个帧边界。
	std::mutex m_pendingSceneMutex;
	std::string m_pendingSceneAsset;
	std::string m_pendingSceneUiPath;
	std::atomic<bool> m_hasPendingScene{ false };
	std::atomic<bool> m_sceneChangeInProgress{ false };
	std::atomic<bool> m_sceneLoadFinished{ false };
	std::thread m_sceneTransitionThread;
	std::mutex m_sceneLoadResultMutex;
	std::thread::id m_sceneTransitionWorkerId{};
	bool m_sceneLoadResult = false;
	bool m_sceneChangeWasThreaded = false;
	std::string m_sceneLoadAsset;
	std::string m_sceneLoadError;
	std::string m_sceneLoadScenePath;
	std::string m_sceneLoadSceneName;
	std::shared_ptr<World> m_sceneChangeCandidateWorld;
	bool m_sceneTransitionSettled = false;
	bool m_sceneTransitionSettledSuccess = false;
	std::string m_sceneTransitionSettledAsset;
	std::string m_sceneTransitionSettledError;
	float m_sceneTransitionMinDisplayTimeMs = 0.0f;
	std::chrono::steady_clock::time_point m_sceneTransitionStartedAt{};
	std::shared_ptr<UI::ParseResult> m_sceneTransitionDocument;
	std::shared_ptr<UI::UiInstanceState> m_sceneTransitionInstance;
	std::shared_ptr<const Render2D::UIImageTable> m_sceneTransitionImages;
	Scene3DRenderOption m_sceneTransitionPreviousRenderOption{};
	bool m_hasSceneTransitionPreviousRenderOption = false;

	// 待执行的退出请求
	std::atomic<bool> m_hasQuitRequest{ false };

	// 玩法模块向宿主提出的输入请求队列（登记和执行分开，宿主 Take 后自行裁决）
	std::mutex m_hostInputRequestMutex;
	std::vector<HostInputRequest> m_pendingHostInputRequests;

	// 启动场景线程时用的步长，切完场景要按同样节拍重启。
	float m_logicDeltaMilliseconds = 16.0f;
	float m_fixedDeltaMilliseconds = 16.0f;
	// 世界时间膨胀系数。切场景时新建的 World 也要继承它，否则换场景会悄悄回到 1x。
	float m_worldTimeScale = 1.0f;
};
