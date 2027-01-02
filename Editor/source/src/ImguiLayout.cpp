#include "ImguiLayout.h"
#include "ImguiLayoutInternal.h"

#include "Helper/FileIO.h"
#include "glm/gtc/type_ptr.hpp"
#include "CommonComponent.h"
#include "PropertiesHelper.h"
#include "DDGIEditor.h"
#include "ViewportIcons.h"
#include "PhysicsDebugView.h"
#include "PhysicsShapeFromModel.h"
#include "RenderProfilerPanel.h"
#include "LogicProfilerPanel.h"
#include "RenderOptionPanels.h"
#include "IconManager.h"
#include "Sprite2DEditor.h"
#include "TextAssetEditor.h"
#include "AssetThumbnails.h"
#include "MaterialPreview.h"
#include "Render/Systems/RenderSystem.h"
#include "RenderEngine/Renderer3D.h"
#include "VulkanRenderEngine/General/EditorViewport.h"
#include "PlatformRuntimeComponents.h"
#include "Components/RenderLight.h"
#include "SceneCodec/ComponentCodec.h"
#include <filesystem>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <array>
#include <future>
#include <vector>
#include <mutex>
#include <optional>
#include "glm/gtc/matrix_transform.hpp"
#include "Coroutine.h"
#include "EditorTags.h"
#include "Input/EngineInputContext.h"
#include "VulkanRenderEngine/General/RenderHelper.h"

#include <Windows.h>
#include <shellapi.h>
#include <shlwapi.h>

#pragma comment(lib, "shlwapi.lib")
#include <string>

namespace fs = std::filesystem;

ImGuizmo::OPERATION ImguiLayout::mCurrentGizmoOperation = ImGuizmo::TRANSLATE;
ImGuizmo::MODE ImguiLayout::mCurrentGizmoMode = ImGuizmo::WORLD;
bool ImguiLayout::useSnap = false;
float ImguiLayout::snap[3] = { 0.1f, 0.1f, 0.1f };
Entity ImguiLayout::selectedEntity = Entity();

char ImguiLayout::m_newProjectPathBuffer[1000];
char ImguiLayout::m_newProjectName[1000];

std::string ImguiLayout::m_pendingAction;

char ImguiLayout::m_wantOpenProjectPathBuffer[1000];

bool ImguiLayout::s_openSaveConfirmPopup = false;
bool ImguiLayout::s_openNewProjectPopup = false;
bool ImguiLayout::s_openStopPlayConfirmPopup = false;
bool ImguiLayout::s_openSceneSwitchConfirmPopup = false;

std::string ImguiLayout::m_selectedFolder;

AssetImportPopup ImguiLayout::s_assetImportPopup;
AssetGUID ImguiLayout::m_currentSceneAssetGuid;
AssetGUID ImguiLayout::m_pendingSceneAssetGuid;
AssetGUID ImguiLayout::m_pendingSceneToLoad;
static std::string s_sceneSaveErrorMessage;
static bool OpenProjectAndLoadDefaultScene(const std::string& filePath, ProjectManager* projectManager, EditorApp* editorApp)
{
	if (!projectManager || !editorApp)
		return false;

	editorApp->Scene().StopWorld();
	ImguiLayout::m_currentSceneAssetGuid.clear();
	ImguiLayout::selectedEntity = Entity();
	if (!editorApp->Runtime().OpenProject(filePath, &s_sceneSaveErrorMessage))
	{
		editorApp->Scene().InitDefaultWorld();
		return false;
	}
	// 场景由引擎打开：资产库定位、GUID 解析、反序列化都在引擎里，编辑器只提供
	// 自己的相机实体与视角恢复。工程没有默认场景（或打不开）时才退回内置空场景。
	const AssetGUID defaultSceneGUID = projectManager->GetDefaultSceneGUID();
	if (!defaultSceneGUID.empty() && editorApp->Scene().LoadSceneAsset(defaultSceneGUID))
	{
		ImguiLayout::m_currentSceneAssetGuid = defaultSceneGUID;
		return true;
	}

	editorApp->Scene().InitDefaultWorld();
	return true;
}

bool ImguiLayout::s_pendingNeedSaveConfirm = true;

bool ImguiLayout::RequestProjectFlow(ProjectManager* projectManager, const std::string& action, bool needSaveConfirm)
{
	m_pendingAction = action;
	s_pendingNeedSaveConfirm = needSaveConfirm;
	// 项目流程与场景切换互斥：清掉上一次没走完的场景切换目标
	m_pendingSceneAssetGuid.clear();
	m_pendingSceneToLoad.clear();

	auto editorApp = EditorApp::Instance();
	if (editorApp && editorApp->Scene().GetEditorState() != EditorWorldState::Editing) {
		s_openStopPlayConfirmPopup = true;
		return true;
	}

	if (needSaveConfirm && projectManager && projectManager->IsProjectOpen()) {
		s_openSaveConfirmPopup = true;
		return true;
	}

	m_pendingAction.clear();
	return false;
}

void ImguiLayout::RequestOpenScene(ProjectManager* projectManager, const AssetGUID& guid)
{
	if (guid.empty() || !projectManager || !projectManager->IsProjectOpen())
		return;

	auto database = projectManager->GetDatabase();
	auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
	if (!meta || meta->type != AssetType::Scene)
		return;

	// 已经在这个场景里：无需切换
	if (guid == m_currentSceneAssetGuid)
		return;

	m_pendingSceneAssetGuid = guid;
	m_pendingSceneToLoad.clear();
	m_pendingAction.clear();

	auto editorApp = EditorApp::Instance();
	if (editorApp && editorApp->Scene().GetEditorState() != EditorWorldState::Editing)
	{
		// 运行 / 暂停态：先问要不要停止运行，停回编辑态后再问是否保存当前场景
		m_pendingAction = "openScene";
		s_openStopPlayConfirmPopup = true;
		return;
	}

	s_openSceneSwitchConfirmPopup = true;
}

