#pragma once

#include "ECSCore/World.h"
#include "CommonSystems.h"
#include "EditorComponent.h"
#include "CommonData/LightData.h"
#include "SceneCodec/SceneCodec.h"
#include "EngineRuntime.h"
#include "Render/Components/ParticleEmitter.h"
#include "ViewportCamera.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class ProjectManager;

void SetNameTag(Entity entity, const std::string& name);

enum class GeometryType { Cube = 0, Sphere };
enum class EditorWorldState { Editing, Playing, Paused };

// 编辑器宿主自己的输入裁决状态（不属于引擎）：PlayInput 按模块请求生效，
// EditorInput 下键鼠全部归编辑器。所有失焦 / Ctrl+Alt / 点 SceneView / StopPlayback
// 都走 SetHostInputMode，不各自存快照。
enum class EditorInputMode : uint8_t { PlayInput, EditorInput };

struct EditorHostInputState
{
	EditorInputMode mode = EditorInputMode::PlayInput;
	bool cursorCaptured = false;       // 来自模块 requestCursorCaptured
	bool mouseInputEnabled = true;     // 来自模块 requestMouseInputEnabled
	bool keyboardInputEnabled = true;  // 来自模块 requestKeyboardInputEnabled
	float sceneViewX = 0.0f;
	float sceneViewY = 0.0f;
	float sceneViewW = 0.0f;
	float sceneViewH = 0.0f;

	bool ShouldCaptureCursor() const noexcept
	{
		return mode == EditorInputMode::PlayInput && cursorCaptured;
	}
	bool ShouldForwardMouseInput() const noexcept
	{
		return mode == EditorInputMode::PlayInput && mouseInputEnabled;
	}
	bool ShouldForwardKeyboardInput() const noexcept
	{
		return mode == EditorInputMode::PlayInput && keyboardInputEnabled;
	}
};

class SceneEditor
{
public:
	explicit SceneEditor(EngineRuntime& runtime);

	static std::shared_ptr<SceneCodec> CreateDefaultSceneCodec();
	// 退出前调用：释放默认场景共用的 GPU 资源（天空盒）
	static void ReleaseSharedResources();
	static void RegisterSceneComponentCodecs();

	void InitDefaultWorld();
	bool LoadSceneAsset(const std::string& sceneAsset);
	bool LoadFromSceneCodec(const std::shared_ptr<SceneCodec>& scene);

	// 热重载 GamePlayModule.dll：仅允许编辑态下调用。流程是
	// 关闭当前场景 -> EngineRuntime::ReloadModules（卸载旧 DLL、加载 Modules 目录下新编译的 DLL）
	// -> 用 sceneGuidToReopen 重新打开场景（为空则退回默认世界）。
	// 模块内部的全局/静态状态（如 UiRouter 的导航状态）不在本函数的保存范围内，
	// 由调用方/模块自己承担丢失的后果。
	bool ReloadGameplayModules(const std::string& sceneGuidToReopen, std::string* error = nullptr);

	void RunWorld();
	void PauseWorld();
	void ContinueWorld();
	void StopWorld();
	bool PlayWorld();
	void StopPlayback();
	void UpdateEditorFrame(ProjectManager* projectManager, float deltaMilliseconds);
	EditorWorldState GetEditorState() const;

	World* GetWorld();

	void SetInputActive(bool enable);

	// 宿主输入裁决：每帧从引擎 Take 出模块请求，由宿主统一记录状态并在事件循环里决定是否转发
	void TakeHostInputRequests();
	void SetHostInputMode(EditorInputMode mode);
	EditorInputMode GetHostInputMode() const noexcept { return m_hostInput.mode; }
	const EditorHostInputState& GetHostInputState() const noexcept { return m_hostInput; }
	void ResetHostInputState();
	void SetSceneViewRect(float x, float y, float w, float h) noexcept;
	bool IsPointInSceneView(float x, float y) const noexcept;

	// 视口相机操作：相机数学在 ViewportCamera 里，这里只把当前场景和视口高度递过去。
	void RotateCamera(float deltaX, float deltaY);
	void PanCamera(float deltaX, float deltaY);
	ViewportCamera& Camera() { return m_camera; }
	// 平移按像素换算世界单位需要视口高度，由应用层注入（渲染 target 高度）。
	void SetViewportHeightProvider(std::function<float()> provider) { m_viewportHeight = std::move(provider); }

	Entity CreateStaticModelEntity(std::shared_ptr<StaticModel> model);
	Entity CreateSkinnedModelEntity(std::shared_ptr<SkinnedModel> model);
	bool DuplicateEntity(Entity oriEntity, Entity& newEntity);

	void AddLight(LightType type, const glm::vec3& position, const std::string& name = "");
	void AddGeometry(GeometryType type, const glm::vec3& position, const std::string& name = "");
	void AddEmptyEntity(const glm::vec3& position, const std::string& name = "");
	void AddDDGIVolume(const glm::vec3& position, const std::string& name = "");

	void ReloadScriptAssets(const std::vector<std::shared_ptr<ScriptSourceData>>& changed);
	void ReloadUIAssets();

	// 粒子发射器资产在编辑器里被改了（PropertiesHelper::DrawComponent<ParticleEmitter> 的"从资产克隆套用"
	// 不会触发这个——那是单个实体主动套用。这个是反过来：资产编辑器保存后，把新参数推给当前场景里
	// 所有 emitterAsset == guid 的实体，和 ReloadScriptAssets 把新 script.data 推给所有同 guid 实体是同一个思路。
	void ReloadParticleEmitterAsset(const AssetGUID& guid, const EmitterParams& params);

	bool HasPendingSceneChange() { return m_runtime.HasPendingSceneChange(); }
	bool PumpSceneChanges() {
		bool open = m_runtime.PumpSceneChanges();
		if (open)_world = m_runtime.GetWorld();
		return open;
	}

private:
	bool OpenEditorScene(const std::function<bool(World&)>& populateScene);
	bool OpenWithHooks(const std::function<bool(const EngineRuntime::SceneOpenHooks&, std::string*)>& opener);

private:
	EngineRuntime& m_runtime;
	ViewportCamera m_camera;
	std::function<float()> m_viewportHeight;

	World* _world = nullptr;
	EditorWorldState _editorState = EditorWorldState::Editing;
	EditorHostInputState m_hostInput;
	std::shared_ptr<SceneCodec> _playSnapshot;
	std::unordered_map<std::string, bool> _prePauseSystemStates;
};
