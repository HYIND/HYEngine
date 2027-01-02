#include "EffectPreview.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "Render/Systems/EffectSystem.h"
#include "Render/EffectGeometryBuilder.h"
#include "VulkanRenderEngine/RenderPass/EffectPass.h"
#include "VulkanRenderEngine/General/HDRIEnvironment.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include "Sprite2DEditor.h"
#include "imgui.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <future>
#include <memory>
#include <vector>

namespace
{
	constexpr float kMinDistance = 0.3f;
	constexpr float kMaxDistance = 60.0f;

	// HDRI 放在工作目录（bin）下的这个文件夹里，和材质编辑器扫的是同一个目录
	constexpr const char* kHDRIDirectory = "HDRI";

	struct OrbitCamera
	{
		float yaw = -25.0f;
		float pitch = 18.0f;
		float distance = 6.0f;
		float fovY = 45.0f;
	};

	// 发射器朝向：欧拉角（度），约定和 Transform 其余地方一致：q == quat(radians(pitch, yaw, roll))
	struct EmitterOrientation
	{
		float pitch = 0.0f;
		float yaw = 0.0f;
		float roll = 0.0f;
	};

	float WrapDegrees(float degrees)
	{
		degrees = std::fmod(degrees + 180.0f, 360.0f);
		if (degrees < 0.0f)
			degrees += 360.0f;
		return degrees - 180.0f;
	}