bool ImguiLayout::SaveCurrentScene(ProjectManager* projectManager)
{
	if (!projectManager || !projectManager->IsProjectOpen())
		return false;
	auto editorApp = EditorApp::Instance();
	auto world = editorApp ? editorApp->GetWorld() : nullptr;
	if (!world)
		return false;
	SceneEditor::RegisterSceneComponentCodecs();
	auto serializeCurrentWorld = [world](SceneCodec& scene)
		{
			auto serialize = [&scene](World& activeWorld)
				{
					const bool serialized = scene.Serialize(activeWorld, [](Entity entity) {
						if (auto follow = entity.tryGetComponent<CameraFollow>())
						{
							if (follow->target && follow->target.hasComponent<TagEditorCamera>())
								return false;
						}
						return !entity.hasComponent<TagEditorCamera>();
						});
					if (!serialized)
						return false;

					auto& settings = scene.GetSettings();
					settings.erase("editorFreeCamera");
					if (auto runtimeApp = EditorApp::Instance())
						runtimeApp->Runtime().CaptureSceneRenderOption(scene);
					for (Entity entity : activeWorld.getAllEntity())
					{
						if (!entity.hasComponents<CameraComponent, Transform, CameraFollow>())
							continue;

						auto& follow = entity.getComponent<CameraFollow>();
						Entity freeEntity = follow.target;
						if (!freeEntity || !freeEntity.hasComponents<TagFreeCamera, TagCurrentControl, Transform, PlayerInput, Controller, TagEditorCamera>())
							continue;

						const auto& camera = entity.getComponent<CameraComponent>();
						const auto& cameraTransform = entity.getComponent<Transform>();
						const auto& controller = freeEntity.getComponent<Controller>();
						const auto& freeCamera = freeEntity.getComponent<TagFreeCamera>();
						const auto finiteVec3 = [](const glm::vec3& value) {
							return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
							};
						const auto finiteQuat = [](const glm::quat& value) {
							return std::isfinite(value.w) && std::isfinite(value.x)
								&& std::isfinite(value.y) && std::isfinite(value.z);
							};
						if (!finiteVec3(cameraTransform.position) || !finiteVec3(cameraTransform.scale)
							|| !finiteQuat(cameraTransform.rotation)
							|| !finiteVec3(follow.offset)
							|| !std::isfinite(controller.yaw) || !std::isfinite(controller.pitch)
							|| !std::isfinite(freeCamera.velocity)
							|| !std::isfinite(camera.fov) || !std::isfinite(camera.nearPlane)
							|| !std::isfinite(camera.farPlane))
							return false;

						settings["editorFreeCamera"] = {
							{"yaw", controller.yaw},
							{"pitch", controller.pitch},
							{"velocity", freeCamera.velocity},
							{"cameraTransform", {
								{"position", { cameraTransform.position.x, cameraTransform.position.y, cameraTransform.position.z }},
								{"rotation", { cameraTransform.rotation.w, cameraTransform.rotation.x, cameraTransform.rotation.y, cameraTransform.rotation.z }},
								{"scale", { cameraTransform.scale.x, cameraTransform.scale.y, cameraTransform.scale.z }}
							}},
							{"fov", camera.fov},
							{"nearPlane", camera.nearPlane},
							{"farPlane", camera.farPlane},
							{"offset", { follow.offset.x, follow.offset.y, follow.offset.z }}
						};
						break;
					}
					return true;
				};

			try
			{
				// SubmitCommand also acquires access when the World is stopped.
				bool result = false;
				world->SubmitCommand([&](World& activeWorld) {
					result = serialize(activeWorld);
					}).get();
				return result;
			}
			catch (const std::exception&)
			{
				return false;
			}
		};

	// 先判断当前 guid 指向的场景资产是否还能找到：资产可能在别处被删除/移动，
	// 这种情况下不能带着一个失效的 guid 往下走（原逻辑在这里会直接 fall through、
	// 没有 return，是未定义行为）。判定失效就清空 guid，退回"另存为新文件"的分支。
	if (!m_currentSceneAssetGuid.empty())
	{
		auto database = projectManager->GetDatabase();
		auto meta = database ? database->GetAssetMetaByGuid(m_currentSceneAssetGuid) : nullptr;
		if (meta && meta->type == AssetType::Scene)
		{
			if (auto asset = projectManager->LoadAsset(m_currentSceneAssetGuid))
			{
				if (auto scene = asset->AsScene())
				{
					if (!serializeCurrentWorld(*scene))
					{
						s_sceneSaveErrorMessage = "无法序列化当前场景。";
						return false;
					}

					bool result = projectManager->SaveAsset(meta->guid);

					if (!result)
						s_sceneSaveErrorMessage = "无法写入当前场景资产文件。";

					return result;
				}
			}
		}
		// 到这里说明 guid 非空，但资产找不到/类型不对/加载失败：视为资产已丢失，
		// 清空 guid 后继续往下走到"另存为"分支，而不是悄悄返回未定义的结果。
		m_currentSceneAssetGuid.clear();
	}

	{
		std::string filePath;
		if (!FileIO::SaveOneFile(
			filePath,
			"Untitled.scene",
			"scene",
			{ {"场景文件", "scene"} },
			projectManager->GetProjectFolderFullPath())
			)
			return false;

		SceneCodec scene;
		scene.SetName(fs::path(filePath).stem().string());
		if (!serializeCurrentWorld(scene))
		{
			s_sceneSaveErrorMessage = "无法序列化当前场景。";
			return false;
		}
		AssetMeta meta;
		if (!projectManager->CreateSceneAsset(filePath, scene, &meta))
		{
			s_sceneSaveErrorMessage = "保存失败。请确认所选路径位于项目根目录内，且未与其他类型的资产冲突。";
			return false;
		}

		m_currentSceneAssetGuid = meta.guid;
		return true;
	}

}

bool WantToAddDirLight = false;
bool WantToAddPointLight = false;
bool WantToAddSpotLight = false;
bool WantToAddAreaLight = false;
bool WantToAddCube = false;
bool WantToAddSphere = false;
bool WantToAddEmptyEntity = false;
bool WantToAddDDGIVolume = false;

extern VkDevice g_Device;


const char* GetOpName(ImGuizmo::OPERATION operation)
{
	// 注意：OPERATION 是位标志，需要按位检查
	if (operation == ImGuizmo::TRANSLATE)
		return "平移";
	if (operation == ImGuizmo::ROTATE)
		return "旋转";
	if (operation == ImGuizmo::SCALE)
		return "缩放";
	if (operation == ImGuizmo::BOUNDS)
		return "Bounds";
	if (operation == ImGuizmo::UNIVERSAL)
		return "Universal";

	std::string combined;
	if (operation & ImGuizmo::TRANSLATE) combined += "T";
	if (operation & ImGuizmo::ROTATE) combined += "R";
	if (operation & ImGuizmo::SCALE) combined += "S";

	static std::string result;
	result = combined.empty() ? "Unknown" : combined;
	return result.c_str();
}

const char* GetModeName(ImGuizmo::MODE mode)
{
	if (mode == ImGuizmo::LOCAL)
		return "Local";
	if (mode == ImGuizmo::WORLD)
		return "World";

	return "Unknown";
}

static btVector3 GlmToBullet(const glm::vec3& v) {
	return btVector3(v.x, v.y, v.z);
}

static btQuaternion GlmToBullet(const glm::quat& q) {
	return btQuaternion(q.x, q.y, q.z, q.w);
}

static void DrawModuleField(const char* label, std::string& value, ProjectManager* project = nullptr)
{
	ImGui::PushID(label);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(label);
	ImGui::SameLine(110.f);
	std::vector<char> buffer(value.begin(), value.end());
	buffer.resize(buffer.size() + 1024);
	ImGui::SetNextItemWidth(project ? -72.f : -1.f);
	if (ImGui::InputText("##value", buffer.data(), buffer.size()))
		value = buffer.data();
	if (project)
	{
		ImGui::SameLine();
		if (ImGui::Button("浏览"))
		{
			std::string path;
			if (FileIO::OpenOneFile(path, { {"DLL", ".dll"} }))
			{
				std::error_code ec;
				auto relative = fs::relative(path, project->GetProjectFolderFullPath(), ec);
				value = ec || relative.empty() ? path : relative.generic_string();
			}
		}
	}
	ImGui::PopID();
}

static void DrawProjectSettings(ProjectManager* project, EditorApp* editor, bool open)
{
	static std::vector<ProjectModule> draft;
	static std::string error;
	if (open)
	{
		draft = project->GetModules();
		error.clear();
		ImGui::OpenPopup("项目设置");
	}
	ImGui::SetNextWindowSize(ImVec2(660.f, 475.f), ImGuiCond_Appearing);
	if (!ImGui::BeginPopupModal("项目设置")) return;
	ImGui::TextUnformatted("原生模块");
	ImGui::SameLine();
	if (ImGui::Button("添加模块")) draft.emplace_back();
	ImGui::TextWrapped("DLL 路径相对于项目目录。保存后重新打开项目生效。");
	if (editor->Runtime().HasPendingModuleChanges())
		ImGui::TextColored(ImVec4(1.f, .8f, .35f, 1.f), "已保存的模块配置尚未生效");
	ImGui::Separator();
	ImGui::BeginChild("module-list", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() * 2.5f));
	if (draft.empty()) ImGui::TextDisabled("此项目未声明原生模块");
	for (size_t i = 0; i < draft.size();)
	{
		ImGui::PushID(static_cast<int>(i));
		auto& module = draft[i];
		ImGui::Checkbox("启用", &module.enabled);
		ImGui::SameLine();
		bool remove = ImGui::Button("移除");
		DrawModuleField("模块 ID", module.id);
		DrawModuleField("Debug", module.debug, project);
		DrawModuleField("Release", module.release, project);
		ImGui::Separator();
		ImGui::PopID();
		if (remove)
		{
			draft.erase(draft.begin() + i);
			break;
		}
		++i;
	}
	ImGui::EndChild();
	if (!error.empty()) ImGui::TextColored(ImVec4(1.f, .55f, .4f, 1.f), "%s", error.c_str());
	if (ImGui::Button("保存配置") && project->SaveModules(draft, error))
		ImGui::CloseCurrentPopup();
	ImGui::SameLine();
	if (ImGui::Button("取消")) ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}

