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
	void UpdateEditorFrame(ProjectManager* projectManager);
	EditorWorldState GetEditorState() const;

	World* GetWorld();

	// 物理射线检测（只打得中真正的碰撞体）。编辑器的点选、拖放、「添加物体」落点都改走实体 ID 缓冲（EditorPickPass），
	// 编辑器里目前没有调用
	RaycastHit RayCast(const glm::vec3& origin, const glm::vec3& direction);

	void SetInputActive(bool enable);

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
	std::shared_ptr<SceneCodec> _playSnapshot;
	std::unordered_map<std::string, bool> _prePauseSystemStates;
};