	glm::vec3 DirectionFromAngles(float yawDeg, float pitchDeg)
	{
		const float yaw = glm::radians(yawDeg);
		const float pitch = glm::radians(std::clamp(pitchDeg, -89.0f, 89.0f));
		return glm::vec3(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch));
	}

	ParticlePreviewCamera BuildCamera(const OrbitCamera& orbit, float aspect)
	{
		ParticlePreviewCamera camera;
		const glm::vec3 eye = std::max(orbit.distance, 0.1f) * DirectionFromAngles(orbit.yaw, orbit.pitch);
		camera.position = eye;
		camera.direction = glm::normalize(-eye);
		camera.directionRight = glm::normalize(glm::cross(camera.direction, glm::vec3(0.0f, 1.0f, 0.0f)));
		camera.directionUp = glm::normalize(glm::cross(camera.directionRight, camera.direction));
		camera.view = glm::lookAtRH(eye, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.nearPlane = 0.05f;
		camera.farPlane = 200.0f;
		camera.fov = orbit.fovY;
		camera.projection = glm::perspectiveRH_ZO(glm::radians(std::clamp(orbit.fovY, 5.0f, 120.0f)), aspect, camera.nearPlane, camera.farPlane);
		camera.projection[1][1] *= -1.0f;	// Vulkan 裁剪空间 Y 朝下
		return camera;
	}

	// 一张 HDRI：第一次选中时在后台线程生成（读文件 + IBLImageBuilder），和材质预览同一套做法
	struct EnvironmentEntry
	{
		std::string path;
		std::string name;
		std::shared_ptr<HDRIEnvironment> environment;
		std::future<std::pair<std::shared_ptr<HDRIEnvironment>, std::string>> pending;
		std::string error;
		bool failed = false;

		bool IsLoading() const { return pending.valid(); }
	};

	struct State
	{
		std::unique_ptr<World> world;
		Entity emitterEntity;
		EffectSystem* effectSystem = nullptr;
		bool worldReady = false;

		std::unique_ptr<EffectPass> effectPass;
		bool effectPassReady = false;

		std::shared_ptr<Texture2D> outputTexture;
		uint32_t outputSize = 0;

		OrbitCamera camera;
		EmitterOrientation orientation;
		bool playing = true;
		uint64_t revision = 0;

		// ---- HDRI 背景：-1 = 无（默认），>= 0 = environments 里的那张 ----
		int environmentIndex = -1;
		std::vector<EnvironmentEntry> environments;
		bool environmentsScanned = false;
		float environmentYaw = 0.0f;
		float environmentIntensity = 1.0f;

		// ---- Bloom 后处理 ----
		bool bloomOn = true;
		float bloomThreshold = 1.0f;
		float bloomIntensity = 0.6f;
		float exposure = 1.0f;

	};

	State& GetState()
	{
		static State state;
		return state;
	}

	void EnsureWorld(State& state)
	{
		if (state.worldReady)
			return;

		state.world = std::make_unique<World>();
		state.world->registerSystem<EffectSystem>(0);
		state.effectSystem = state.world->getSystem<EffectSystem>();

		state.emitterEntity = state.world->createEntity();
		state.emitterEntity.addComponent<Transform>();
		state.emitterEntity.addComponent<EffectComponent>();
		// World::update 对未 start() 的世界直接早退，预览世界不走场景线程，要自己打开开关
		state.world->start();

		state.worldReady = true;
	}

	void EnsureEffectPass(State& state)
	{
		if (state.effectPassReady)
			return;
		state.effectPassReady = true;	// 失败也不重试

		// 只给前两个必填着色器路径，剩下的 OIT 相关用默认值（预览路径不会用到，但构造时一起编译，
		// 和正式游戏里的 EffectPass 是同一套默认路径，不会不一致）。
		state.effectPass = std::make_unique<EffectPass>("shader/effect/particle.vs", "shader/effect/particle_color.fs");
	}

	void EnsureOutputTexture(State& state, uint32_t size)
	{
		if (state.outputTexture && state.outputSize == size)
			return;

		if (state.outputTexture)
			Sprite2DEditor::TextureCache().Remove(state.outputTexture);

		TextureConfig config;
		config.minFilter = vk::Filter::eLinear;
		config.magFilter = vk::Filter::eLinear;
		// createSampler 必须是 true：这张图现在不只是 ImGui 显示用的目标，GlobalPostProcessPass::Draw 会把它
		// 当 storage image 绑进 compute shader 的描述符集（EffectPass::RenderPreview 里）。Pipeline.cpp 的
		// BindingRecord::BindStorageImage 虽然逻辑上不需要 sampler，但代码里有一条 `if (!sampler) return;`
		// 的硬性检查——只给 ImGui 显示（纯 blit 目标，不走任何描述符绑定）的旧用法下 createSampler=false 没问题，
		// 现在要被绑进描述符集，没有 sampler 会导致这条绑定被静默跳过，compute shader 写的是描述符集里残留的
		// 旧内容，表现就是花屏。
		state.outputTexture = std::make_shared<Texture2D>(size, size, vk::Format::eR8G8B8A8Unorm, config, 1, true);
		state.outputSize = size;
	}

	// ---------------- HDRI：扫目录 + 后台加载（和材质预览同一套做法，规模小很多，没有环境列表 UI 的缩略图） ----------------
	void ScanEnvironments(State& state)
	{
		if (state.environmentsScanned)
			return;
		state.environmentsScanned = true;

		namespace fs = std::filesystem;
		std::error_code ec;
		std::vector<fs::path> files;
		for (fs::directory_iterator it(kHDRIDirectory, ec), end; !ec && it != end; it.increment(ec))
		{
			if (!it->is_regular_file(ec))
				continue;
			std::string extension = it->path().extension().string();
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
			if (extension == ".hdr")
				files.push_back(it->path());
		}
		std::sort(files.begin(), files.end());
		for (const auto& file : files)
		{
			EnvironmentEntry entry;
			entry.path = file.string();
			entry.name = file.stem().string();
			state.environments.push_back(std::move(entry));
		}
		// 默认"无"：和材质预览不一样（材质预览默认选第一张），这里用户明确要求默认不开 HDRI
		state.environmentIndex = -1;
	}

	// 选中的 HDRI：没开始生成就开始；后台生成完了收结果。返回已经可以用的环境（还没好/失败/选的是"无"时为空）
	std::shared_ptr<const HDRIEnvironment> UpdateEnvironment(State& state)
	{
		for (auto& entry : state.environments)
		{
			if (entry.IsLoading() && entry.pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
			{
				auto [environment, error] = entry.pending.get();
				entry.environment = std::move(environment);
				entry.failed = !entry.environment;
				entry.error = std::move(error);
			}
		}

		if (state.environmentIndex < 0 || state.environmentIndex >= static_cast<int>(state.environments.size()))
			return nullptr;
		EnvironmentEntry& entry = state.environments[state.environmentIndex];
		if (!entry.environment && !entry.failed && !entry.IsLoading())
		{
			entry.pending = std::async(std::launch::async, [path = entry.path]()
				{
					std::string error;
					auto environment = HDRIEnvironment::LoadFromFile(path, &error);
					return std::make_pair(std::move(environment), std::move(error));
				});
		}
		return entry.environment;
	}

	void HandleCanvasInput(State& state, bool hovered, bool active)
	{
		OrbitCamera& camera = state.camera;
		const ImGuiIO& io = ImGui::GetIO();

		if (active && ImGui::IsMouseDown(ImGuiMouseButton_Left) && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f))
		{
			camera.yaw = WrapDegrees(camera.yaw - io.MouseDelta.x * 0.4f);
			camera.pitch = std::clamp(camera.pitch + io.MouseDelta.y * 0.4f, -85.0f, 85.0f);
		}
		if (hovered && io.MouseWheel != 0.0f)
			camera.distance = std::clamp(camera.distance * std::pow(0.9f, io.MouseWheel), kMinDistance, kMaxDistance);
		if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			camera = OrbitCamera{};
	}

	// 粗略比较：只比生成器/更新器的指针是否都还是同一批对象、数值字段是否相同的"同一次编辑"判断成本太高，
	// 这里简单地每次都整段 CopyFrom——预览世界只有一个发射器，这点拷贝开销可以忽略，不值得为它做精细比较。
}