void ImguiLayout::DrawMainMenu(GLFWwindow* window, EditorApp* editorApp, ProjectManager* projectManager)
{

	bool openProjectSettings = false;
	auto NewProjectPopup = [&]()->void {
		ImGui::OpenPopup("NewProjectPopup");
		if (ImGui::BeginPopupModal("NewProjectPopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::Text("创建新项目");
			ImGui::Separator();

			ImGui::Text("项目路径:");
			ImGui::SameLine();
			ImGui::InputText("##ProjectPath", m_newProjectPathBuffer, sizeof(m_newProjectPathBuffer));
			ImGui::SameLine();
			if (ImGui::Button("浏览...")) {
				std::string folderPath;
				if (FileIO::SelectFolder(folderPath))
				{
					memset(m_newProjectPathBuffer, 0, sizeof(m_newProjectPathBuffer));
					strcpy(m_newProjectPathBuffer, folderPath.c_str());
				}
			}

			ImGui::Text("项目名称:");
			ImGui::InputText("##ProjectName", m_newProjectName, sizeof(m_newProjectName));

			if (ImGui::Button("创建项目")) {
				if (strlen(m_newProjectName) > 0 && strlen(m_newProjectPathBuffer) > 0) {
					const auto path = fs::path(m_newProjectPathBuffer) / (std::string(m_newProjectName) + ".project");
					if (fs::exists(path))
						s_sceneSaveErrorMessage = "项目文件已存在";
					else
					{
						editorApp->Scene().StopWorld();
						editorApp->Runtime().CloseProject();
						selectedEntity = Entity();
						m_currentSceneAssetGuid.clear();
						m_selectedFolder.clear();
						if (!projectManager->CreateProject(m_newProjectPathBuffer, m_newProjectName))
							s_sceneSaveErrorMessage = "创建项目失败";
						editorApp->Scene().InitDefaultWorld();
					}
					memset(m_newProjectName, 0, sizeof(m_newProjectName));
					ImGui::CloseCurrentPopup();
				}
				s_openNewProjectPopup = false;
			}
			ImGui::SameLine();
			if (ImGui::Button("取消")) {
				memset(m_newProjectName, 0, sizeof(m_newProjectName));
				ImGui::CloseCurrentPopup();
				s_openNewProjectPopup = false;
			}
			ImGui::EndPopup();
		}
		};

	auto ExecutePendingAction = [&](GLFWwindow* window)-> void {
		if (m_pendingAction == "new") {
			s_openNewProjectPopup = true;
		}
		else if (m_pendingAction == "open") {
			std::string filePath;
			if (FileIO::OpenOneFile(filePath, { { "project",".project" } }))
			{
				OpenProjectAndLoadDefaultScene(filePath, projectManager, editorApp);
				m_selectedFolder.clear();
			}
		}
		else if (m_pendingAction == "exit") {
			glfwSetWindowShouldClose(window, true);
		}
		else if (m_pendingAction == "wantOpenProject") {
			std::string filePath(m_wantOpenProjectPathBuffer);
			if (!filePath.empty())
			{
				OpenProjectAndLoadDefaultScene(filePath, projectManager, editorApp);
				m_selectedFolder.clear();
			}
			memset(m_wantOpenProjectPathBuffer, 0, sizeof(m_wantOpenProjectPathBuffer));
		}
		m_pendingAction = "";
		};

	auto IsWorldRunning = [&]()->bool {
		return editorApp && editorApp->Scene().GetEditorState() != EditorWorldState::Editing;
		};

	// 停止运行/暂停，回到编辑态：StopPlayback 会把播放前的快照载回来，世界指针会变
	auto StopPlaybackToEditing = [&]()->void {
		if (!IsWorldRunning())
			return;
		editorApp->Scene().StopPlayback();
		selectedEntity = Entity();
		};

	// 保存项目时顺带把当前场景也存下去
	auto SaveProjectWithScene = [&]()->void {
		if (!projectManager || !projectManager->IsProjectOpen())
			return;
		// 这里只会在编辑态被调用：运行/暂停态的入口已经先走「是否停止运行」确认
		if (editorApp && editorApp->Scene().GetEditorState() != EditorWorldState::Editing)
			return;
		SaveCurrentScene(projectManager);
		projectManager->SaveProject();
		};

	auto StopPlayConfirmPopup = [&]()->void {
		ImGui::OpenPopup("StopPlayConfirmPopup");
		if (ImGui::BeginPopupModal("StopPlayConfirmPopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::Text("当前场景正在运行（或已暂停）。");
			ImGui::Text("需要先停止运行回到编辑态，才能继续这个操作。");
			ImGui::Separator();

			if (ImGui::Button("停止并继续", ImVec2(120, 0))) {
				StopPlaybackToEditing();
				ImGui::CloseCurrentPopup();
				s_openStopPlayConfirmPopup = false;

				if (m_pendingAction == "save") {
					m_pendingAction = "";
					// 没打开项目时，场景资产不属于任何项目，没有可保存的东西，停止运行就够了
					if (projectManager->IsProjectOpen())
						SaveProjectWithScene();
				}
				else if (m_pendingAction == "openScene") {
					// 切场景：停止运行回到编辑态后，再询问是否先保存当前场景
					m_pendingAction = "";
					s_openSceneSwitchConfirmPopup = true;
				}
				else if (s_pendingNeedSaveConfirm && projectManager->IsProjectOpen()) {
					// 有项目才需要问未保存变更；pendingAction 原样留给后续确认流程
					s_openSaveConfirmPopup = true;
				}
				else {
					// 没有项目：直接执行（打开/新建/关闭都不需要问保存）
					ExecutePendingAction(window);
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("取消", ImVec2(120, 0))) {
				ImGui::CloseCurrentPopup();
				s_openStopPlayConfirmPopup = false;
				m_pendingAction = "";
				m_pendingSceneAssetGuid.clear();
			}
			ImGui::EndPopup();
		}
		};

	auto SaveConfirmPopup = [&]()->void {
		ImGui::OpenPopup("SaveConfirmPopup");
		if (ImGui::BeginPopupModal("SaveConfirmPopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::Text("当前项目有未保存的变更.");
			ImGui::Text("是否在继续操作前保存项目?");

			if (ImGui::Button("保存")) {
				SaveProjectWithScene();
				ImGui::CloseCurrentPopup();
				ExecutePendingAction(window);
				m_pendingAction = "";
				s_openSaveConfirmPopup = false;
			}
			ImGui::SameLine();
			if (ImGui::Button("不保存")) {
				ImGui::CloseCurrentPopup();
				ExecutePendingAction(window);
				m_pendingAction = "";
				s_openSaveConfirmPopup = false;
			}
			ImGui::SameLine();
			if (ImGui::Button("取消")) {
				ImGui::CloseCurrentPopup();
				m_pendingAction = "";
				s_openSaveConfirmPopup = false;
			}
			ImGui::EndPopup();
		}
		};

	auto SceneSwitchConfirmPopup = [&]()->void {
		ImGui::OpenPopup("SceneSwitchConfirmPopup");
		if (ImGui::BeginPopupModal("SceneSwitchConfirmPopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::Text("是否先保存当前场景？");
			ImGui::TextDisabled("切换场景后，当前场景未保存的修改将丢失。");

			auto confirmLoad = [&]()->void {
				m_pendingSceneToLoad = m_pendingSceneAssetGuid;
				m_pendingSceneAssetGuid.clear();
				};

			bool close = false;
			if (ImGui::Button("保存", ImVec2(120, 0))) {
				// 保存失败（或用"另存为"时被取消）就不切换，留在当前场景
				if (SaveCurrentScene(projectManager))
					confirmLoad();
				else
					m_pendingSceneAssetGuid.clear();
				close = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("不保存", ImVec2(120, 0))) {
				confirmLoad();
				close = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("取消", ImVec2(120, 0))) {
				m_pendingSceneAssetGuid.clear();
				close = true;
			}
			if (close) {
				ImGui::CloseCurrentPopup();
				s_openSceneSwitchConfirmPopup = false;
			}
			ImGui::EndPopup();
		}
		};

	if (ImGui::BeginMainMenuBar())
	{
		if (ImGui::BeginMenu("文件"))
		{
			// ===== New =====
			if (ImGui::MenuItem("新建项目", "Ctrl+N")) {
				if (!RequestProjectFlow(projectManager, "new", true))
					s_openNewProjectPopup = true;
			}

			// ===== Open =====
			if (ImGui::MenuItem("打开项目", "Ctrl+O")) {
				if (!RequestProjectFlow(projectManager, "open", true)) {
					std::string filePath;
					if (FileIO::OpenOneFile(filePath, { { "project",".project" } }))
					{
						OpenProjectAndLoadDefaultScene(filePath, projectManager, editorApp);
						m_selectedFolder.clear();
					}
				}
			}

			// ===== Save（没打开项目时只用于「停止运行」，因为场景资产属于项目）=====
			if (ImGui::MenuItem("保存项目", "Ctrl+S", false, projectManager->IsProjectOpen() || IsWorldRunning())) {
				if (!RequestProjectFlow(projectManager, "save", false)) {
					if (projectManager->IsProjectOpen())
						SaveProjectWithScene();
				}
			}

			if (ImGui::MenuItem("导入资产", "Ctrl+I", false, projectManager->IsProjectOpen())) {
				if (projectManager->IsProjectOpen())
					s_assetImportPopup.SetVisiable(true);
			}

			ImGui::Separator();
			if (ImGui::MenuItem("关闭", "Alt+F4")) {
				if (!RequestProjectFlow(projectManager, "exit", true))
					glfwSetWindowShouldClose(window, true);
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("编辑"))
		{
			if (ImGui::MenuItem("项目设置", nullptr, false, projectManager && projectManager->IsProjectOpen()))
				openProjectSettings = true;
			ImGui::Separator();
			if (ImGui::MenuItem("撤销", "Ctrl+Z")) {}
			if (ImGui::MenuItem("恢复", "Ctrl+Y")) {}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("场景"))
		{
			if (ImGui::MenuItem("保存场景", nullptr, false,
				editorApp->Scene().GetEditorState() == EditorWorldState::Editing && projectManager && projectManager->IsProjectOpen()))
				SaveCurrentScene(projectManager);
			// 风险提示：guid 为空（从未保存过的临时场景）或 guid 非空但数据库里找不到对应资产
			// （很可能是刚被删除/移动）时，提前用黄色文字提醒——不要等用户点了保存才发现。
			if (projectManager && projectManager->IsProjectOpen())
			{
				if (m_currentSceneAssetGuid.empty())
				{
					ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.0f, 1.0f), "当前场景尚未保存为资产文件，继续操作可能丢失全部内容。");
				}
				else
				{
					auto database = projectManager->GetDatabase();
					auto meta = database ? database->GetAssetMetaByGuid(m_currentSceneAssetGuid) : nullptr;
					if (!meta || meta->type != AssetType::Scene)
						ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.0f, 1.0f), "当前场景资产已找不到（可能被删除或移动），保存将另存为新文件。");
				}
			}
			const bool canSetDefaultScene = editorApp->Scene().GetEditorState() == EditorWorldState::Editing
				&& projectManager && projectManager->IsProjectOpen() && !m_currentSceneAssetGuid.empty();
			if (ImGui::MenuItem("设为默认场景", nullptr, false, canSetDefaultScene))
				projectManager->SetDefaultSceneGUID(m_currentSceneAssetGuid);
			ImGui::Separator();
			RenderOptionPanels::DrawMenu();		// 「渲染参数」二级菜单：各组参数的独立浮动面板
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("窗口"))
		{
			ImGui::MenuItem("场景");
			ImGui::MenuItem("场景对象");
			ImGui::MenuItem("对象属性");
			ImGui::MenuItem("项目管理");
			ImGui::Separator();
			bool thumbnails = AssetThumbnails::IsEnabled();
			if (ImGui::MenuItem("资产缩略图", nullptr, &thumbnails))
				AssetThumbnails::SetEnabled(thumbnails);
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("资产浏览器里的贴图 / 精灵 / 动图显示内容缩略图（后台生成，不加载资产）。关掉后显示类型图标");
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("添加"))
		{
			if (ImGui::BeginMenu("光源"))
			{
				if (ImGui::MenuItem("平行光"))
				{
					WantToAddDirLight = true;
				}
				if (ImGui::MenuItem("点光源"))
				{
					WantToAddPointLight = true;
				}
				if (ImGui::MenuItem("聚光"))
				{
					WantToAddSpotLight = true;
				}
				if (ImGui::MenuItem("面光源"))
				{
					WantToAddAreaLight = true;
				}
				ImGui::EndMenu();
			}
			if (ImGui::BeginMenu("几何体"))
			{
				if (ImGui::MenuItem("立方体"))
				{
					WantToAddCube = true;
				}
				if (ImGui::MenuItem("球体"))
				{
					WantToAddSphere = true;
				}
				ImGui::EndMenu();
			}
			if (ImGui::MenuItem("空实体"))
			{
				WantToAddEmptyEntity = true;
			}
			if (ImGui::MenuItem("DDGI 体积"))
			{
				WantToAddDDGIVolume = true;
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("调试"))
		{
			ImGui::MenuItem("渲染性能", nullptr, &RenderProfilerPanel::Visible());
			ImGui::MenuItem("逻辑性能", nullptr, &LogicProfilerPanel::Visible());
			ImGui::MenuItem("DDGI 调试", nullptr, &DDGIEditor::DebugWindowVisible());

			// 阴影调试：只对场景里选中的、启用了的方向光生效，替换直接光颜色（运行时状态，不保存进场景）。
			// 没有选中方向光时画面正常显示
			if (editorApp && ImGui::BeginMenu("阴影调试"))
			{
				using ShadowDebugMode = Scene3DRenderOption::ShadowDebugMode;
				struct Item { const char* name; ShadowDebugMode mode; const char* tip; };
				static const Item items[] = {
					{ "关闭", ShadowDebugMode::Off, nullptr },
					{ "级联着色", ShadowDebugMode::Cascade, "红 0 / 绿 1 / 蓝 2 / 黄 3，阴影处变暗，渐隐段带斜纹\n品红斜纹：接收点投影出了所选级联范围\n黑白斜纹：一个级联都没分到；暗灰：超出阴影距离" },
					{ "阴影结果", ShadowDebugMode::ShadowFactor, "白 = 受光，黑 = 阴影（已含渐隐）" },
					{ "阴影图内容", ShadowDebugMode::ShadowMapContent, "接收点处阴影图存了什么：\n青 = 空（这里没有物体画进阴影图：被剔除或被裁掉）\n红 = 有更近的遮挡物；绿 = 只有接收面自己" },
				};
				auto option = editorApp->GetOption();
				bool changed = false;
				for (const Item& item : items)
				{
					if (ImGui::MenuItem(item.name, nullptr, option.shadowDebugMode == item.mode))
					{
						option.shadowDebugMode = item.mode;
						changed = true;
					}
					if (item.tip && ImGui::IsItemHovered())
						ImGui::SetTooltip("%s", item.tip);
				}
				ImGui::Separator();
				ImGui::TextDisabled("选中一个启用了的方向光实体后生效");
				ImGui::TextDisabled("暗紫 = 选中的方向光没开投影");
				if (changed)
					editorApp->SetOption(option);
				ImGui::EndMenu();
			}
			ImGui::EndMenu();
		}

		ImGui::EndMainMenuBar();
	}

	if (s_openStopPlayConfirmPopup) {
		StopPlayConfirmPopup();
	}
	if (s_openSceneSwitchConfirmPopup) {
		SceneSwitchConfirmPopup();
	}
	if (s_openSaveConfirmPopup) {
		SaveConfirmPopup();
	}
	if (s_openNewProjectPopup) {
		NewProjectPopup();
	}
	DrawProjectSettings(projectManager, editorApp, openProjectSettings);
	if (!s_sceneSaveErrorMessage.empty()) {
		ImGui::OpenPopup("SceneSaveErrorPopup");
		if (ImGui::BeginPopupModal("SceneSaveErrorPopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			ImGui::TextUnformatted(s_sceneSaveErrorMessage.c_str());
			if (ImGui::Button("确定")) {
				s_sceneSaveErrorMessage.clear();
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
	}
	DrawImageConvertConfirm();
	if (s_assetImportPopup.GetVisiable()) {
		s_assetImportPopup.DrawPopup(projectManager);
	}
}

void ImguiLayout::DrawPlayControls(EditorApp* editorApp, ProjectManager* projectManager)
{
	ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x, viewport->Pos.y + ImGui::GetFrameHeight()));
	ImGui::SetNextWindowSize(ImVec2(viewport->Size.x, 38.f));
	ImGui::SetNextWindowViewport(viewport->ID);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f, 5.f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
	ImGui::Begin("##PlayControls", nullptr,
		ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
		| ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
	const EditorWorldState editorState = editorApp->Scene().GetEditorState();
	const bool playing = editorState == EditorWorldState::Playing;
	const bool inputDetached = editorApp->Scene().GetHostInputMode() == EditorInputMode::EditorInput;
	const char* detachHint = inputDetached
		? "Ctrl+Alt+Shift+E / 点击视口 返回游戏输入"
		: "Ctrl+Alt+Shift+E 释放鼠标";
	const char* stateLabel = editorState == EditorWorldState::Playing ? "Playing" :
		editorState == EditorWorldState::Paused ? "Paused" : "Editing";
	const char* primaryLabel = editorState == EditorWorldState::Editing ? "Play" :
		editorState == EditorWorldState::Playing ? "Pause" : "Resume";
	const ImGuiStyle& style = ImGui::GetStyle();
	const float checkboxBaseWidth = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x;
	auto buttonWidth = [&](const char* label) { return ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.f; };
	auto checkboxWidth = [&](const char* label) { return checkboxBaseWidth + ImGui::CalcTextSize(label).x; };
	// 整行内容一起居中：状态 + 快捷键提示 + 播放按钮 + 视口显示开关 + 物理调试工具条
	float rowWidth = ImGui::CalcTextSize(stateLabel).x;
	if (playing)
		rowWidth += 8.0f + ImGui::CalcTextSize(detachHint).x;
	rowWidth += style.ItemSpacing.x + buttonWidth(primaryLabel);
	if (editorState != EditorWorldState::Editing)
		rowWidth += style.ItemSpacing.x + buttonWidth("Stop");
	rowWidth += 24.0f + checkboxWidth("3D")
		+ style.ItemSpacing.x + checkboxWidth("2D")
		+ style.ItemSpacing.x + checkboxWidth("UI")
		+ 16.0f + checkboxWidth("图标")
		+ style.ItemSpacing.x + checkboxWidth("包围盒")
		+ 16.0f + ImGui::GetFontSize() * 4.0f + style.ItemInnerSpacing.x + ImGui::CalcTextSize("碰撞体").x;
	if (PhysicsDebugView::GetMode() != PhysicsDebugView::Mode::Off)
		rowWidth += style.ItemSpacing.x + checkboxWidth("AABB") + style.ItemSpacing.x + checkboxWidth("接触点");
	ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetWindowWidth() - rowWidth) * 0.5f));
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(stateLabel);
	if (playing)
	{
		ImGui::SameLine(0.0f, 8.0f);
		ImGui::TextDisabled("%s", detachHint);
	}
	ImGui::SameLine();
	if (editorApp->Scene().GetEditorState() == EditorWorldState::Editing)
	{
		if (ImGui::Button("Play"))
			editorApp->Scene().PlayWorld();
	}
	else if (editorApp->Scene().GetEditorState() == EditorWorldState::Playing)
	{
		if (ImGui::Button("Pause"))
			editorApp->Scene().PauseWorld();

		std::string sceneAsset;

		bool wantQuit = editorApp->Runtime().TakeQuitRequest();
		bool wantChangeScene = editorApp->Scene().HasPendingSceneChange();
		if (wantQuit)
		{
			editorApp->Scene().StopPlayback();
			selectedEntity = Entity();
		}
		else
		{
			if (wantChangeScene && editorApp->Scene().PumpSceneChanges())
			{
				selectedEntity = Entity();
			}
		}
	}
	else
	{
		if (ImGui::Button("Resume"))
			editorApp->Scene().ContinueWorld();
	}

	if (editorApp->Scene().GetEditorState() != EditorWorldState::Editing)
	{
		ImGui::SameLine();
		if (ImGui::Button("Stop"))
		{
			editorApp->Scene().StopPlayback();
			selectedEntity = Entity();
		}
	}

	// 视口三层显示开关：只影响编辑器视口；关掉的层不参与点选。3D 关掉时整帧不跑 3D 渲染
	{
		auto visibility = editorApp->GetLayerVisibility();
		bool changed = false;
		ImGui::SameLine(0.0f, 24.0f);
		changed |= ImGui::Checkbox("3D", &visibility.layer3D);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("显示 3D 层（关掉时不跑 3D 渲染，也不能点选 3D 物体）");
		ImGui::SameLine();
		changed |= ImGui::Checkbox("2D", &visibility.layer2D);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("显示 2D 层（精灵、动图；关掉时也不能点选 2D 物体）");
		ImGui::SameLine();
		changed |= ImGui::Checkbox("UI", &visibility.layerUI);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("显示 UI 层（关掉时 UI 也不响应点击）");
		ImGui::SameLine(0.0f, 16.0f);
		ImGui::Checkbox("图标", &ViewportIcons::Visible());
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("显示灯光、相机、DDGI 体积、特效、音源、空实体的视口图标（关掉时也不能点选它们；3D 层关掉时不显示）");
		ImGui::SameLine();
		ImGui::Checkbox("包围盒", &g_showSelectionBounds);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("选中物体的3D/2D包围盒（青色）");
		ImGui::SameLine(0.0f, 16.0f);
		PhysicsDebugView::DrawToolbar();
		if (changed)
			editorApp->SetLayerVisibility(visibility);
	}
	ImGui::End();
	ImGui::PopStyleVar(3);
}

void ImguiLayout::SetDockspace(bool firstFrame)
{
	ImGuiViewport* viewport = ImGui::GetMainViewport();

	// 设置窗口位置和大小：为主菜单和播放控制条预留空间
	float menuBarHeight = ImGui::GetFrameHeight();
	float statusBarHeight = ImGui::GetFrameHeightWithSpacing();
	constexpr float playControlsHeight = 38.f;

	ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x, viewport->Pos.y + menuBarHeight + playControlsHeight));
	ImGui::SetNextWindowSize(ImVec2(viewport->Size.x, viewport->Size.y - menuBarHeight - playControlsHeight - statusBarHeight));

	ImGui::SetNextWindowViewport(viewport->ID);

	// 使用 PushStyleVar 让窗口背景完全透明
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

	// 窗口标志
	ImGuiWindowFlags window_flags =
		ImGuiWindowFlags_NoDocking |
		ImGuiWindowFlags_NoTitleBar |
		ImGuiWindowFlags_NoCollapse |
		ImGuiWindowFlags_NoResize |
		ImGuiWindowFlags_NoMove |
		ImGuiWindowFlags_NoBringToFrontOnFocus |
		ImGuiWindowFlags_NoNavFocus |
		ImGuiWindowFlags_NoBackground;

	// 用 "##" 隐藏窗口名称，但仍然保留 ID
	ImGui::Begin("##MainDockSpaceContainer", nullptr, window_flags);
	ImGui::PopStyleVar(3);

	// 创建 Dockspace
	ImGuiID dockspace_id = ImGui::GetID("MainDockSpace");
	ImGui::DockSpace(dockspace_id, ImVec2(0, 0), ImGuiDockNodeFlags_PassthruCentralNode | ImGuiDockNodeFlags_AutoHideTabBar);

	// ============ 3. 设置初始布局（仅第一帧） ============
	if (firstFrame)
	{
		// 清除已有布局
		ImGui::DockBuilderRemoveNode(dockspace_id);
		ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
		ImGui::DockBuilderSetNodeSize(dockspace_id, ImVec2(viewport->Size.x, viewport->Size.y - menuBarHeight - playControlsHeight - statusBarHeight));

		ImGuiID dock_left, dock_right, dock_bottom_left, dock_bottom_right, dock_center, dock_left_bottom;


		// 分割布局
		ImGui::DockBuilderSplitNode(dockspace_id, ImGuiDir_Left, 0.20f, &dock_left, &dock_right);
		ImGui::DockBuilderSplitNode(dock_right, ImGuiDir_Right, 0.25f, &dock_right, &dock_center);
		ImGui::DockBuilderSplitNode(dock_left, ImGuiDir_Down, 0.30f, &dock_left_bottom, &dock_left);
		ImGui::DockBuilderSplitNode(dock_center, ImGuiDir_Down, 0.25f, &dock_bottom_left, &dock_center);
		ImGui::DockBuilderSplitNode(dock_bottom_left, ImGuiDir_Right, 0.75f, &dock_bottom_right, &dock_bottom_left);


		// 停靠窗口
		ImGui::DockBuilderDockWindow("Scene Objects", dock_left);
		ImGui::DockBuilderDockWindow("Options", dock_left_bottom);
		ImGui::DockBuilderDockWindow("Properties", dock_right);
		ImGui::DockBuilderDockWindow("Folder Tree", dock_bottom_left);
		ImGui::DockBuilderDockWindow("Folder", dock_bottom_right);
		ImGui::DockBuilderDockWindow("Scene View", dock_center);

		ImGui::DockBuilderFinish(dockspace_id);
	}

	ImGui::End();  // 结束 Dockspace 容器窗口
}

void ImguiLayout::DropFile(const std::string& filePathStr, ProjectManager* projectManager, const ImVec2& mousePos)
{
	fs::path filePath(filePathStr);
	if (filePath.string().empty())
		return;

	// 拖入项目文件
	if (filePath.extension().string() == ".project")
	{
		memset(m_wantOpenProjectPathBuffer, 0, sizeof(m_wantOpenProjectPathBuffer));
		strcpy(m_wantOpenProjectPathBuffer, filePath.string().c_str());

		// 运行中先问是否停止运行；没有项目则直接打开
		if (!RequestProjectFlow(projectManager, "wantOpenProject", true)) {
			m_wantOpenProjectPathBuffer[0] = '\0';
			OpenProjectAndLoadDefaultScene(filePath.string(), projectManager, EditorApp::Instance());
			m_selectedFolder.clear();
		}
	}
	else if (projectManager->IsProjectOpen())	// 导入资产
	{
		std::string targetWindow = GetWindowAtPosition(mousePos);

		// 文件夹内容放在 "Folder" 窗口的子窗口里，子窗口名是 "Folder/..."
		if (targetWindow == "Folder" || targetWindow.starts_with("Folder/"))
		{
			std::string importFolerPath = m_selectedFolder.empty() || m_selectedFolder == "." ?
				projectManager->GetProjectFolderFullPath()
				: projectManager->GetProjectAssetFullPath(m_selectedFolder);
			fs::path importPath = fs::path(importFolerPath) / filePath.filename().string();
			s_assetImportPopup.SetImportPath(importPath.string());// 导入到资产浏览器当前文件夹
		}

		s_assetImportPopup.SetFilePath(filePath.string());
		s_assetImportPopup.SetVisiable(true);
	}
}