void EffectPreview::Draw(const EffectDefinition& params, float side, uint64_t revision)
{
	auto& state = GetState();
	side = std::max(side, 96.0f);

	EnsureWorld(state);
	EnsureEffectPass(state);
	ScanEnvironments(state);

	auto& emitter = state.emitterEntity.getComponent<EffectComponent>();
	const bool refresh = state.revision != revision || emitter.revision == 0;
	if (refresh)
	{
		emitter.effect = params;
		emitter.Restart();
		state.revision = revision;
	}
	emitter.enable = true;
	emitter.visible = true;

	// 朝向：场景里发射器实体的 Transform 对朝向类生成器（跟随发射器方向的锥形扩散、跟随发射器旋转等）
	// 是有意义的，预览之前一直是单位旋转，看不出这些生成器的效果——这里按用户设的欧拉角实时更新
	auto& transform = state.emitterEntity.getComponent<Transform>();
	transform.rotation = glm::quat(glm::radians(glm::vec3(state.orientation.pitch, state.orientation.yaw, state.orientation.roll)));

	ImGui::PushID("EffectPreview");
	const ImVec2 p0 = ImGui::GetCursorScreenPos();
	const ImVec2 p1(p0.x + side, p0.y + side);
	ImGui::InvisibleButton("##canvas", ImVec2(side, side), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
	const bool hovered = ImGui::IsItemHovered();
	const bool active = ImGui::IsItemActive();
	const bool visible = ImGui::IsItemVisible();
	ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
	HandleCanvasInput(state, hovered, active);
	if (hovered && !active)
		ImGui::SetItemTooltip("左键拖动：旋转视角\n滚轮：缩放\n双击：复位视角");

	bool rendered = false;
	if (visible && state.world && state.effectSystem)
	{
		if (state.playing || refresh)
			state.world->update(ImGui::GetIO().DeltaTime * 1000.0f);

		const uint32_t pixelSize = static_cast<uint32_t>(std::clamp(side, 96.0f, 512.0f));
		EnsureOutputTexture(state, pixelSize);

		const ParticlePreviewCamera camera = BuildCamera(state.camera, 1.0f);
		auto hdriEnvironment = UpdateEnvironment(state);

		ParticlePreviewEnvironment environment;
		environment.background = hdriEnvironment;
		environment.yaw = state.environmentYaw;
		environment.intensity = state.environmentIntensity;

		ParticlePreviewPostProcess postProcess;
		postProcess.bloomOn = state.bloomOn;
		postProcess.bloomThreshold = state.bloomThreshold;
		postProcess.bloomIntensity = state.bloomIntensity;
		postProcess.exposure = state.exposure;

		const auto frames = state.effectSystem->CollectFrames(camera.position);
		if (state.effectPass && frames.size() == 1)
			rendered = state.effectPass->RenderPreview(*frames.front(), camera, state.outputTexture, environment, postProcess);
		else if (state.effectPass)
		{
			EffectFrameData preview;
			for (const auto& frame : frames)
			{
				const auto base = preview.geometry.Append(frame->geometry);
				for (auto batch : frame->batches)
				{
					if (batch.state.geometry == EffectGeometry::DynamicMesh) batch.state.dynamicMesh += base;
					for (uint32_t i = 0; i < batch.instanceCount; ++i)
						preview.Submit(batch.state, frame->instances[batch.firstInstance + i]);
				}
			}
			rendered = state.effectPass->RenderPreview(preview, camera, state.outputTexture, environment, postProcess);
		}
	}

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	drawList->AddRectFilled(p0, p1, IM_COL32(20, 20, 20, 255), 3.0f);
	if (rendered && state.outputTexture)
	{
		if (ImTextureID id = Sprite2DEditor::TextureCache().Get(state.outputTexture); id != 0)
			drawList->AddImage(id, p0, p1);
	}
	drawList->AddRect(p0, p1, active ? IM_COL32(70, 130, 200, 255) : IM_COL32(95, 95, 95, 255), 3.0f);

	// ---- 工具条：播放控制 ----
	if (ImGui::Button(state.playing ? "暂停" : "播放"))
		state.playing = !state.playing;
	ImGui::SameLine();
	if (ImGui::Button("重启"))
	{
		// 整个世界重来一遍：丢掉旧 World，下一帧 EnsureWorld 会重新建一个干净的发射器实体，
		// warmup/burst 之类的"从头开始"的行为能重新走一遍。
		state.worldReady = false;
		state.world.reset();
		state.effectSystem = nullptr;
		state.playing = true;
	}
	ImGui::SameLine();
	if (ImGui::Button("复位视角"))
		state.camera = OrbitCamera{};
	if (state.effectSystem && state.effectSystem->IsFinished(state.emitterEntity.getId()))
		ImGui::TextDisabled("Finished");
	bool orientationChanged = false;
	orientationChanged |= ImGui::SliderFloat("俯仰", &state.orientation.pitch, -89.0f, 89.0f, "%.0f°");
	ImGui::SetNextItemWidth(side);
	orientationChanged |= ImGui::SliderFloat("偏航", &state.orientation.yaw, -180.0f, 180.0f, "%.0f°");
	ImGui::SetNextItemWidth(side);
	orientationChanged |= ImGui::SliderFloat("滚转", &state.orientation.roll, -180.0f, 180.0f, "%.0f°");
	if (ImGui::IsItemHovered() || orientationChanged)
		ImGui::SetTooltip("发射器实体的朝向（Transform 旋转）：影响跟随发射器方向/旋转类的生成器");
	ImGui::SameLine();
	if (ImGui::Button("复位朝向"))
		state.orientation = EmitterOrientation{};

	// ---- HDRI 背景 ----
	if (ImGui::TreeNodeEx("HDRI 背景", ImGuiTreeNodeFlags_DefaultOpen))
	{
		const float itemWidth = side * 0.7f;
		const std::string currentLabel = state.environmentIndex < 0 ? "无" : state.environments[state.environmentIndex].name;
		ImGui::SetNextItemWidth(itemWidth);
		if (ImGui::BeginCombo("环境", currentLabel.c_str()))
		{
			if (ImGui::Selectable("无", state.environmentIndex < 0))
				state.environmentIndex = -1;
			for (int i = 0; i < static_cast<int>(state.environments.size()); ++i)
			{
				const EnvironmentEntry& entry = state.environments[i];
				ImGui::PushID(i);
				if (ImGui::Selectable(entry.name.c_str(), state.environmentIndex == i))
					state.environmentIndex = i;
				if (ImGui::IsItemHovered() && entry.failed)
					ImGui::SetTooltip("加载失败：%s", entry.error.c_str());
				ImGui::PopID();
			}
			if (state.environments.empty())
				ImGui::TextDisabled("%s 文件夹里没有 .hdr 文件", kHDRIDirectory);
			ImGui::EndCombo();
		}
		if (state.environmentIndex >= 0 && state.environmentIndex < static_cast<int>(state.environments.size()))
		{
			const EnvironmentEntry& entry = state.environments[state.environmentIndex];
			if (entry.IsLoading())
			{
				ImGui::SameLine();
				ImGui::TextDisabled("加载中…");
			}
			ImGui::SetNextItemWidth(itemWidth);
			ImGui::SliderFloat("背景旋转", &state.environmentYaw, -180.0f, 180.0f, "%.0f°");
			ImGui::SetNextItemWidth(itemWidth);
			ImGui::DragFloat("背景强度", &state.environmentIntensity, 0.01f, 0.0f, 16.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		}
		ImGui::TreePop();
	}

	// ---- Bloom ----
	if (ImGui::TreeNodeEx("Bloom", ImGuiTreeNodeFlags_DefaultOpen))
	{
		const float itemWidth = side * 0.7f;
		ImGui::Checkbox("开启", &state.bloomOn);
		ImGui::BeginDisabled(!state.bloomOn);
		ImGui::SetNextItemWidth(itemWidth);
		ImGui::DragFloat("阈值", &state.bloomThreshold, 0.01f, 0.0f, 16.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetNextItemWidth(itemWidth);
		ImGui::DragFloat("强度", &state.bloomIntensity, 0.01f, 0.0f, 8.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::EndDisabled();
		ImGui::SetNextItemWidth(itemWidth);
		ImGui::DragFloat("曝光", &state.exposure, 0.01f, 0.01f, 16.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::TreePop();
	}

	ImGui::PopID();
}

void EffectPreview::Reset()
{
	auto& state = GetState();
	state.worldReady = false;
	state.world.reset();
	state.effectSystem = nullptr;
	state.playing = true;
	state.camera = OrbitCamera{};
	state.orientation = EmitterOrientation{};
	if (state.outputTexture)
	{
		Sprite2DEditor::TextureCache().Remove(state.outputTexture);
		state.outputTexture.reset();
		state.outputSize = 0;
	}
	// HDRI 的选择、Bloom 参数特意不重置：换资产时保留预览环境设置更顺手，和材质编辑器的习惯一致
}

void EffectPreview::Shutdown()
{
	auto& state = GetState();
	if (state.outputTexture)
	{
		Sprite2DEditor::TextureCache().Remove(state.outputTexture);
		state.outputTexture.reset();
	}
	// HDRI 环境（GPU 贴图）要在设备销毁前放掉；还在后台生成的先等它做完
	for (auto& entry : state.environments)
	{
		if (entry.pending.valid())
			entry.pending.wait();
		entry.pending = {};
		entry.environment.reset();
	}
	state.environments.clear();
	state.environmentsScanned = false;
	state.environmentIndex = -1;

	state.world.reset();
	state.effectSystem = nullptr;
	state.worldReady = false;
	state.effectPass.reset();
	state.effectPassReady = false;
}