void ImguiLayout::DropFolder(const std::string& folderPath, ProjectManager* projectManager, const ImVec2& mousePos)
{
	std::vector<fs::path> files;
	try {
		for (const auto& entry : fs::directory_iterator(folderPath)) {
			if (entry.is_regular_file()) {
				files.push_back(entry.path());
			}
		}
	}
	catch (...) {
		return;
	}

	bool hasOpenProject = false;
	for (auto& filePath : files)
	{
		if (filePath.extension().string() == ".project")
		{
			memset(m_wantOpenProjectPathBuffer, 0, sizeof(m_wantOpenProjectPathBuffer));
			strcpy(m_wantOpenProjectPathBuffer, filePath.string().c_str());
			hasOpenProject = true;

			if (!RequestProjectFlow(projectManager, "wantOpenProject", true)) {
				m_wantOpenProjectPathBuffer[0] = '\0';
				OpenProjectAndLoadDefaultScene(filePath.string(), projectManager, EditorApp::Instance());
				m_selectedFolder.clear();
			}
			break;
		}
	}

	if (!hasOpenProject)
	{

		memset(m_newProjectPathBuffer, 0, sizeof(m_newProjectPathBuffer));
		strcpy(m_newProjectPathBuffer, folderPath.c_str());
		if (!RequestProjectFlow(projectManager, "new", true))
			s_openNewProjectPopup = true;
	}
}

void ImguiLayout::HandleAssetDrop(const AssetMeta& meta, EditorApp* editorApp, ProjectManager* projectManager, const ImVec2& viewportPos, const ImVec2& viewportSize, const ViewportDropTarget& target)
{
	// 获取鼠标在场景中的世界坐标位置
	ImVec2 mousePos = ImGui::GetMousePos();
	//glm::vec3 worldPos = GetMouseWorldPosition(mousePos, editorApp, viewportPos, viewportSize);


	auto assetObject = projectManager->LoadAsset(meta.guid);
	if (!assetObject)
		return;

	// 拖放目标在拖动过程中就拾取好了（ResolveDropTarget）：
	//   模型摆在鼠标下的网格表面上，没有命中表面时摆在鼠标射线前方 15 米；脚本 / UI / 材质挂到鼠标下的实体上
	const glm::vec3 dropPosition = target.hasSurface ? target.surfacePosition : target.rayOrigin + target.rayDirection * 15.f;
	auto dropEntity = [&](World& world) -> Entity {
		return (target.entity && world.IsValidWorldEntity(target.entity)) ? target.entity : Entity();
		};

	switch (meta.type)
	{
	case AssetType::StaticMesh:
	{
		if (auto meshes = assetObject->AsStaticMesh(); !meshes.empty())
		{
			auto model = std::make_shared<StaticModel>();
			for (auto& info : meshes)
				model->AddMesh(info.mesh, std::make_shared<Material>(), info.meshLod);
			model->SetAssetGUID(meta.guid);

			auto entity = editorApp->Scene().CreateStaticModelEntity(model);
			if (!entity)
				return;

			if (auto trans = entity.tryGetComponent<Transform>())
			{
				editorApp->GetWorld()->SubmitCommand([&](World& world)
					{
						trans->position = dropPosition;

					}).get();
			}

		}
		break;
	}
	case AssetType::SkinnedMesh:
	{
		if (auto meshes = assetObject->AsSkinnedMesh(); !meshes.empty())
		{
			auto model = std::make_shared<SkinnedModel>();
			for (auto mesh : meshes)
				model->AddMesh(mesh, std::make_shared<Material>());
			model->SetAssetGUID(meta.guid);

			auto entity = editorApp->Scene().CreateSkinnedModelEntity(model);
			if (!entity)
				return;

			if (auto trans = entity.tryGetComponent<Transform>())
			{
				editorApp->GetWorld()->SubmitCommand([&](World& world)
					{
						trans->position = dropPosition;

					}).get();
			}

		}
		break;
	}
	case AssetType::Texture:
	{
		if (auto texture = assetObject->AsTexture())
		{
			editorApp->GetWorld()->SubmitCommand([&](World& world)
				{
					Entity entity = dropEntity(world);
					if (!entity)
						return;

					auto* light = entity.tryGetComponent<RenderLight>();
					if (!light || light->type != LightType::Area)
						return;
					auto* data = light->GetData<AreaLightData>();
					if (!data)
						return;

					data->textureGUID = meta.guid;

					// 同步运行时组件:有就更新,没有就新增;生成512拷贝+mip很重(blit+生成mip链),编辑器里立即做一次,
					// 不等下次 OpenScene,否则编辑器里看不到效果
					auto dest = RenderHelper::BuildAreaLightTexture(texture);
					if (!dest)
						return;
					if (auto* runtime = entity.tryGetComponent<AreaLightTextureRuntime>())
					{
						runtime->texture = dest;
						runtime->sourceGUID = meta.guid;
					}
					else
						entity.addComponent<AreaLightTextureRuntime>(dest, meta.guid);
				}).get();
		}
		break;
	}
	case AssetType::Sprite:
	case AssetType::AnimatedImage:
	{
		// 2D：在鼠标位置（换算到当前 2D 相机下的世界坐标）建一个精灵 / 动图实体
		auto world = editorApp->GetWorld();
		if (!world)
			break;
		world->SubmitCommand([&](World& w)
			{
				const auto camera = RenderSystem::GetActiveCamera2D(w);
				const auto view = VKRenderContext::ComputeView2D(camera,
					static_cast<uint32_t>(std::max(1.0f, viewportSize.x)), static_cast<uint32_t>(std::max(1.0f, viewportSize.y)));
				const glm::vec2 position = view.ScreenToWorld(glm::vec2(mousePos.x - viewportPos.x, mousePos.y - viewportPos.y));
				Sprite2DEditor::Create2DEntity(w, meta, position);
			}).get();
		break;
	}
	case AssetType::Material:
	{
		if (auto material = assetObject->AsMaterial())
		{
			editorApp->GetWorld()->SubmitCommand([&](World& world)
				{

					Entity entity = dropEntity(world);
					if (!entity)
						return;

					auto rModel = entity.tryGetComponent<RenderStaticModel>();
					if (!rModel || !rModel->model)
						return;
					if (rModel->model->GetMeshInfos().size() == 1)
					{
						const auto& currentMaterial = rModel->model->GetMeshInfos()[0].material;
						if (material->GetAssetGUID().empty()
							&& currentMaterial && !currentMaterial->GetAssetGUID().empty())
							return;

						auto instanceModel = rModel->model->Clone(false, false);
						auto& meshInfos = instanceModel->GetMeshInfos();
						meshInfos[0].material = material;
						rModel->model = std::move(instanceModel);
						const auto& materialGuid = material->GetAssetGUID();
						if (materialGuid.empty())
							rModel->materialOverrides[0] = ModelMaterialOverride::FromProperties(material->GetProperties());
						else
							rModel->materialOverrides[0] = ModelMaterialOverride::FromAsset(materialGuid);
					}

				}).get();
		}
		break;
	}
	case AssetType::StaticModel:
	{
		if (auto model = assetObject->AsStaticModel())
		{
			auto entity = editorApp->Scene().CreateStaticModelEntity(model);
			if (!entity)
				return;

			if (auto trans = entity.tryGetComponent<Transform>())
			{
				editorApp->GetWorld()->SubmitCommand([&](World& world)
					{
						trans->position = dropPosition;

					}).get();

			}
		}
		break;
	}
	case AssetType::SkinnedModel:
	{
		if (auto model = assetObject->AsSkinnedModel())
		{
			auto entity = editorApp->Scene().CreateSkinnedModelEntity(model);
			if (!entity)
				return;

			if (auto trans = entity.tryGetComponent<Transform>())
			{
				editorApp->GetWorld()->SubmitCommand([&](World& world)
					{
						trans->position = dropPosition;

					}).get();
			}
		}
		break;
	}
	case AssetType::Scene:
	{
		RequestOpenScene(projectManager, meta.guid);
		break;
	}
	case AssetType::Audio:
	{
		if (target.entity)
			ApplyAudioAsset(target.entity, meta);
		break;
	}
	case AssetType::Script:
	{
		auto world = editorApp->GetWorld();
		if (Entity entity = world ? dropEntity(*world) : Entity())
			ApplyScriptAsset(entity, meta, projectManager);
		break;
	}
	case AssetType::UiDocument:
	{
		auto world = editorApp->GetWorld();
		if (Entity entity = world ? dropEntity(*world) : Entity())
			ApplyUIAsset(entity, meta, projectManager);
		break;
	}
	case AssetType::HdrEnvironment:
	{
		auto environment = assetObject->AsEnvironment();
		auto cube = environment ? environment->GetBackground() : nullptr;
		editorApp->GetWorld()->SubmitCommand([&](World& world)
			{
				Entity entity = dropEntity(world);
				if (!entity)
					return;
				auto* skybox = entity.tryGetComponent<SkyBox>();
				if (!skybox)
					return;
				skybox->environmentGuid = meta.guid;
				skybox->cube = cube;
			}).get();
		break;
	}
	}
}

void ImguiLayout::ApplyScriptAsset(Entity target, const AssetMeta& meta, ProjectManager* projectManager)
{
	if (!target || !projectManager || meta.type != AssetType::Script)
		return;
	auto asset = projectManager->LoadAsset(meta.guid);
	auto source = asset ? asset->AsScript() : nullptr;
	if (!source)
		return;
	auto world = target.getWorld();
	if (!world)
		return;
	auto assign = [target, source](World& activeWorld) {
		if (!activeWorld.IsValidWorldEntity(target))
			return;
		auto script = target.tryGetComponent<Script>();
		if (!script)
			script = &target.addComponent<Script>();
		script->data = source;
		script->needReload = true;
		};
	if (world->isRunning())
		world->SubmitCommand(assign).get();
	else
		assign(*world);
}

void ImguiLayout::ApplyUIAsset(Entity target, const AssetMeta& meta, ProjectManager* projectManager)
{
	if (!target || !projectManager || meta.type != AssetType::UiDocument)
		return;

	auto world = target.getWorld();
	if (!world)
		return;

	const AssetGUID guid = meta.guid;

	// 新挂上的 UIView 给个默认视图名（main.ui → "main"），模块就能直接 FindDoc；
	// 已有的视图名不动，想改在属性面板里改。
	std::string defaultViewName = meta.name;
	if (defaultViewName.size() > 3)
	{
		std::string tail = defaultViewName.substr(defaultViewName.size() - 3);
		std::transform(tail.begin(), tail.end(), tail.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (tail == ".ui")
			defaultViewName.resize(defaultViewName.size() - 3);
	}

	auto assign = [target, guid, defaultViewName](World& activeWorld) {
		if (!activeWorld.IsValidWorldEntity(target))
			return;
		auto view = target.tryGetComponent<UIView>();
		if (!view)
			view = &target.addComponent<UIView>();
		view->documentGuid = guid;
		if (view->viewName.empty())
			view->viewName = defaultViewName;
		view->needReload = true;
		};

	if (world->isRunning())
		world->SubmitCommand(assign).get();
	else
		assign(*world);
}

void ImguiLayout::HandleUIAssetFileDrop(const std::string& filePath, Entity target, ProjectManager* projectManager)
{
	if (filePath.empty() || !target || !projectManager || !projectManager->IsProjectOpen())
		return;

	std::error_code ec;
	fs::path fullPath = fs::weakly_canonical(filePath, ec);
	if (ec)
		fullPath = fs::absolute(filePath, ec).lexically_normal();

	fs::path destination = fullPath;
	fs::path projectPath = fs::weakly_canonical(projectManager->GetProjectFolderFullPath(), ec);
	fs::path relativePath = fullPath.lexically_relative(projectPath);
	if (ec || relativePath.empty() || relativePath.is_absolute() || *relativePath.begin() == "..")
		destination = projectPath / "Assets" / "Others" / fullPath.filename();

	s_assetImportPopup.SetFilePath(fullPath.string());
	s_assetImportPopup.SetImportPath(destination.string());
	s_assetImportPopup.SetImportCallback([target, projectManager](const std::vector<AssetMeta>& importedMetas) {
		for (const auto& importedMeta : importedMetas)
			ApplyUIAsset(target, importedMeta, projectManager);
		});
	s_assetImportPopup.SetVisiable(true);
}

void ImguiLayout::ApplyAudioAsset(Entity target, const AssetMeta& meta)
{
	if (!target || meta.type != AssetType::Audio)
		return;
	auto world = target.getWorld();
	if (!world)
		return;
	const AssetGUID guid = meta.guid;
	auto assign = [target, guid](World& activeWorld) {
		if (!activeWorld.IsValidWorldEntity(target))
			return;
		auto* source = target.tryGetComponent<AudioSource>();
		if (!source)
			source = &target.addComponent<AudioSource>();
		source->audioGuid = guid;
		source->info.reset();
		source->Stop();
		};
	if (world->isRunning())
		world->SubmitCommand(assign).get();
	else
		assign(*world);
}

void ImguiLayout::HandleAudioAssetFileDrop(const std::string& filePath, Entity target, ProjectManager* projectManager)
{
	if (filePath.empty() || !target || !projectManager || !projectManager->IsProjectOpen())
		return;

	std::error_code ec;
	fs::path fullPath = fs::weakly_canonical(filePath, ec);
	if (ec)
		fullPath = fs::absolute(filePath, ec).lexically_normal();
	fs::path projectPath = fs::weakly_canonical(projectManager->GetProjectFolderFullPath(), ec);
	fs::path relativePath = fullPath.lexically_relative(projectPath);
	fs::path destination = (ec || relativePath.empty() || relativePath.is_absolute() || *relativePath.begin() == "..")
		? projectPath / "Assets" / "Audio" / fullPath.filename()
		: fullPath;

	s_assetImportPopup.SetFilePath(fullPath.string());
	s_assetImportPopup.SetImportPath(destination.string());
	s_assetImportPopup.SetAssetType(AssetType::Audio);
	s_assetImportPopup.SetImportCallback([target](const std::vector<AssetMeta>& metas) {
		for (const auto& meta : metas)
			ApplyAudioAsset(target, meta);
		});
	s_assetImportPopup.SetVisiable(true);
}

void ImguiLayout::HandleScriptFileDrop(const std::string& filePath, Entity target, ProjectManager* projectManager)
{
	if (filePath.empty() || !target || !projectManager || !projectManager->IsProjectOpen())
		return;

	std::error_code ec;
	fs::path fullPath = fs::weakly_canonical(filePath, ec);
	if (ec)
		fullPath = fs::absolute(filePath, ec).lexically_normal();

	fs::path destination = fullPath;
	fs::path projectPath = fs::weakly_canonical(projectManager->GetProjectFolderFullPath(), ec);
	fs::path relativePath = fullPath.lexically_relative(projectPath);
	if (ec || relativePath.empty() || relativePath.is_absolute() || *relativePath.begin() == "..")
		destination = projectPath / "Assets" / "Others" / fullPath.filename();

	s_assetImportPopup.SetFilePath(fullPath.string());
	s_assetImportPopup.SetImportPath(destination.string());
	s_assetImportPopup.SetImportCallback([target, projectManager](const std::vector<AssetMeta>& importedMetas) {
		for (const auto& importedMeta : importedMetas)
			ApplyScriptAsset(target, importedMeta, projectManager);
		});
	s_assetImportPopup.SetVisiable(true);
}

namespace
{
	// 转资产前发现同一张图已经有同类资产时的确认框
	struct ImageConvertConfirm
	{
		bool pending = false;
		std::string title;					// 例如"从贴图 xxx 生成精灵"
		std::vector<AssetMeta> existing;		// 已有的同类资产
		std::function<void()> proceed;			// 仍然新建：打开导入弹窗
		std::function<void(const AssetMeta&)> useExisting;	// 用已有的（可为空：只是生成资产时没有"用"这个说法）
	};
	ImageConvertConfirm s_imageConvertConfirm;

	// 导入回调里挑出指定类型的那个新资产交给调用方
	std::function<void(const std::vector<AssetMeta>&)> PickCreated(AssetType type, std::function<void(const AssetMeta&)> onCreated)
	{
		return [type, onCreated = std::move(onCreated)](const std::vector<AssetMeta>& metas)
			{
				if (!onCreated)
					return;
				for (const auto& created : metas)
				{
					if (created.type == type)
					{
						onCreated(created);
						return;
					}
				}
			};
	}
}

bool ImguiLayout::RequestSpriteFromTexture(const AssetGUID& textureGuid, ProjectManager* projectManager, std::function<void(const AssetMeta&)> onCreated)
{
	if (!projectManager || !projectManager->IsProjectOpen())
		return false;
	auto database = projectManager->GetDatabase();
	auto textureMeta = database ? database->GetAssetMetaByGuid(textureGuid) : nullptr;
	if (!textureMeta || textureMeta->type != AssetType::Texture)
		return false;

	TextureAssetDescription desc;
	if (!desc.LoadFromFile(projectManager->GetProjectAssetFullPath(textureMeta->path)) || desc.GetPath().empty())
		return false;

	// 原图已经在工程里：源路径和目标路径相同，导入时不会再复制一份
	const std::string source = projectManager->GetProjectAssetFullPath(desc.GetPath());
	const TextureConfig config = desc.GetConfig();
	const std::string textureName = textureMeta->name;
	auto openImport = [source, config, textureName, onCreated]()
		{
			s_assetImportPopup.SetFilePath(source);
			s_assetImportPopup.SetImportPath(source);
			s_assetImportPopup.SetAssetType(AssetType::Sprite);
			s_assetImportPopup.SetImage2DConfig(config);
			s_assetImportPopup.SetHint(std::format("从贴图 {} 生成精灵：用同一张原图，导入配置默认取这张贴图的", textureName));
			s_assetImportPopup.SetImportCallback(PickCreated(AssetType::Sprite, onCreated));
			s_assetImportPopup.SetVisiable(true);
		};

	auto existing = projectManager->FindImageAssetsFromSource(AssetType::Sprite, desc.GetPath());
	if (existing.empty())
	{
		openImport();
		return true;
	}
	s_imageConvertConfirm.pending = true;
	s_imageConvertConfirm.title = std::format("从贴图 {} 生成精灵", textureName);
	s_imageConvertConfirm.existing = std::move(existing);
	s_imageConvertConfirm.proceed = openImport;
	s_imageConvertConfirm.useExisting = onCreated;
	return true;
}

bool ImguiLayout::RequestTextureFromSprite(const AssetGUID& spriteGuid, ProjectManager* projectManager, std::function<void(const AssetMeta&)> onCreated)
{
	if (!projectManager || !projectManager->IsProjectOpen())
		return false;
	auto database = projectManager->GetDatabase();
	auto spriteMeta = database ? database->GetAssetMetaByGuid(spriteGuid) : nullptr;
	if (!spriteMeta || spriteMeta->type != AssetType::Sprite)
		return false;

	SpriteAssetDescription desc;
	if (!desc.LoadFromFile(projectManager->GetProjectAssetFullPath(spriteMeta->path)) || desc.GetPath().empty())
		return false;

	// 精灵只存了过滤方式和 sRGB；贴图的其它配置（环绕、各向异性）用默认值，可以在弹窗里改
	const TextureConfig spriteConfig = desc.GetConfig();
	TextureConfig config;
	config.minFilter = spriteConfig.minFilter;
	config.magFilter = spriteConfig.magFilter;
	config.gammaCorrection = spriteConfig.gammaCorrection;

	const std::string source = projectManager->GetProjectAssetFullPath(desc.GetPath());
	const std::string spriteName = spriteMeta->name;
	auto openImport = [source, config, spriteName, onCreated]()
		{
			s_assetImportPopup.SetFilePath(source);
			s_assetImportPopup.SetImportPath(source);
			s_assetImportPopup.SetAssetType(AssetType::Texture);
			s_assetImportPopup.SetTextureConfig(config);
			s_assetImportPopup.SetHint(std::format("从精灵 {} 生成贴图：用同一张原图，过滤方式和 Gamma 默认取这个精灵的", spriteName));
			s_assetImportPopup.SetImportCallback(PickCreated(AssetType::Texture, onCreated));
			s_assetImportPopup.SetVisiable(true);
		};

	auto existing = projectManager->FindImageAssetsFromSource(AssetType::Texture, desc.GetPath());
	if (existing.empty())
	{
		openImport();
		return true;
	}
	s_imageConvertConfirm.pending = true;
	s_imageConvertConfirm.title = std::format("从精灵 {} 生成贴图", spriteName);
	s_imageConvertConfirm.existing = std::move(existing);
	s_imageConvertConfirm.proceed = openImport;
	s_imageConvertConfirm.useExisting = onCreated;
	return true;
}

bool ImguiLayout::RequestInPlaceImport(const std::string& filePath, ProjectManager* projectManager)
{
	if (!projectManager || !projectManager->IsProjectOpen() || filePath.empty())
		return false;

	std::error_code ec;
	fs::path fullPath = fs::weakly_canonical(filePath, ec);
	if (ec)
		fullPath = fs::absolute(filePath, ec).lexically_normal();
	std::error_code fileEc;
	if (fullPath.empty() || !fs::is_regular_file(fullPath, fileEc))
		return false;

	// 源路径 = 导入目标路径 = 当前文件本身：ProjectManager 的导入函数在两者相同时不会复制文件
	s_assetImportPopup.SetFilePath(fullPath.string());
	s_assetImportPopup.SetImportPath(fullPath.string());
	s_assetImportPopup.SetHint("原地导入");
	s_assetImportPopup.SetImportCallback(nullptr);
	s_assetImportPopup.SetVisiable(true);
	return true;
}

void ImguiLayout::DrawImageConvertConfirm()
{
	auto& state = s_imageConvertConfirm;
	if (!state.pending)
		return;

	auto finish = [&](std::function<void()> action)
		{
			// 先清状态再执行：执行里会打开导入弹窗，或者把资产填回去
			state = ImageConvertConfirm{};
			ImGui::CloseCurrentPopup();
			if (action)
				action();
		};

	ImGui::OpenPopup("ImageConvertConfirm");
	if (ImGui::BeginPopupModal("ImageConvertConfirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted(state.title.c_str());
		ImGui::Separator();
		ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.35f, 1.0f), "这张图已经有 %zu 个同类资产：", state.existing.size());
		for (size_t i = 0; i < state.existing.size(); ++i)
		{
			const AssetMeta meta = state.existing[i];
			ImGui::PushID(static_cast<int>(i));
			ImGui::BulletText("%s", meta.name.c_str());
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("%s", meta.path.c_str());
			if (state.useExisting)
			{
				ImGui::SameLine();
				if (ImGui::SmallButton("用这个"))
				{
					auto use = state.useExisting;
					finish([use, meta]() { use(meta); });
					ImGui::PopID();
					ImGui::EndPopup();
					return;
				}
			}
			ImGui::PopID();
		}
		ImGui::Spacing();
		if (ImGui::Button("仍然新建"))
		{
			finish(state.proceed);
			ImGui::EndPopup();
			return;
		}
		ImGui::SameLine();
		if (ImGui::Button("取消"))
			finish({});
		ImGui::EndPopup();
	}
}

std::string ImguiLayout::GetWindowAtPosition(const ImVec2& pos)
{
	ImGuiContext& g = *ImGui::GetCurrentContext();

	// 从后向前遍历（最上层的窗口优先）
	for (int i = g.Windows.Size - 1; i >= 0; --i) {
		ImGuiWindow* window = g.Windows[i];

		// 跳过隐藏/折叠的窗口
		if (!window->Active || window->Collapsed) {
			continue;
		}

		// 跳过主菜单栏和状态栏等特殊窗口
		if (window->Flags & (ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoDocking)) {}

		// 检查鼠标是否在窗口区域内
		ImRect rect(window->Pos, window->Pos + window->Size);
		if (rect.Contains(pos)) {
			return window->Name;
		}
	}

	return "";
}
