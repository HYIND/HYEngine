#include "EngineRuntime.h"
#include "Audio/Systems/AudioSystem.h"
#include "Input/EngineInputContext.h"
#include "Input/Systems/LocalInputSystem.h"
#include "Input/Components/PlayerInput.h"
#include "Input/ControllerInput.h"
#include "Components/Controller.h"
#include "Components/CameraComponent.h"
#include "CommonTags.h"
#include "Helper/DynamicFpsController.h"
#include "ECSCore/World.h"
#include "EngineSystemPriority.h"
#include "CommonSystems.h"
#include "PlatformRuntimeSystems.h"
#include "RenderEngine/Renderer3D.h"
#include "RenderEngine/Renderer2D.h"
#include "RenderEngine/Renderer.h"
#include "VulkanRenderEngine/VKContext.h"
#include "VulkanRenderEngine/VKCore/VulkanInstance.h"
#include "VulkanRenderEngine/VKCore/VulkanDevice.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "Project/ProjectManager.h"
#include "Project/AssetDatabase.h"
#include "Project/AssetObject.h"
#include "VulkanRenderEngine/Base/Skeleton.h"
#include "VulkanRenderEngine/Base/AnimationClip.h"
#include "SceneCodec/SceneCodec.h"
#include "Systems/UIViewSystem.h"
#include "Render/Systems/Render2DResourceSystem.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include "VulkanRenderEngine/General/HDRIEnvironment.h"
#include "UI/EngineCommands.h"
#include "UI/UiTypes.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <type_traits>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cwctype>
#include <iostream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <set>

namespace
{
	NComponentCodec::ModuleHost ToModuleHost(EngineHostType kind)
	{
		switch (kind)
		{
		case EngineHostType::Editor: return NComponentCodec::ModuleHost::Editor;
		case EngineHostType::Game:   return NComponentCodec::ModuleHost::Game;
		case EngineHostType::Server: return NComponentCodec::ModuleHost::Server;
		}
		return NComponentCodec::ModuleHost::Editor;
	}
}

namespace
{
	constexpr const char* kSceneRenderOptionKey = "renderOption";

	template <typename T>
	void ReadOptionField(const nlohmann::json& json, const char* key, T& out)
	{
		const auto value = json.find(key);
		if (value == json.end() || value->is_null())
			return;
		try
		{
			out = value->get<T>();
		}
		catch (const nlohmann::json::exception&)
		{
		}
	}

	void ReadOptionVec3(const nlohmann::json& json, const char* key, glm::vec3& out)
	{
		const auto value = json.find(key);
		if (value == json.end() || !value->is_array() || value->size() < 3)
			return;
		for (nlohmann::json::size_type index = 0; index < 3; ++index)
		{
			const auto& component = (*value)[index];
			if (component.is_number())
				out[static_cast<int>(index)] = component.get<float>();
		}
	}

	void ReadOptionUVec3(const nlohmann::json& json, const char* key, glm::uvec3& out)
	{
		const auto value = json.find(key);
		if (value == json.end() || !value->is_array() || value->size() < 3)
			return;
		for (nlohmann::json::size_type index = 0; index < 3; ++index)
		{
			const auto& component = (*value)[index];
			if (component.is_number_unsigned() || component.is_number_integer())
				out[static_cast<int>(index)] = component.get<uint32_t>();
		}
	}

	// 把 JSON patch 合并进一个 RenderOption 子结构：只覆盖 patch 里出现的字段。
	template <typename T>
	void MergeConfigJson(T& config, const nlohmann::json& patch)
	{
		nlohmann::json merged = config;
		merged.merge_patch(patch);
		config = merged.template get<T>();
	}

	struct Setting3DFlagCommand
	{
		const char* topic;
		bool Scene3DRenderOption::PostProcessFlags::* member;
	};

	// flags 里的开关命令，一条命令只改自己的字段，引擎不做互斥。
	// lightDrawOn 暂不开放（调试用）。
	const Setting3DFlagCommand kSetting3DFlagCommands[] =
	{
		{ UI::EngineCommands::Setting3DBloomOn, &Scene3DRenderOption::PostProcessFlags::bloomOn },
		{ UI::EngineCommands::Setting3DGammaOn, &Scene3DRenderOption::PostProcessFlags::gammaOn },
		{ UI::EngineCommands::Setting3DDDGIProbeDrawOn, &Scene3DRenderOption::PostProcessFlags::ddgiProbeDrawOn },
		{ UI::EngineCommands::Setting3DDrawTransparent, &Scene3DRenderOption::PostProcessFlags::drawTransparent },
		{ UI::EngineCommands::Setting3DSSAOOn, &Scene3DRenderOption::PostProcessFlags::ssaoOn },
		{ UI::EngineCommands::Setting3DSSROn, &Scene3DRenderOption::PostProcessFlags::ssrOn },
		{ UI::EngineCommands::Setting3DSSGIOn, &Scene3DRenderOption::PostProcessFlags::ssgiOn },
		{ UI::EngineCommands::Setting3DSkyboxOn, &Scene3DRenderOption::PostProcessFlags::skyboxOn },
		{ UI::EngineCommands::Setting3DExponentialHeightFogOn, &Scene3DRenderOption::PostProcessFlags::exponentialHeightFogOn },
		{ UI::EngineCommands::Setting3DAtmosphereOn, &Scene3DRenderOption::PostProcessFlags::atmosphereOn },
		{ UI::EngineCommands::Setting3DVolumetricCloudOn, &Scene3DRenderOption::PostProcessFlags::volumetricCloudOn },
		{ UI::EngineCommands::Setting3DRTROn, &Scene3DRenderOption::PostProcessFlags::rayTraceReflectOn },
		{ UI::EngineCommands::Setting3DRTGION, &Scene3DRenderOption::PostProcessFlags::rayTraceGIOn },
		{ UI::EngineCommands::Setting3DDDGION, &Scene3DRenderOption::PostProcessFlags::ddgiOn },
		{ UI::EngineCommands::Setting3DAutoExposureOn, &Scene3DRenderOption::PostProcessFlags::autoExposureOn },
		{ UI::EngineCommands::Setting3DLocalExposureOn, &Scene3DRenderOption::PostProcessFlags::localExposureOn },
		{ UI::EngineCommands::Setting3DCalculateOcclusionCulling, &Scene3DRenderOption::PostProcessFlags::calculateOcclusionCulling },
	};

	using Setting3DConfigApplier = void (*)(Scene3DRenderOption&, const nlohmann::json&);

	struct Setting3DConfigCommand
	{
		const char* topic;
		Setting3DConfigApplier apply;
	};

	const Setting3DConfigCommand kSetting3DConfigCommands[] =
	{
		{ UI::EngineCommands::Setting3DBloomConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.bloomParams, p); } },
		{ UI::EngineCommands::Setting3DSSRConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.ssrTraceParams, p); } },
		{ UI::EngineCommands::Setting3DSSGIConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.ssgiTraceParams, p); } },
		{ UI::EngineCommands::Setting3DRTRConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.rayTraceReflectParams, p); } },
		{ UI::EngineCommands::Setting3DRTGIConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.rayTraceGIParams, p); } },
		{ UI::EngineCommands::Setting3DRayTraceGeneralConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.rayTraceGeneralParams, p); } },
		{ UI::EngineCommands::Setting3DVolumeLightConfig, [](Scene3DRenderOption& o, const nlohmann::json& p)
			{
			// 体积光命令只允许这两个字段，避免误改雾的其他参数；要改全部雾参数用 FogConfig。
			for (auto it = p.begin(); it != p.end(); ++it)
				if (it.key() != "volumeFogOn" && it.key() != "VolumeLightScatterPathSampleCount")
					return;
			MergeConfigJson(o.exponentialHeightFogParams, p);
		} },
	{ UI::EngineCommands::Setting3DFogConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.exponentialHeightFogParams, p); } },
	{ UI::EngineCommands::Setting3DAtmosphereConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.atmosphereParams, p); } },
	{ UI::EngineCommands::Setting3DVolumetricCloudConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.volumetricCloudParams, p); } },
	{ UI::EngineCommands::Setting3DSSAOConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.ssaoParams, p); } },
	{ UI::EngineCommands::Setting3DPostProcessConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.postProcessParams, p); } },
	{ UI::EngineCommands::Setting3DTransparentConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.transparentParams, p); } },
	{ UI::EngineCommands::Setting3DDDGIConfig, [](Scene3DRenderOption& o, const nlohmann::json& p) { MergeConfigJson(o.ddgiParams, p); } },
	};
}

// DDGI 参数。旧场景里的体积字段（autoFitVolume / followCamera / center / counts / spacing 等）已废弃，读取时直接忽略。
void to_json(nlohmann::json& json, const Scene3DRenderOption::DDGIParams& params)
{
	json = nlohmann::json{
		{"cascadeEnable", params.cascadeEnable},
		{"cascadeLevels", params.cascadeLevels},
		{"cascadeBaseSpacing", {params.cascadeBaseSpacing.x, params.cascadeBaseSpacing.y, params.cascadeBaseSpacing.z}},
		{"cascadeCounts", {params.cascadeCounts.x, params.cascadeCounts.y, params.cascadeCounts.z}},
		{"cascadeFadeCells", params.cascadeFadeCells},
		{"cascadeAutoRelocate", params.cascadeAutoRelocate},
		{"normalBias", params.normalBias},
		{"viewBias", params.viewBias},
		{"maxRayDistance", params.maxRayDistance},
		{"backfaceThreshold", params.backfaceThreshold},
		{"skyIntensity", params.skyIntensity},
		{"energy", params.energy},
		{"updateBudget", params.updateBudget},
		{"hysteresis", params.hysteresis},
		{"lightChangeThreshold", params.lightChangeThreshold}
	};
}

void from_json(const nlohmann::json& json, Scene3DRenderOption::DDGIParams& params)
{
	ReadOptionField(json, "cascadeEnable", params.cascadeEnable);
	ReadOptionField(json, "cascadeLevels", params.cascadeLevels);
	ReadOptionVec3(json, "cascadeBaseSpacing", params.cascadeBaseSpacing);
	ReadOptionUVec3(json, "cascadeCounts", params.cascadeCounts);
	ReadOptionField(json, "cascadeFadeCells", params.cascadeFadeCells);
	ReadOptionField(json, "cascadeAutoRelocate", params.cascadeAutoRelocate);
	ReadOptionField(json, "normalBias", params.normalBias);
	ReadOptionField(json, "viewBias", params.viewBias);
	ReadOptionField(json, "maxRayDistance", params.maxRayDistance);
	ReadOptionField(json, "backfaceThreshold", params.backfaceThreshold);
	ReadOptionField(json, "skyIntensity", params.skyIntensity);
	ReadOptionField(json, "energy", params.energy);
	ReadOptionField(json, "updateBudget", params.updateBudget);
	ReadOptionField(json, "hysteresis", params.hysteresis);
	ReadOptionField(json, "lightChangeThreshold", params.lightChangeThreshold);
}

void to_json(nlohmann::json& json, const Scene3DRenderOption::ExponentialHeightFogParams& params)
{
	json = nlohmann::json{
		{"fogAlbedo", {params.fogAlbedo.x, params.fogAlbedo.y, params.fogAlbedo.z}},
		{"globalDensity", params.globalDensity},
		{"fogStartHeight", params.fogStartHeight},
		{"fogStartDistance", params.fogStartDistance},
		{"fogHeightFalloff", params.fogHeightFalloff},
		{"volumeFogOn", params.volumeFogOn},
		{"fogMaxOpacity", params.fogMaxOpacity},
		{"VolumeLightScatterPathSampleCount", params.VolumeLightScatterPathSampleCount}
	};
}

void from_json(const nlohmann::json& json, Scene3DRenderOption::ExponentialHeightFogParams& params)
{
	ReadOptionVec3(json, "fogAlbedo", params.fogAlbedo);
	ReadOptionField(json, "globalDensity", params.globalDensity);
	ReadOptionField(json, "fogStartHeight", params.fogStartHeight);
	ReadOptionField(json, "fogStartDistance", params.fogStartDistance);
	ReadOptionField(json, "fogHeightFalloff", params.fogHeightFalloff);
	ReadOptionField(json, "volumeFogOn", params.volumeFogOn);
	ReadOptionField(json, "fogMaxOpacity", params.fogMaxOpacity);
	ReadOptionField(json, "VolumeLightScatterPathSampleCount", params.VolumeLightScatterPathSampleCount);
}

void to_json(nlohmann::json& json, const Scene3DRenderOption::AtmosphereParams& params)
{
	json = nlohmann::json{
		{"CubeCapturePosition", {params.CubeCapturePosition.x, params.CubeCapturePosition.y, params.CubeCapturePosition.z}},
		{"PlanetRadius", params.PlanetRadius},
		{"AtmosphereHeight", params.AtmosphereHeight},
		{"RayleighScatteringScalarHeight", params.RayleighScatteringScalarHeight},
		{"MieScatteringScalarHeight", params.MieScatteringScalarHeight},
		{"MieAnisotropy", params.MieAnisotropy},
		{"OzoneLevelCenterHeight", params.OzoneLevelCenterHeight},
		{"OzoneLevelWidth", params.OzoneLevelWidth},
		{"ScatterPathSampleCount", params.ScatterPathSampleCount},
		{"TransmittanceSampleCount", params.TransmittanceSampleCount}
	};
}

void from_json(const nlohmann::json& json, Scene3DRenderOption::AtmosphereParams& params)
{
	ReadOptionVec3(json, "CubeCapturePosition", params.CubeCapturePosition);
	ReadOptionField(json, "PlanetRadius", params.PlanetRadius);
	ReadOptionField(json, "AtmosphereHeight", params.AtmosphereHeight);
	ReadOptionField(json, "RayleighScatteringScalarHeight", params.RayleighScatteringScalarHeight);
	ReadOptionField(json, "MieScatteringScalarHeight", params.MieScatteringScalarHeight);
	ReadOptionField(json, "MieAnisotropy", params.MieAnisotropy);
	ReadOptionField(json, "OzoneLevelCenterHeight", params.OzoneLevelCenterHeight);
	ReadOptionField(json, "OzoneLevelWidth", params.OzoneLevelWidth);
	ReadOptionField(json, "ScatterPathSampleCount", params.ScatterPathSampleCount);
	ReadOptionField(json, "TransmittanceSampleCount", params.TransmittanceSampleCount);
}

void to_json(nlohmann::json& json, const Scene3DRenderOption::VolumetricCloudParams& params)
{
	json = nlohmann::json{
		{"cloudAlbedo", {params.cloudAlbedo.x, params.cloudAlbedo.y, params.cloudAlbedo.z}},
		{"cloudBottomHeight", params.cloudBottomHeight},
		{"cloudAmbientColor", {params.cloudAmbientColor.x, params.cloudAmbientColor.y, params.cloudAmbientColor.z}},
		{"cloudTopHeight", params.cloudTopHeight},
		{"coverage", params.coverage},
		{"density", params.density},
		{"shapeScale", params.shapeScale},
		{"detailScale", params.detailScale},
		{"detailStrength", params.detailStrength},
		{"phaseG", params.phaseG},
		{"multiScatterContribution", params.multiScatterContribution},
		{"multiScatterOcclusion", params.multiScatterOcclusion},
		{"multiScatterEccentricity", params.multiScatterEccentricity},
		{"powder", params.powder},
		{"maxTraceDistance", params.maxTraceDistance},
		{"erosionDepth", params.erosionDepth},
		{"viewStepCount", params.viewStepCount},
		{"lightStepCount", params.lightStepCount},
		{"multiScatterOctaves", params.multiScatterOctaves},
		{"skyFillStrength", params.skyFillStrength},
		{"skyFillDesaturation", params.skyFillDesaturation},
		{"skyFillBottomOcclusion", params.skyFillBottomOcclusion}
	};
}

void from_json(const nlohmann::json& json, Scene3DRenderOption::VolumetricCloudParams& params)
{
	ReadOptionVec3(json, "cloudAlbedo", params.cloudAlbedo);
	ReadOptionField(json, "cloudBottomHeight", params.cloudBottomHeight);
	ReadOptionVec3(json, "cloudAmbientColor", params.cloudAmbientColor);
	ReadOptionField(json, "cloudTopHeight", params.cloudTopHeight);
	ReadOptionField(json, "coverage", params.coverage);
	ReadOptionField(json, "density", params.density);
	ReadOptionField(json, "shapeScale", params.shapeScale);
	ReadOptionField(json, "detailScale", params.detailScale);
	ReadOptionField(json, "detailStrength", params.detailStrength);
	ReadOptionField(json, "phaseG", params.phaseG);
	ReadOptionField(json, "multiScatterContribution", params.multiScatterContribution);
	ReadOptionField(json, "multiScatterOcclusion", params.multiScatterOcclusion);
	ReadOptionField(json, "multiScatterEccentricity", params.multiScatterEccentricity);
	ReadOptionField(json, "powder", params.powder);
	ReadOptionField(json, "maxTraceDistance", params.maxTraceDistance);
	ReadOptionField(json, "erosionDepth", params.erosionDepth);
	ReadOptionField(json, "viewStepCount", params.viewStepCount);
	ReadOptionField(json, "lightStepCount", params.lightStepCount);
	ReadOptionField(json, "multiScatterOctaves", params.multiScatterOctaves);
	ReadOptionField(json, "skyFillStrength", params.skyFillStrength);
	ReadOptionField(json, "skyFillDesaturation", params.skyFillDesaturation);
	ReadOptionField(json, "skyFillBottomOcclusion", params.skyFillBottomOcclusion);
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::RayTraceGeneralParams,
	maxDistance, maxCacheClearDistance)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::RayTraceReflectParams,
		tMin, tMax, maxBounceLimit, NumSamples, normalFactor, depthFactor, luminanceFactor,
		depthThreshold, positiondistThreshold, normalThreshold, motionWeightScale, varianceClipGamma,
		maxAccumulateCount, filterCount, fogVolumeMode)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::RayTraceGIParams,
		tMin, tMax, maxBounceLimit, NumSamples, GIIntensity, normalFactor, depthFactor,
		luminanceFactor,
		depthThreshold, positiondistThreshold, normalThreshold, motionWeightScale, varianceClipGamma,
		maxAccumulateCount, filterCount, fogVolumeMode)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::SSRTraceParams,
		tMin, tMax, maxBounceLimit, RayMarchingMaxStep, NumSamples,
		DistanceFactor, normalFactor, depthFactor, luminanceFactor,
		depthThreshold, positiondistThreshold, normalThreshold, motionWeightScale, varianceClipGamma,
		maxAccumulateCount, filterCount, fogVolumeMode)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::SSGITraceParams,
		tMin, tMax, maxBounceLimit, RayMarchingMaxStep, NumSamples,
		GIIntensity, AOIntensity, DistanceFactor, normalFactor, depthFactor, luminanceFactor,
		depthThreshold, positiondistThreshold, normalThreshold, motionWeightScale, varianceClipGamma,
		maxAccumulateCount, filterCount, fogVolumeMode)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::SSAOParams, radius, bias)
	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::BloomParams, threshold, intensity)
	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::TAAParams,
		historyWeight, motionWeightScale, depthRelTolerance, depthSlopeTolerance, clipDecayStrength)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::PostProcessParams,
		EV100, exposureCompensationEV, gamma, exposureIncreaseTimeConstant, exposureDecreaseTimeConstant,
		autoExposureHistogramLogMin, autoExposureHistogramLogMax, autoExposureMinEV, autoExposureMaxEV,
		autoExposureLowPercent, autoExposureHighPercent, autoExposureCenterWeight,
		localExposureStrength, localExposureMaxStops, localExposureSpatialSigma, localExposureRangeSigma)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::AtrousGaussParams,
		sigma, kernelRadius, kernelStep)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::TransparentParams, mode)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption::PostProcessFlags,
		bloomOn, gammaOn, lightDrawOn, ddgiProbeDrawOn, drawTransparent, ssaoOn, ssrOn, ssgiOn, skyboxOn,
		exponentialHeightFogOn, atmosphereOn, volumetricCloudOn, rayTraceReflectOn, rayTraceGIOn,
		ddgiOn, autoExposureOn, localExposureOn, calculateOcclusionCulling)

	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Scene3DRenderOption,
		rayTraceGeneralParams, rayTraceReflectParams, rayTraceGIParams, ssrTraceParams,
		ssgiTraceParams, exponentialHeightFogParams, atmosphereParams, volumetricCloudParams,
		ssaoParams, bloomParams, taaParams, volumeTaaParams, volumeGaussParams, postProcessParams, transparentParams, ddgiParams, flags, antiAliasingMode)

	EngineRuntime::EngineRuntime() = default;

EngineRuntime::~EngineRuntime()
{
	Shutdown();
}

bool EngineRuntime::Initialize(const EngineRuntimeConfig& config)
{
	if (m_initialized)
		return false;

	m_config = config;

	if (m_config.HasModule(EngineRuntimeModule::Audio))
		m_audioDevice = std::make_shared<AudioDevice>();
	if (m_config.HasModule(EngineRuntimeModule::Input))
		m_inputContext = std::make_shared<EngineInputContext>();
	if (m_config.HasModule(EngineRuntimeModule::Render))
		m_renderer = std::make_unique<Render::Renderer>();

	if (m_renderer)
	{
		m_renderer->SetUiInputContext(m_inputContext);
		// UI 事件的出口。这个回调在渲染线程上被调用，所以它只做入队，派发交给场景线程。
		m_renderer->SetUiEventSink([this](const std::vector<UI::UiEvent>& events)
			{
				OnUiEvents(std::move(events));
			});
	}

	m_project = std::make_unique<ProjectManager>();

	RegisterEngineCommands();

	m_initialized = true;
	return true;
}

void EngineRuntime::Shutdown()
{
	if (!m_initialized)
		return;

	if (m_sceneTransitionThread.joinable() && m_sceneTransitionThread.get_id() != std::this_thread::get_id())
		m_sceneTransitionThread.join();
	m_sceneChangeInProgress.store(false, std::memory_order_release);
	m_sceneChangeCandidateWorld.reset();
	m_hasSceneTransitionPreviousRenderOption = false;
	ClearSceneTransitionOverlay();
	if (m_renderer)
		m_renderer->StopFrameLoop();
	CloseScene();
	// 模块要在它供给的场景销毁之后再卸载。
	UnloadModules();
	if (m_renderer)
	{
		// 先摘掉 sink：外部渲染线程可能还在 WaitImage 里，不能让它回调到半销毁的运行时。
		m_renderer->SetUiEventSink(nullptr);
		// 停帧循环 → 停流水线 → 释放 2D / UI 的 GPU 资源
		m_renderer->Shutdown();
		m_renderer.reset();
	}
	m_activeModules.clear();
	m_project.reset();
	m_inputContext.reset();
	m_config = {};
	m_audioDevice.reset();
	m_initialized = false;

	if (VKCONTEXT->GetDevice())
		VKCONTEXT->FlushRetiredResources();
}

bool EngineRuntime::CreateRenderContext(const EngineRenderContextDesc& desc, std::string* error)
{
	// 允许先建上下文再 Initialize：建设备不依赖运行时其它服务，宿主可以在建窗口
	// 的顺序上自己安排。
	if (m_renderer && m_renderer->HasRenderer())
	{
		if (error)
			*error = "渲染上下文已经存在";
		return false;
	}

	// 引擎拥有实例与设备（都放在 VKContext 里）；窗口和交换链不属于引擎，这里只建设备。
	if (!VKCONTEXT->CreateInstance(desc.instanceExtensions))
	{
		if (error)
			*error = "创建 Vulkan 实例失败";
		return false;
	}

	if (!VKCONTEXT->CreateDevice(desc.deviceExtensions))
	{
		if (error)
			*error = "创建 Vulkan 设备失败";
		return false;
	}

	BindVulkanRenderer(std::make_shared<VKRenderer3D>());

	// 填了尺寸就顺带建好离屏目标（走 Renderer 门面，和宿主后来调 CreateRenderTarget 是同一条路）
	if (m_renderer && desc.width > 0 && desc.height > 0 && !m_renderer->CreateRenderTarget(desc.width, desc.height))
	{
		if (error)
			*error = "创建离屏渲染目标失败";
		return false;
	}
	return true;
}

void EngineRuntime::DestroyRenderContext()
{
	// 帧循环、流水线、场景线程都会用设备：先停
	if (m_initialized)
		Shutdown();
	if (m_renderer)
	{
		m_renderer->Shutdown();
		m_renderer.reset();
	}
	VKCONTEXT->Shutdown();
}

EngineVulkanContext EngineRuntime::GetVulkanContext() const
{
	EngineVulkanContext context;
	if (!m_renderer)
		return context;

	if (!m_renderer->GetRenderer3D()->GetVulkanRenderer())
		return context;

	auto instance = VKCONTEXT->GetInstance();
	auto device = VKCONTEXT->GetDevice();
	if (!instance || !device)
		return context;

	// 句柄转成不透明指针：宿主拿到后自行转回 Vulkan 类型。
	context.instance = static_cast<void*>(static_cast<VkInstance>(instance->GetHandle()));
	context.physicalDevice = static_cast<void*>(static_cast<VkPhysicalDevice>(device->GetPhysicalDevice()));
	context.device = static_cast<void*>(static_cast<VkDevice>(device->GetHandle()));
	context.graphicsQueue = static_cast<void*>(static_cast<VkQueue>(device->GetGraphicsQueue()));
	context.graphicsQueueFamily = device->GetGraphicsQueueFamily();
	context.computeQueue = static_cast<void*>(static_cast<VkQueue>(device->GetComputeQueue()));
	context.computeQueueFamily = device->GetComputeQueueFamily();
	context.descriptorPool = static_cast<void*>(static_cast<VkDescriptorPool>(VKCONTEXT->GetDescriptorPool()));
	context.valid = true;
	return context;
}

bool EngineRuntime::OpenProject(const std::string& projectFilePath, std::string* error)
{
	if (!m_initialized)
	{
		if (error)
			*error = "EngineRuntime 必须先 Initialize 才能打开工程";
		return false;
	}

	CloseProject();
	if (error) error->clear();
	if (!m_project->OpenProject(projectFilePath, error))
	{
		if (error && error->empty()) *error = "打开工程失败：" + projectFilePath;
		return false;
	}
	m_activeModules = m_project->GetModules();
	if (m_config.confirmProjectCode && std::any_of(m_activeModules.begin(), m_activeModules.end(),
		[](const auto& module) { return module.enabled; }) && !m_config.confirmProjectCode(projectFilePath))
	{
		if (error) *error = "已取消加载项目代码";
		CloseProject();
		return false;
	}
	if (!LoadProjectModules(error))
	{
		CloseProject();
		return false;
	}
	return true;
}

void EngineRuntime::CloseProject()
{
	if (!m_project) return;
	CloseScene();
	UnloadModules();
	m_activeModules.clear();
	m_project->CloseProject();
}

bool EngineRuntime::HasPendingModuleChanges() const
{
	return m_project && m_project->GetModules() != m_activeModules;
}

bool EngineRuntime::IsProjectOpen() const
{
	auto* project = m_project.get();
	return project && project->IsProjectOpen();
}

ProjectManager* EngineRuntime::GetProjectManager() const
{
	return m_project.get();
}

Scene3DRenderOption EngineRuntime::GetSceneRenderOption() const
{
	const auto* renderer = GetRenderer3D();
	return renderer ? renderer->GetOption() : Scene3DRenderOption{};
}

void EngineRuntime::SetSceneRenderOption(const Scene3DRenderOption& option)
{
	if (auto* renderer = GetRenderer3D())
		renderer->SetOption(option);
}

void EngineRuntime::CaptureSceneRenderOption(SceneCodec& scene) const
{
	auto& settings = scene.GetSettings();
	if (!settings.is_object())
		settings = nlohmann::json::object();

	settings[kSceneRenderOptionKey] = GetSceneRenderOption();
}

void EngineRuntime::ApplySceneRenderOption(const SceneCodec& scene)
{
	Scene3DRenderOption option{};

	const auto& settings = scene.GetSettings();
	if (settings.is_object())
	{
		const auto value = settings.find(kSceneRenderOptionKey);
		if (value != settings.end() && value->is_object())
		{
			try
			{
				option = value->get<Scene3DRenderOption>();
			}
			catch (const nlohmann::json::exception&)
			{
				option = Scene3DRenderOption{};
			}
		}
	}

	SetSceneRenderOption(option);
}

namespace
{
	// settings.editorFreeCamera：编辑器保存场景时记下的视角。读出可用的相机位姿返回 true；
	// fov/near/far 单独校验，合法才覆盖。
	bool ReadSavedViewCamera(const nlohmann::json* settings, Transform& transform, CameraComponent& camera)
	{
		if (!settings || !settings->is_object())
			return false;
		const auto it = settings->find("editorFreeCamera");
		if (it == settings->end() || !it->is_object())
			return false;
		const auto& data = *it;

		const auto readFloats = [](const nlohmann::json& value, size_t count, float* out) {
			if (!value.is_array() || value.size() != count)
				return false;
			for (size_t i = 0; i < count; ++i)
			{
				if (!value[i].is_number())
					return false;
				out[i] = value[i].get<float>();
				if (!std::isfinite(out[i]))
					return false;
			}
			return true;
			};
		const auto readFloat = [](const nlohmann::json& object, const char* key, float& out) {
			const auto value = object.find(key);
			if (value == object.end() || !value->is_number())
				return false;
			out = value->get<float>();
			return std::isfinite(out);
			};

		try
		{
			float fov = 0.f, nearPlane = 0.f, farPlane = 0.f;
			if (readFloat(data, "fov", fov) && readFloat(data, "nearPlane", nearPlane) && readFloat(data, "farPlane", farPlane)
				&& fov > 0.f && fov < 180.f && nearPlane > 0.f && farPlane > nearPlane)
			{
				camera.fov = fov;
				camera.nearPlane = nearPlane;
				camera.farPlane = farPlane;
			}

			const auto cameraTransform = data.find("cameraTransform");
			if (cameraTransform == data.end() || !cameraTransform->is_object()
				|| !cameraTransform->contains("position") || !cameraTransform->contains("rotation"))
				return false;

			float position[3];
			float rotation[4];
			if (!readFloats(cameraTransform->at("position"), 3, position) || !readFloats(cameraTransform->at("rotation"), 4, rotation))
				return false;

			glm::quat quaternion(rotation[0], rotation[1], rotation[2], rotation[3]);	// 存的顺序是 w, x, y, z
			const float length = glm::length(quaternion);
			if (!std::isfinite(length) || length <= 1e-6f)
				return false;

			transform.position = glm::vec3(position[0], position[1], position[2]);
			transform.rotation = glm::normalize(quaternion);
			return true;
		}
		catch (const nlohmann::json::exception&)
		{
			return false;
		}
	}

	// 静止的兜底相机：位姿优先取场景里存的编辑器视角，否则用和编辑器默认一样的视角（(0,10,10)，yaw -90，pitch -45）。
	Entity CreateFallbackCamera(World& world, const nlohmann::json* settings)
	{
		Transform transform(glm::vec3(0.f, 10.f, 10.f));
		CameraComponent camera;
		camera.fov = 80.f;
		camera.nearPlane = 0.1f;
		camera.farPlane = 800.f;

		if (!ReadSavedViewCamera(settings, transform, camera))
		{
			// 与 CameraFollowSystem 的约定一致：Transform::GetDirection() = rotation * (0,0,1) = 相机朝向
			CameraFrontData front(-90.f, -45.f, camera.worldUp);
			transform.rotation = glm::quatLookAt(-glm::normalize(front.cameraFront), glm::vec3(0.f, 1.f, 0.f));
		}

		Entity entity = world.createEntity();
		entity.addComponent<Transform>() = transform;
		auto& cameraComponent = entity.addComponent<CameraComponent>();
		cameraComponent.worldUp = camera.worldUp;
		cameraComponent.fov = camera.fov;
		cameraComponent.nearPlane = camera.nearPlane;
		cameraComponent.farPlane = camera.farPlane;
		return entity;
	}

	// 宿主已经设了主相机（编辑器的自由相机）就不动；否则选场景相机，再没有就建兜底相机。
	// 走 SetMainCamera，World 的主相机记录和 TagMainCamera 才一致（Audio 等按 GetMainCameraEntity 取）。
	void EnsureMainCamera(World& world, const nlohmann::json* settings)
	{
		if (world.HasMainCameraEntity())
			return;

		Entity camera = EngineRuntime::FindSceneMainCamera(world);
		if (!camera)
			camera = CreateFallbackCamera(world, settings);
		world.SetMainCamera(camera);
	}
}

Entity EngineRuntime::FindSceneMainCamera(World& world, const std::function<bool(Entity)>& exclude)
{
	Entity firstCamera;
	for (Entity entity : world.getEntitiesWith<Transform, CameraComponent>())
	{
		if (exclude && exclude(entity))
			continue;
		if (entity.hasComponent<TagMainCamera>())
			return entity;
		if (!firstCamera)
			firstCamera = entity;
	}
	return firstCamera;
}

bool EngineRuntime::OpenScene(const std::string& sceneAsset, const SceneOpenHooks& hooks, std::string* error)
{
	if (!m_initialized)
	{
		if (error)
			*error = "EngineRuntime 必须先 Initialize 才能打开场景";
		return false;
	}

	auto* project = m_project.get();
	if (!project->IsProjectOpen())
	{
		if (error)
			*error = "还没有打开工程，场景要靠工程里的资产库解析资源";
		return false;
	}

	auto database = project->GetDatabase();
	if (!database)
	{
		if (error)
			*error = "工程资产库不可用";
		return false;
	}

	// 一个参数两种写法：先当 GUID 找，再当工程内资源路径找。
	std::shared_ptr<AssetMeta> meta = database->GetAssetMetaByGuid(sceneAsset);
	if (!meta || meta->type != AssetType::Scene)
		meta = database->GetAssetMetaByPath(sceneAsset);

	if (!meta || meta->type != AssetType::Scene)
	{
		if (error)
			*error = "找不到场景资源：" + sceneAsset;
		return false;
	}

	auto sceneObject = project->LoadAsset(meta->guid);
	auto scene = sceneObject ? sceneObject->AsScene() : nullptr;
	if (!scene)
	{
		if (error)
			*error = "场景资源加载失败：" + sceneAsset;
		return false;
	}

	// 场景数据的反序列化与资源解析交给引擎，宿主只决定自己那部分内容。
	return OpenSceneInternal(scene, hooks, meta->path, error);
}

bool EngineRuntime::OpenScene(const std::shared_ptr<SceneCodec>& scene, const SceneOpenHooks& hooks, std::string* error)
{
	return OpenSceneInternal(scene, hooks, {}, error);
}

bool EngineRuntime::OpenSceneInternal(const std::shared_ptr<SceneCodec>& scene, const SceneOpenHooks& hooks,
	const std::string& scenePath, std::string* error)
{
	if (!m_initialized)
	{
		if (error)
			*error = "EngineRuntime 必须先 Initialize 才能打开场景";
		return false;
	}

	if (!scene)
	{
		if (error)
			*error = "场景数据为空";
		return false;
	}
	if (m_sceneChangeInProgress.load(std::memory_order_acquire))
	{
		std::lock_guard<std::mutex> lock(m_sceneLoadResultMutex);
		if (m_sceneTransitionWorkerId != std::this_thread::get_id())
		{
			if (error) *error = "场景转场期间不能并行打开另一场景";
			return false;
		}
	}
	if (m_sceneChangeInProgress.load(std::memory_order_acquire))
		SetSceneTransitionData("building_world", 55.0f, "Building scene world");

	auto* project = m_project.get();

	// 资源解析交给工程资产库：场景里只存 GUID，具体模型/材质/脚本由这里查出来。
	const bool opened = OpenEmptyScene([this, project, &scene, &hooks](World& world) {
		if (hooks.prepare && !hooks.prepare(world))
			return false;

		auto resolveScriptAsset = [project](const AssetGUID& guid) -> std::shared_ptr<ScriptSourceData> {
			auto database = project ? project->GetDatabase() : nullptr;
			auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
			if (!meta || meta->type != AssetType::Script)
				return nullptr;
			auto asset = project->LoadAsset(guid);
			return asset ? asset->AsScript() : nullptr;
			};
		auto resolveModelAsset = [project](const AssetGUID& guid) -> std::shared_ptr<StaticModel>
			{
				if (guid == "DefaultCube")
					return RenderHelper::GetCubeModel(glm::vec3(0.5f), 1.0f, guid);
				if (guid == "DefaultSphere")
					return RenderHelper::GetSphereModel(0.5f, 72, 36, guid);

				auto database = project ? project->GetDatabase() : nullptr;
				auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
				if (!meta || !(meta->type == AssetType::StaticModel || meta->type == AssetType::StaticMesh))
					return nullptr;

				auto asset = project->LoadAsset(guid);
				if (!asset)
					return nullptr;

				if (meta->type == AssetType::StaticModel)
					return asset->AsStaticModel();
				if (meta->type == AssetType::StaticMesh)
				{
					auto meshes = asset->AsStaticMesh();
					if (meshes.empty())
						return nullptr;
					auto model = std::make_shared<StaticModel>();
					for (auto& info : meshes)
						model->AddMesh(info.mesh, std::make_shared<Material>(), info.meshLod);
					model->SetAssetGUID(guid);
					return model;
				}
				return nullptr;
			};
		auto resolveSkinnedModelAsset = [project](const AssetGUID& guid) -> std::shared_ptr<SkinnedModel>
			{
				auto database = project ? project->GetDatabase() : nullptr;
				auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
				if (!meta || !(meta->type == AssetType::SkinnedModel || meta->type == AssetType::SkinnedMesh))
					return nullptr;

				auto asset = project->LoadAsset(guid);
				if (!asset)
					return nullptr;

				if (meta->type == AssetType::SkinnedModel)
					return asset->AsSkinnedModel();
				if (meta->type == AssetType::SkinnedMesh)
				{
					auto meshes = asset->AsSkinnedMesh();
					if (meshes.empty())
						return nullptr;
					auto model = std::make_shared<SkinnedModel>();
					for (auto& mesh : meshes)
						model->AddMesh(mesh, std::make_shared<Material>());
					model->SetAssetGUID(guid);
					return model;
				}
				return nullptr;
			};
		auto resolveSkeletonAsset = [project](const AssetGUID& guid) -> std::shared_ptr<Skeleton> {
			auto database = project ? project->GetDatabase() : nullptr;
			auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
			if (!meta || meta->type != AssetType::Skeleton)
				return nullptr;
			auto asset = project->LoadAsset(guid);
			return asset ? asset->AsSkeleton() : nullptr;
			};
		auto resolveAnimationClipAsset = [project](const AssetGUID& guid) -> std::shared_ptr<AnimationClip> {
			auto database = project ? project->GetDatabase() : nullptr;
			auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
			if (!meta || meta->type != AssetType::AnimationClip)
				return nullptr;
			auto asset = project->LoadAsset(guid);
			return asset ? asset->AsAnimationClip() : nullptr;
			};
		auto resolveMaterialAsset = [project](const AssetGUID& guid) -> std::shared_ptr<Material> {
			auto database = project ? project->GetDatabase() : nullptr;
			auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
			if (!meta || meta->type != AssetType::Material)
				return nullptr;
			auto asset = project->LoadAsset(guid);
			return asset ? asset->AsMaterial() : nullptr;
			};

		// 面光源纹理:只在打开场景这一刻触发一次。加载原图 -> 拷贝一份独立的 512 尺寸纹理(不共享原图对象,
		// 面光源各自一份,销毁时跟着 AreaLightTextureRuntime 这个运行时组件走,没有额外的缓存表要维护) ->
		// 生成 mip(先用 Texture2D 自带的标准降采样,不是真正的高斯模糊预滤波,后续再换)。
		auto resolveAreaLightTextureAsset = [project](const AssetGUID& guid) -> std::shared_ptr<Texture2D> {
			auto database = project ? project->GetDatabase() : nullptr;
			auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
			if (!meta || meta->type != AssetType::Texture)
				return nullptr;
			auto asset = project->LoadAsset(guid);
			auto source = asset ? asset->AsTexture() : nullptr;
			return RenderHelper::BuildAreaLightTexture(source);
			};

		auto resolveEnvironmentCubeAsset = [project](const AssetGUID& guid) -> std::shared_ptr<TextureCube> {
			auto database = project ? project->GetDatabase() : nullptr;
			auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
			if (!meta || meta->type != AssetType::HdrEnvironment)
				return nullptr;
			auto asset = project->LoadAsset(guid);
			auto environment = asset ? asset->AsEnvironment() : nullptr;
			return environment ? environment->GetBackground() : nullptr;
			};

		auto resolveAnimationGraphAsset = [project](const AssetGUID& guid) -> std::shared_ptr<AnimationGraph> {
			auto database = project ? project->GetDatabase() : nullptr;
			auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
			if (!meta || meta->type != AssetType::AnimationGraph)
				return nullptr;
			auto asset = project->LoadAsset(guid);
			return asset ? asset->AsAnimationGraph() : nullptr;
			};

		auto resolveEffectAsset = [project](const AssetGUID& guid) -> std::shared_ptr<const EffectDefinition> {
			auto database = project ? project->GetDatabase() : nullptr;
			auto meta = database ? database->GetAssetMetaByGuid(guid) : nullptr;
			if (!meta || meta->type != AssetType::Effect)
				return nullptr;
			auto asset = std::dynamic_pointer_cast<EffectAsset>(project->LoadAsset(guid));
			return asset ? std::make_shared<EffectDefinition>(asset->GetDefinition()) : nullptr;
			};

		if (!scene->Deserialize(world, resolveScriptAsset, resolveModelAsset, resolveSkinnedModelAsset, resolveSkeletonAsset, resolveAnimationClipAsset, resolveMaterialAsset, resolveAreaLightTextureAsset, resolveEnvironmentCubeAsset, resolveAnimationGraphAsset, resolveEffectAsset))
			return false;

		ApplySceneRenderOption(*scene);

		if (hooks.finish)
			hooks.finish(world, *scene);

		// 宿主没给相机就用场景的；场景里也没有就按场景存的视角建兜底相机（否则 3D 帧没有相机，视图矩阵全是 NaN）
		EnsureMainCamera(world, &scene->GetSettings());

		// 宿主在 prepare 里塞进来的实体和场景内容一起走一帧更新，首帧才是对的。
		world.update(16);
		return true;
		});

	if (!opened && error)
		*error = "场景反序列化失败";
	if (opened)
	{
		if (m_sceneChangeInProgress.load(std::memory_order_acquire))
		{
			SetSceneTransitionData("finalizing", 95.0f, "Finalizing scene");
			std::lock_guard<std::mutex> lock(m_sceneLoadResultMutex);
			m_sceneLoadScenePath = scenePath;
			m_sceneLoadSceneName = scene->GetName();
		}
		else
			PublishSceneLoaded(scenePath, scene->GetName());
	}
	return opened;
}

void EngineRuntime::PublishSceneLoaded(const std::string& scenePath, const std::string& sceneName)
{
	m_messages.Post(UI::EngineEvents::MakeSceneLoaded(scenePath, sceneName));
}

void EngineRuntime::BindVulkanRenderer(std::shared_ptr<VKRenderer3D> renderer)
{
	if (!m_renderer)
		return;
	m_renderer->SetVulkanRenderer(std::move(renderer));
	if (m_world)
		if (auto* renderSystem = m_world->getSystem<RenderSystem>())
			m_renderer->BindRenderSystem(*renderSystem);
}

bool EngineRuntime::LoadProjectModules(std::string* error)
{
	if (!m_initialized)
	{
		if (error)
			*error = "EngineRuntime must be initialized before loading project modules";
		return false;
	}

	m_hostServices.serviceOwner = this;
	m_hostServices.registerMessageHandler = m_renderer ? &EngineRuntime::OnModuleRegisterMessageHandler : nullptr;
	m_hostServices.postMessage = m_renderer ? &EngineRuntime::OnModulePostMessage : nullptr;
	m_hostServices.sendMessage = m_renderer ? &EngineRuntime::OnModuleSendMessage : nullptr;
	// 请求族：只登记，由宿主 Take 后裁决
	m_hostServices.requestSceneChange = &EngineRuntime::OnModuleRequestSceneChange;
	m_hostServices.requestQuit = &EngineRuntime::OnModuleRequestQuit;
	m_hostServices.requestCursorCaptured = &EngineRuntime::OnModuleRequestCursorCaptured;
	m_hostServices.requestMouseInputEnabled = &EngineRuntime::OnModuleRequestMouseInputEnabled;
	m_hostServices.requestKeyboardInputEnabled = &EngineRuntime::OnModuleRequestKeyboardInputEnabled;
	m_hostServices.requestInputEnabled = &EngineRuntime::OnModuleRequestInputEnabled;
	// 设置族：引擎侧直接生效
	m_hostServices.setWorldTimeScale = &EngineRuntime::OnModuleSetWorldTimeScale;
	// 查询族
	m_hostServices.isKeyDown = &EngineRuntime::OnModuleIsKeyDown;
	// 资产解析：模块（如 GamePlayModule 生成枪械）按 GUID 或工程内资源路径取工程资产
	m_hostServices.resolveAsset = &EngineRuntime::OnModuleResolveAsset;

	if (!m_moduleManager)
		m_moduleManager = std::make_unique<NComponentCodec::EngineModuleManager>(ToModuleHost(m_config.hostType), &m_hostServices);

	namespace fs = std::filesystem;
	for (const auto& module : m_activeModules)
	{
		if (!module.enabled) continue;
#ifdef _DEBUG
		const auto& binary = module.debug;
#else
		const auto& binary = module.release;
#endif
		std::string reason;
		try
		{
			auto root = fs::canonical(m_project->GetProjectFolderFullPath().empty()
				? fs::current_path() : fs::path(m_project->GetProjectFolderFullPath()));
			auto path = fs::canonical(root / binary);
			auto relative = path.lexically_relative(root);
			if (binary.empty() || relative.empty() || *relative.begin() == ".." || !fs::is_regular_file(path))
				reason = "缺少当前配置的项目内 DLL";
			else if (m_moduleManager->LoadModule(path, module.id, &reason))
				continue;
		}
		catch (const std::exception& e) { reason = e.what(); }
		if (error) *error = std::format("{} [{}] {}: {}", module.id, NComponentCodec::EngineBuildConfig, binary, reason);
		UnloadModules();
		return false;
	}
	return true;
}

void EngineRuntime::UnloadModules()
{
	if (!m_moduleManager)
		return;

	for (const auto& moduleId : m_moduleManager->GetLoadedModuleIds())
		m_messages.UnregisterByModule(moduleId);

	m_moduleManager->UnloadAll();
	m_moduleManager.reset();
}

void EngineRuntime::StepEditorFrame(float deltaMilliseconds)
{
	if (!m_world || m_world->isRunning())
		return;

	auto access = m_world->AcquireEditorAccess();
	if (m_world->isRunning())
		return;
	m_messages.Discard();

	m_world->ProcessCommands();

	// 编辑态没有场景线程跑 AudioSystem::postUpdate，但音频资产预览等 voice 仍需要每帧推进
	// 音量/音高斜坡（SeekAudio 交叉淡化、旧 voice 的淡出回收、参数渐变都靠它）。
	if (m_audioDevice)
		m_audioDevice->Update3DAudio();

	if (auto* physicsSystem = m_world->getSystem<PhysicsSystem>())
		physicsSystem->fixedUpdate(0.f);

	if (m_inputContext)
	{
		const auto inputFrame = m_inputContext->ConsumeFrame();
		for (Entity entity : m_world->getAllEntity())
		{
			if (!entity.hasComponents<TagCurrentControl, TagFreeCamera, PlayerInput, Controller>())
				continue;

			auto& input = entity.getComponent<PlayerInput>();
			auto& controller = entity.getComponent<Controller>();

			SyncPlayerInput(input, inputFrame);
			ApplyDefaultControllerInput(input, controller);
		}
	}

	if (auto* cameraSystem = m_world->getSystem<CameraFollowSystem>())
		cameraSystem->postUpdate(deltaMilliseconds);
	m_world->RefreshSceneTree();
	if (auto* animationSystem = m_world->getSystem<AnimationSystem>())
		animationSystem->postUpdate(0.f);
	// 编辑态不推进动图时间，但要解析资源：拖进来的精灵 / 动图马上就能看到（停在当前帧）
	if (auto* resource2D = m_world->getSystem<Render2DResourceSystem>())
		resource2D->postUpdate(0.f);
	if (auto* renderSystem = m_world->getSystem<RenderSystem>())
		renderSystem->postUpdate(deltaMilliseconds);
}

void EngineRuntime::StartSceneThread(float logicDeltaMilliseconds, float fixedDeltaMilliseconds)
{
	if (!m_world || m_sceneThread || m_world->isRunning())
		return;

	auto access = m_world->AcquireEditorAccess();
	if (m_world->isRunning())
		return;
	m_world->setLogicDeltaTime(logicDeltaMilliseconds);
	m_world->setFixedDeltaTime(fixedDeltaMilliseconds);
	m_world->start();

	// 记下来：切完场景要按同样的节拍把线程重新拉起来。
	m_logicDeltaMilliseconds = logicDeltaMilliseconds;
	m_fixedDeltaMilliseconds = fixedDeltaMilliseconds;

	m_sceneStop = false;
	m_sceneThread = std::make_shared<std::thread>(&EngineRuntime::SceneThreadLoop, this);
}

void EngineRuntime::SceneThreadLoop()
{
	auto world = m_world;
	if (!world)
		return;

	const float logicDelta = world->getLogicDeltaTime();
	const float fixedDelta = world->getFixedDeltaTime();
	const uint32_t targetFps = static_cast<uint32_t>(1000.f / std::min(logicDelta, fixedDelta)) + 1u;

	DynamicFpsController fpsController(targetFps);
	fpsController.reset();
	bool firstUpdate = true;
	while (!m_sceneStop)
	{
		bool waitedForEditor = false;
		if (!world->RunFrame([&] {
			// RunFrame 期间本线程持有 World 访问权；把消息总线的派发上下文铺满整帧，
			// 这样 Pump 派发和 world->update 里的 System 都能同步 Execute/Send（同线程退化为 Execute）。
			m_messages.BeginDispatch(*world);
			struct DispatchScope
			{
				EngineRuntime& self;
				~DispatchScope() { self.m_messages.EndDispatch(); }
			} scope{ *this };
			// Exclude editor ownership time from the simulation step.
			if (waitedForEditor) fpsController.reset();
			// 把通过宿主闸门进来的按键状态变化广播成引擎事件，和 UI 事件同帧派发。
			if (m_inputContext)
			{
				for (const auto& event : m_inputContext->TakeKeyStateEvents())
					m_messages.Post(UI::EngineEvents::MakeKeyState(event.key, event.down));
			}
			PumpUiEvents();
			// Gameplay modules can resolve startup assets on their first update.
			if (firstUpdate)
			{
				ScopedAssetLoadSession startupAssets(m_project->BeginLoadSession());
				world->update(fpsController.getTimeDiffMS());
				firstUpdate = false;
			}
			else
				world->update(fpsController.getTimeDiffMS());
			}, &waitedForEditor)) break;
		fpsController.run();
	}
}

void EngineRuntime::StopSceneThread()
{
	m_sceneStop = true;
	if (m_world)
		m_world->RequestFrameStop();
	if (m_sceneThread)
	{
		if (m_sceneThread->joinable())
			m_sceneThread->join();
		m_sceneThread.reset();
	}
	// Join before stopping the world. Drain commands submitted just before
	// the thread stopped so their futures are completed.
	if (m_world)
	{
		m_world->stop();
		auto access = m_world->AcquireEditorAccess();
		m_world->ProcessCommands();
	}
	// 场景线程停了就不会再 Pump，唤醒所有阻塞中的 Send。
	m_messages.Discard();
}

void EngineRuntime::SetTargetFps(uint32_t fps)
{
	if (m_renderer)
		m_renderer->SetTargetFps(fps);
}

uint32_t EngineRuntime::GetTargetFps() const
{
	return m_renderer ? m_renderer->GetTargetFps() : 0u;
}

void EngineRuntime::SetWorldTimeScale(float scale)
{
	if (!std::isfinite(scale))
		return;

	m_worldTimeScale = std::clamp(scale, 0.0f, 20.0f);

	if (m_world)
		m_world->setTimeScale(m_worldTimeScale);
}

float EngineRuntime::GetWorldTimeScale() const
{
	// 以当前 World 为准：宿主可能绕过引擎直接改过它。
	return m_world ? m_world->getTimeScale() : m_worldTimeScale;
}

Render::Renderer* EngineRuntime::GetRenderer()
{
	return m_renderer.get();
}

const Render::Renderer* EngineRuntime::GetRenderer() const
{
	return m_renderer.get();
}

Render::Renderer3D* EngineRuntime::GetRenderer3D()
{
	if (!m_renderer || !m_config.HasModule(EngineRuntimeModule::Render))
		return nullptr;
	return m_renderer->GetRenderer3D();
}

const Render::Renderer3D* EngineRuntime::GetRenderer3D() const
{
	if (!m_renderer || !m_config.HasModule(EngineRuntimeModule::Render))
		return nullptr;
	return m_renderer->GetRenderer3D();
}

namespace
{
	// 按资产路径查资产库。库里的路径是导入时 fs::path::string() 的结果（Windows 上是反斜杠、系统代码页），
	// .ui 里一般写正斜杠、UTF-8（编辑器"复制资产路径"复制出来的就是这种），几种写法都试一下
	std::shared_ptr<AssetMeta> FindAssetMetaByPath(AssetDatabase& database, const std::string& reference)
	{
		std::vector<std::string> bases{ reference };
		try
		{
			const std::string native = std::filesystem::path(reinterpret_cast<const char8_t*>(reference.c_str())).string();
			if (native != reference)
				bases.push_back(native);
		}
		catch (...) {}	// 不是合法 UTF-8 就只按原样查

		for (const auto& base : bases)
		{
			std::string backslash = base;
			std::replace(backslash.begin(), backslash.end(), '/', '\\');
			std::string slash = base;
			std::replace(slash.begin(), slash.end(), '\\', '/');
			const std::string* candidates[] = { &base, &backslash, &slash };
			for (const std::string* candidate : candidates)
			{
				if (auto found = database.GetAssetMetaByPath(*candidate))
					return found;
			}
		}
		return nullptr;
	}

	const char* AssetTypeName(AssetType type)
	{
		switch (type)
		{
		case AssetType::Texture: return "Texture";
		case AssetType::Sprite: return "Sprite";
		case AssetType::AnimatedImage: return "AnimatedImage";
		case AssetType::Material: return "Material";
		case AssetType::StaticMesh: return "StaticMesh";
		case AssetType::StaticModel: return "StaticModel";
		case AssetType::Scene: return "Scene";
		case AssetType::Script: return "Script";
		case AssetType::UiDocument: return "UiDocument";
		case AssetType::UiStyle: return "UiStyle";
		case AssetType::Audio: return "Audio";
		case AssetType::HdrEnvironment: return "HdrEnvironment";
		default: return "其他类型";
		}
	}
}

// 把一个查到的 meta 变成可用的图像：类型对、资产能加载、贴图 / 帧真的加载出来了才算有效。
// 无效时返回空，并在 why 里写原因
Render2D::ImageSource EngineRuntime::LoadImageAsset(const AssetMeta& meta, std::string& why)
{
	const bool isSprite = meta.type == AssetType::Sprite || meta.type == AssetType::Texture;
	const bool isAnimated = meta.type == AssetType::AnimatedImage;
	if (!isSprite && !isAnimated)
	{
		why = std::string("类型是 ") + AssetTypeName(meta.type) + "，只能用 Sprite / Texture / AnimatedImage";
		return {};
	}

	auto asset = m_project->LoadAsset(meta.guid);
	if (!asset)
	{
		why = "资产加载失败";
		return {};
	}

	Render2D::ImageSource source;
	if (isSprite)
	{
		auto sprite = asset->AsSprite();
		const auto texture = sprite ? sprite->GetTexture() : nullptr;
		if (!texture || texture->IsEmpty())
		{
			why = std::string(AssetTypeName(meta.type)) + " 资产没有加载出贴图（原图丢失或解码失败）";
			return {};
		}
		source.sprite = std::move(sprite);
	}
	else
	{
		auto animated = asset->AsAnimatedImage();
		if (!animated || animated->GetFrameCount() == 0)
		{
			why = "AnimatedImage 资产没有加载出帧（原图丢失或解码失败）";
			return {};
		}
		source.animated = std::move(animated);
	}
	return source;
}

Render2D::ImageSource EngineRuntime::ResolveImageReference(const std::string& reference)
{
	if (reference.empty() || !m_project || !m_project->IsProjectOpen())
		return {};

	auto database = m_project->GetDatabase();
	if (!database)
		return {};

	std::string pathWhy, guidWhy;
	if (auto meta = FindAssetMetaByPath(*database, reference))
	{
		auto source = LoadImageAsset(*meta, pathWhy);
		if (source.IsValid())
			return source;
	}
	else
	{
		pathWhy = "资产库里没有这个资产路径";
	}

	if (auto meta = database->GetAssetMetaByGuid(reference))
	{
		auto source = LoadImageAsset(*meta, guidWhy);
		if (source.IsValid())
			return source;
	}
	else
	{
		guidWhy = "资产库里没有这个 GUID";
	}

	std::cerr << "[UI 图像] " << reference << "：找不到可用的图像资产。按资产路径：" << pathWhy << "；按 GUID：" << guidWhy << std::endl;
	return {};
}

Render::Renderer2D* EngineRuntime::GetRenderer2D()
{
	return m_renderer ? m_renderer->GetRenderer2D() : nullptr;
}

const Render::Renderer2D* EngineRuntime::GetRenderer2D() const
{
	return m_renderer ? m_renderer->GetRenderer2D() : nullptr;
}

void EngineRuntime::RegisterBaseSystems(World& world)
{
	if (!m_initialized)
		throw std::logic_error("EngineRuntime must be initialized before opening a scene");

	// 先注册完整的内置运行时流水线，之后才允许项目模块注册它自己的系统。
	world.registerSystem<ScriptSystem>(ToSystemPriority(EngineSystemPriority::Script));
	// 输入/音频系统跟着对应服务走：服务没建就不注册，免得系统拿到空服务。
	if (m_inputContext)
		world.registerSystem<LocalInputSystem>(ToSystemPriority(EngineSystemPriority::Input), m_inputContext);
	world.registerSystem<LifetimeSystem>(ToSystemPriority(EngineSystemPriority::Lifetime));
	world.registerSystem<PhysicsSystem>(ToSystemPriority(EngineSystemPriority::Physics));
	world.registerSystem<DestroySystem>(ToSystemPriority(EngineSystemPriority::Destroy));
	world.registerSystem<CameraFollowSystem>(ToSystemPriority(EngineSystemPriority::CameraFollow));
	// TransformSystem 是 World 内置系统（随 World 创建，优先级见 TransformSystem::Priority），这里不用再注册
	if (m_audioDevice)
	{
		auto& audioSystem = world.registerSystem<AudioSystem>(ToSystemPriority(EngineSystemPriority::Audio), m_audioDevice);
		audioSystem.SetAudioResolver([this](const std::string& reference) -> std::shared_ptr<AudioInfo>
			{
				if (!m_project || reference.empty())
					return nullptr;
				auto database = m_project->GetDatabase();
				std::shared_ptr<AssetMeta> meta;
				if (database)
				{
					meta = FindAssetMetaByPath(*database, reference);
					if (!meta)
						meta = database->GetAssetMetaByGuid(reference);
				}
				if (!meta || meta->type != AssetType::Audio)
					return nullptr;
				auto asset = m_project->LoadAsset(meta->guid);
				return asset && asset->GetType() == AssetType::Audio ? asset->AsAudio() : nullptr;
			});
	}
	world.registerSystem<AnimationSystem>(ToSystemPriority(EngineSystemPriority::Animation));
	world.registerSystem<EffectSystem>(ToSystemPriority(EngineSystemPriority::Effect));
	world.registerSystem<LaserBeamSystem>(ToSystemPriority(EngineSystemPriority::LaserBeam));

	world.registerSystem<UIViewSystem>(ToSystemPriority(EngineSystemPriority::Render) + 100);
	if (auto* uiViewSystem = world.getSystem<UIViewSystem>())
	{
		uiViewSystem->SetDocumentLoader([this](const std::string& guid) -> std::shared_ptr<UI::ParseResult>
			{
				if (!m_project || guid.empty())
					return nullptr;

				auto asset = m_project->LoadAsset(guid);
				if (!asset)
					return nullptr;

				return asset->AsUIDocument();
			});
	}

	// 2D 资源桥：比 UIViewSystem 晚（文档先加载），比 RenderSystem 早（收集前资源已解析好）
	auto& resource2D = world.registerSystem<Render2DResourceSystem>(ToSystemPriority(EngineSystemPriority::Render) + 50);
	resource2D.SetImageResolver([this](const std::string& reference) { return ResolveImageReference(reference); });

	m_renderer->RegisterRenderSystem(world);
}

bool EngineRuntime::OpenEmptyScene(const std::function<bool(World&)>& initializeScene)
{
	if (!m_initialized)
		return false;

	ScopedAssetLoadSession sceneAssets(m_project->BeginLoadSession());
	auto candidate = std::make_shared<World>();
	candidate->setTimeScale(m_worldTimeScale);
	RegisterBaseSystems(*candidate);
	if (m_moduleManager)
		m_moduleManager->RegisterSystems(*candidate);
	if (initializeScene && !initializeScene(*candidate))
		return false;

	// 完全空的场景（比如工程没设默认场景）也给一台兜底相机；OpenScene 走到这里时已经有主相机了，不会重复建
	EnsureMainCamera(*candidate, nullptr);

	if (m_sceneChangeInProgress.load(std::memory_order_acquire))
		m_sceneChangeCandidateWorld = std::move(candidate);
	else
	{
		CloseScene();
		m_world = std::move(candidate);
	}
	return true;
}

void EngineRuntime::CloseScene()
{
	if (m_sceneTransitionThread.joinable() && m_sceneTransitionThread.get_id() != std::this_thread::get_id())
		m_sceneTransitionThread.join();
	m_sceneChangeInProgress.store(false, std::memory_order_release);
	m_sceneChangeCandidateWorld.reset();
	ClearSceneTransitionOverlay();
	StopSceneThread();
	if (m_world && m_world->isRunning())
		m_world->stop();
	if (m_world)
		m_world->ProcessCommands();
	m_world.reset();
	// 场景线程已停，不会再 Pump；唤醒所有阻塞中的 Send，避免调用方永久等待。
	m_messages.Discard();
}

void EngineRuntime::OnUiEvents(const std::vector<UI::UiEvent>& events)
{
	if (!events.empty())
		m_messages.Post(std::move(events));
}

void EngineRuntime::PumpUiEvents()
{
	if (!m_world)
		return;

	m_lastPumpReport = m_messages.Pump(*m_world);
}

bool EngineRuntime::Post(const UI::Message& source)
{
	return m_messages.Post(source);
}

bool EngineRuntime::Send(const UI::Message& source, UI::Message& dest)
{
	// 场景未运行或 UI 服务未开启时不接受：总线侧也无活动派发上下文，直接失败。
	if (!m_renderer || !m_world || !m_world->isRunning())
		return false;
	return m_messages.Send(source, dest);
}

bool EngineRuntime::Send(const UI::Message& source)
{
	UI::Message ignore;
	return Send(source, ignore);
}

void EngineRuntime::RequestSceneChange(const std::string& sceneAsset, const std::string& uiPath)
{
	if (sceneAsset.empty())
		return;

	{
		std::lock_guard<std::mutex> lock(m_pendingSceneMutex);
		m_pendingSceneAsset = sceneAsset;
		m_pendingSceneUiPath = uiPath;
		m_hasPendingScene.store(true, std::memory_order_release);
	}
}

bool EngineRuntime::TakeSceneChangeRequest(std::string& sceneAsset)
{
	std::string ignoredUiPath;
	return TakeSceneChangeRequest(sceneAsset, ignoredUiPath);
}

bool EngineRuntime::TakeSceneChangeRequest(std::string& sceneAsset, std::string& uiPath)
{
	{
		std::lock_guard<std::mutex> lock(m_pendingSceneMutex);
		if (!m_hasPendingScene.load(std::memory_order_acquire))
			return false;
		sceneAsset = std::move(m_pendingSceneAsset);
		uiPath = std::move(m_pendingSceneUiPath);
		m_pendingSceneAsset.clear();
		m_pendingSceneUiPath.clear();
		m_hasPendingScene.store(false, std::memory_order_release);
	}
	return !sceneAsset.empty();
}

void EngineRuntime::SetSceneChangeResumeSceneThread(bool resume)
{
	if (m_sceneChangeInProgress.load(std::memory_order_acquire))
		m_sceneChangeWasThreaded = resume;
}

bool EngineRuntime::PumpSceneChanges(std::string* error)
{
	if (m_sceneChangeInProgress.load(std::memory_order_acquire))
	{
		if (!m_sceneTransitionSettled)
		{
			if (!m_sceneLoadFinished.load(std::memory_order_acquire))
				return false;

			if (m_sceneTransitionThread.joinable())
				m_sceneTransitionThread.join();

			{
				std::lock_guard<std::mutex> lock(m_sceneLoadResultMutex);
				m_sceneTransitionSettledSuccess = m_sceneLoadResult;
				m_sceneTransitionSettledAsset = m_sceneLoadAsset;
				m_sceneTransitionSettledError = m_sceneLoadError;
				if (m_sceneTransitionSettledSuccess && m_sceneChangeCandidateWorld)
				{
					auto candidate = std::move(m_sceneChangeCandidateWorld);
					StopSceneThread();
					if (m_world && m_world->isRunning())
						m_world->stop();
					if (m_world)
						m_world->ProcessCommands();
					m_world.reset();
					m_messages.Discard();
					m_world = std::move(candidate);
					PublishSceneLoaded(m_sceneLoadScenePath, m_sceneLoadSceneName);
				}
				else
				{
					m_sceneTransitionSettledSuccess = false;
					if (m_sceneTransitionSettledError.empty())
						m_sceneTransitionSettledError = "场景加载线程没有生成有效 World";
					if (m_hasSceneTransitionPreviousRenderOption)
						SetSceneRenderOption(m_sceneTransitionPreviousRenderOption);
				}
			}

			m_sceneTransitionSettled = true;
			if (m_sceneTransitionSettledSuccess)
				SetSceneTransitionData("completed", 100.0f, "Complete");
			else
				SetSceneTransitionData("failed", 100.0f, m_sceneTransitionSettledError);
		}

		// 最短停留时间从引擎挂上转场覆盖时起算；缺少有效配置或覆盖时长为 0 时直接结束。
		if (m_sceneTransitionMinDisplayTimeMs > 0.0f)
		{
			const auto shownFor = std::chrono::duration<float, std::milli>(
				std::chrono::steady_clock::now() - m_sceneTransitionStartedAt).count();
			if (shownFor < m_sceneTransitionMinDisplayTimeMs)
				return false;
		}

		if (m_sceneChangeWasThreaded && m_world)
			StartSceneThread(m_logicDeltaMilliseconds, m_fixedDeltaMilliseconds);

		const bool opened = m_sceneTransitionSettledSuccess;
		if (!opened)
			m_messages.Post(UI::EngineEvents::MakeSceneTransitionFailed(
				m_sceneTransitionSettledAsset, m_sceneTransitionSettledError));
		// Do not block PumpSceneChanges: the host must still present frames, and
		// stopping editor playback can drain this pump without calling WaitImage.
		const auto* renderSystem = opened && m_sceneChangeWasThreaded && m_world && m_renderer &&
			m_renderer->IsFrameLoopRunning() && m_renderer->IsRenderTargetReady()
			? m_world->getSystem<RenderSystem>() : nullptr;
		ClearSceneTransitionOverlay(renderSystem ? renderSystem->SceneGeneration() : 0);
		m_sceneChangeInProgress.store(false, std::memory_order_release);
		m_sceneLoadFinished.store(false, std::memory_order_release);
		m_sceneChangeCandidateWorld.reset();
		m_hasSceneTransitionPreviousRenderOption = false;
		m_sceneTransitionSettled = false;
		m_sceneTransitionMinDisplayTimeMs = 0.0f;
		if (!opened && error)
			*error = m_sceneTransitionSettledError;
		m_sceneTransitionSettledAsset.clear();
		m_sceneTransitionSettledError.clear();
		return opened;
	}

	std::string sceneAsset;
	std::string uiPath;
	if (!TakeSceneChangeRequest(sceneAsset, uiPath))
		return false;

	m_sceneChangeWasThreaded = static_cast<bool>(m_sceneThread);
	StopSceneThread();
	m_sceneTransitionPreviousRenderOption = GetSceneRenderOption();
	m_hasSceneTransitionPreviousRenderOption = true;
	PrepareSceneTransitionOverlay(uiPath);

	SetSceneTransitionData("preparing", 0.0f, "Preparing transition");
	m_sceneChangeCandidateWorld.reset();
	m_sceneTransitionSettled = false;
	m_sceneTransitionSettledSuccess = false;
	m_sceneTransitionSettledAsset.clear();
	m_sceneTransitionSettledError.clear();
	m_sceneLoadFinished.store(false, std::memory_order_release);
	m_sceneChangeInProgress.store(true, std::memory_order_release);
	{
		std::lock_guard<std::mutex> lock(m_sceneLoadResultMutex);
		m_sceneLoadAsset = sceneAsset;
		m_sceneLoadError.clear();
		m_sceneLoadScenePath.clear();
		m_sceneLoadSceneName.clear();
		m_sceneTransitionWorkerId = {};
		m_sceneLoadResult = false;
	}
	m_sceneTransitionThread = std::thread([this, sceneAsset]()
		{
			{
				std::lock_guard<std::mutex> lock(m_sceneLoadResultMutex);
				m_sceneTransitionWorkerId = std::this_thread::get_id();
			}
			SetSceneTransitionData("loading_scene", 15.0f, "Loading scene asset");
			std::string loadError;
			bool opened = false;
			try
			{
				opened = OpenScene(sceneAsset, {}, &loadError);
			}
			catch (const std::exception& exception)
			{
				loadError = exception.what();
			}
			catch (...)
			{
				loadError = "场景加载时发生未知错误";
			}
			{
				std::lock_guard<std::mutex> lock(m_sceneLoadResultMutex);
				m_sceneLoadResult = opened;
				m_sceneLoadError = std::move(loadError);
			}
			m_sceneLoadFinished.store(true, std::memory_order_release);
		});
	return false;
}

void EngineRuntime::PrepareSceneTransitionOverlay(const std::string& uiPath)
{
	ClearSceneTransitionOverlay();
	if (uiPath.empty())
		return;
	if (!m_renderer || !m_project)
		return;

	auto database = m_project->GetDatabase();
	auto meta = database ? FindAssetMetaByPath(*database, uiPath) : nullptr;
	if (!meta && database)
		meta = database->GetAssetMetaByGuid(uiPath);
	if (!meta || meta->type != AssetType::UiDocument)
		return;
	auto asset = m_project->LoadAsset(meta->guid);
	auto document = asset ? asset->AsUIDocument() : nullptr;
	if (!document || !document->ok)
		return;

	auto images = std::make_shared<Render2D::UIImageTable>();
	std::set<std::string> references;
	std::function<void(const UI::UiNode&)> collect = [&](const UI::UiNode& node)
		{
			if (!node.image.empty()) references.insert(node.image);
			auto addStyleImage = [&references](const UI::StyleFields& style)
				{
					if (style.image && !style.image->empty()) references.insert(*style.image);
				};
			if (node.inlineStyle) addStyleImage(*node.inlineStyle);
			for (const auto& state : node.inlineStates) addStyleImage(state.second);
			if (auto resolved = document->resolved.find(&node); resolved != document->resolved.end())
			{
				addStyleImage(resolved->second.effective);
				for (const auto& state : resolved->second.states) addStyleImage(state.second);
			}
			for (const auto& child : node.children) collect(child);
		};
	collect(document->document.root);
	for (const auto& reference : references)
	{
		auto source = ResolveImageReference(reference);
		if (source.IsValid()) images->emplace(reference, std::move(source));
	}

	auto instance = std::make_shared<UI::UiInstanceState>();
	UI::SeedInstanceState(document->document, *instance);
	m_sceneTransitionDocument = std::move(document);
	m_sceneTransitionInstance = std::move(instance);
	m_sceneTransitionImages = std::move(images);
	SetSceneTransitionData("preparing", 0.0f, "Preparing transition");

	Render::RenderUIFrameData::View view;
	view.document = m_sceneTransitionDocument;
	view.instance = m_sceneTransitionInstance;
	view.images = m_sceneTransitionImages;
	view.layer = std::numeric_limits<int>::max();
	view.interactionEnabled = false;
	if (auto* rendererUI = m_renderer->GetRendererUI())
	{
		if (m_renderer->IsFrameLoopRunning() && m_renderer->IsRenderTargetReady())
		{
			m_sceneTransitionMinDisplayTimeMs = m_sceneTransitionDocument->document.transitionMinDisplayTimeMs;
			m_sceneTransitionStartedAt = std::chrono::steady_clock::now();
		}
		rendererUI->SetTransitionOverlay(std::move(view));
	}
}

void EngineRuntime::SetSceneTransitionData(const char* state, float progress, const std::string& message)
{
	auto instance = m_sceneTransitionInstance;
	if (!instance)
		return;
	std::lock_guard<CriticalSectionLock> lock(instance->mutex);
	instance->dataStrings["transition.state"] = state ? state : "";
	instance->dataStrings["transition.message"] = message;
	instance->dataNumbers["transition.progress"] = std::clamp(progress, 0.0f, 100.0f);
}

void EngineRuntime::ClearSceneTransitionOverlay(uint64_t revealOnGeneration)
{
	if (m_renderer)
		if (auto* rendererUI = m_renderer->GetRendererUI())
			rendererUI->ClearTransitionOverlay(revealOnGeneration);
	m_sceneTransitionDocument.reset();
	m_sceneTransitionInstance.reset();
	m_sceneTransitionImages.reset();
	m_sceneTransitionMinDisplayTimeMs = 0.0f;
}

void EngineRuntime::OnModuleRequestSceneChange(void* owner, const char* sceneAsset, const char* uiPath)
{
	auto* runtime = static_cast<EngineRuntime*>(owner);
	if (!runtime || !sceneAsset)
		return;
	runtime->RequestSceneChange(sceneAsset, uiPath ? uiPath : "");
}

bool EngineRuntime::OnModuleRegisterMessageHandler(void* owner, const char* moduleId, const char* topic,
	void* handlerOwner, NComponentCodec::ModuleMessageHandler handler)
{
	auto* runtime = static_cast<EngineRuntime*>(owner);
	if (!runtime || !runtime->m_renderer || !moduleId || !topic || !handler)
		return false;
	return runtime->m_messages.Register(moduleId, topic,
		[handlerOwner, handler](const UI::Message& source, UI::Message& dest, World& world)
		{
			handler(handlerOwner, source, dest, world);
		});
}

bool EngineRuntime::OnModulePostMessage(void* owner, const UI::Message* source)
{
	auto* runtime = static_cast<EngineRuntime*>(owner);
	return runtime && runtime->m_renderer && source && runtime->Post(*source);
}

bool EngineRuntime::OnModuleSendMessage(void* owner, const UI::Message* source, UI::Message* dest)
{
	auto* runtime = static_cast<EngineRuntime*>(owner);
	if (!runtime || !runtime->m_renderer || !source || !dest)
		return false;
	return runtime->Send(*source, *dest);
}

void EngineRuntime::RequestQuit()
{
	m_hasQuitRequest = true;
}

bool EngineRuntime::TakeQuitRequest()
{
	return m_hasQuitRequest.exchange(false);
}

void EngineRuntime::OnModuleRequestQuit(void* owner)
{
	auto* runtime = static_cast<EngineRuntime*>(owner);
	if (!runtime)
		return;
	runtime->RequestQuit();
}

void EngineRuntime::RequestHostInput(HostInputRequestKind kind, bool value)
{
	std::lock_guard<std::mutex> lock(m_hostInputRequestMutex);
	m_pendingHostInputRequests.push_back({ kind, value });
}

size_t EngineRuntime::TakeHostInputRequests(HostInputRequest* out, size_t capacity)
{
	if (!out || capacity == 0)
		return 0;

	std::lock_guard<std::mutex> lock(m_hostInputRequestMutex);
	const size_t count = std::min(m_pendingHostInputRequests.size(), capacity);
	for (size_t i = 0; i < count; ++i)
		out[i] = m_pendingHostInputRequests[i];
	m_pendingHostInputRequests.erase(m_pendingHostInputRequests.begin(),
		m_pendingHostInputRequests.begin() + static_cast<std::ptrdiff_t>(count));
	return count;
}

void EngineRuntime::ClearHostInputRequests()
{
	std::lock_guard<std::mutex> lock(m_hostInputRequestMutex);
	m_pendingHostInputRequests.clear();
}

void EngineRuntime::OnModuleRequestCursorCaptured(void* owner, bool captured)
{
	if (auto* runtime = static_cast<EngineRuntime*>(owner))
		runtime->RequestHostInput(HostInputRequestKind::CursorCaptured, captured);
}

void EngineRuntime::OnModuleRequestMouseInputEnabled(void* owner, bool enabled)
{
	if (auto* runtime = static_cast<EngineRuntime*>(owner))
		runtime->RequestHostInput(HostInputRequestKind::MouseInputEnabled, enabled);
}

void EngineRuntime::OnModuleRequestKeyboardInputEnabled(void* owner, bool enabled)
{
	if (auto* runtime = static_cast<EngineRuntime*>(owner))
		runtime->RequestHostInput(HostInputRequestKind::KeyboardInputEnabled, enabled);
}

void EngineRuntime::OnModuleRequestInputEnabled(void* owner, bool enabled)
{
	if (auto* runtime = static_cast<EngineRuntime*>(owner))
	{
		if (!enabled && runtime->m_inputContext)
			runtime->m_inputContext->ReleaseAllKeys();
		runtime->RequestHostInput(HostInputRequestKind::MouseInputEnabled, enabled);
		runtime->RequestHostInput(HostInputRequestKind::KeyboardInputEnabled, enabled);
	}
}

void EngineRuntime::OnModuleSetWorldTimeScale(void* owner, float scale)
{
	auto* runtime = static_cast<EngineRuntime*>(owner);
	if (runtime)
		runtime->SetWorldTimeScale(scale);
}

bool EngineRuntime::OnModuleIsKeyDown(void* owner, EngineKey key)
{
	auto* runtime = static_cast<EngineRuntime*>(owner);
	return runtime && runtime->m_inputContext && runtime->m_inputContext->IsKeyDown(key);
}

namespace
{
	// 模块资产解析共用：一个参数两种写法（参照 OpenScene 的资源解析）——
	// 先当 GUID 查，再当工程内路径查（路径分隔符 / 与 \ 都尝试），最后校验类型；
	// 类型不符 / 未打开工程一律返回空。
	std::shared_ptr<AssetMeta> FindModuleAssetMeta(ProjectManager* project, const char* assetRef, AssetType expected)
	{
		if (!project || !project->IsProjectOpen() || !assetRef || !*assetRef)
			return nullptr;
		auto database = project->GetDatabase();
		if (!database)
			return nullptr;

		auto meta = database->GetAssetMetaByGuid(AssetGUID(assetRef));
		if (meta && meta->type == expected)
			return meta;

		std::string path(assetRef);
		std::replace(path.begin(), path.end(), '/', '\\');
		meta = database->GetAssetMetaByPath(path);
		if (!meta || meta->type != expected)
		{
			std::replace(path.begin(), path.end(), '\\', '/');
			meta = database->GetAssetMetaByPath(path);
		}
		if (!meta || meta->type != expected)
			return nullptr;
		return meta;
	}
}

std::shared_ptr<void> EngineRuntime::OnModuleResolveAsset(void* owner, const char* assetRef, AssetType assetType)
{
	auto* runtime = static_cast<EngineRuntime*>(owner);
	if (!runtime)
		return nullptr;
	auto meta = FindModuleAssetMeta(runtime->m_project.get(), assetRef, assetType);
	if (!meta)
		return nullptr;
	auto asset = runtime->m_project->LoadAsset(meta->guid);
	if (!asset)
		return nullptr;

	switch (assetType)
	{
	case AssetType::StaticModel:    return asset->AsStaticModel();
	case AssetType::Effect:
		if (auto effect = std::dynamic_pointer_cast<EffectAsset>(asset))
			return std::make_shared<EffectDefinition>(effect->GetDefinition());
		return nullptr;
	case AssetType::SkinnedModel:   return asset->AsSkinnedModel();
	case AssetType::Skeleton:       return asset->AsSkeleton();
	case AssetType::AnimationClip:  return asset->AsAnimationClip();
	case AssetType::AnimationGraph: return asset->AsAnimationGraph();
	default:                        return nullptr;
	}
}

void EngineRuntime::RegisterEngineCommands()
{
	UI::MessageHandler handler = [this](const UI::Message& message, UI::Message& dest, World& world)
		{
			ApplyEngineCommand(message, dest, world);
		};

	for (const auto& desc : UI::EngineCommands::Table)
		m_messages.Register(UI::EngineModuleId, desc.name, handler);
}

void EngineRuntime::ApplyEngineCommand(const UI::Message& message, UI::Message& dest, World& world)
{
	const auto isTopic = [&](const char* topic) { return message.topic == topic; };
	if (isTopic(UI::EngineCommands::Setting3DGet))
	{
		dest = UI::EngineCommands::MakeSetting3DState(nlohmann::json(GetSceneRenderOption()).dump());
		return;
	}

	const Setting3DFlagCommand* flagCommand = nullptr;
	for (const Setting3DFlagCommand& command : kSetting3DFlagCommands)
	{
		if (isTopic(command.topic))
		{
			flagCommand = &command;
			break;
		}
	}
	const bool isVolumeLightOn = isTopic(UI::EngineCommands::Setting3DVolumeLightOn);
	const bool isAntiAliasingMode = isTopic(UI::EngineCommands::Setting3DAntiAliasingMode);
	const Setting3DConfigCommand* configCommand = nullptr;
	for (const Setting3DConfigCommand& command : kSetting3DConfigCommands)
	{
		if (isTopic(command.topic))
		{
			configCommand = &command;
			break;
		}
	}

	if (flagCommand || isVolumeLightOn || isAntiAliasingMode || configCommand)
	{
		Scene3DRenderOption option = GetSceneRenderOption();
		if (flagCommand)
		{
			if (!message.Find("enabled"))
				return;
			option.flags.*(flagCommand->member) = message.GetFlag("enabled");
		}
		else if (isVolumeLightOn)
		{
			if (!message.Find("enabled"))
				return;
			option.exponentialHeightFogParams.volumeFogOn = message.GetFlag("enabled");
		}
		else if (isAntiAliasingMode)
		{
			if (!message.Find("value"))
				return;
			const int mode = static_cast<int>(message.GetInteger("value"));
			if (mode < 0 || mode > static_cast<int>(Scene3DRenderOption::AntiAliasingMode::TAA))
				return;
			option.antiAliasingMode = static_cast<Scene3DRenderOption::AntiAliasingMode>(mode);
		}
		else
		{
			const std::string configText = message.GetText("json");
			if (configText.empty())
				return;

			try
			{
				const nlohmann::json patch = nlohmann::json::parse(configText);
				if (!patch.is_object())
					return;
				configCommand->apply(option, patch);
			}
			catch (const nlohmann::json::exception&)
			{
				return;
			}
		}
		SetSceneRenderOption(option);
	}

	if (message.topic == UI::EngineCommands::TargetFps)
	{
		if (!message.Find("value"))
			return;

		const int fps = std::clamp(static_cast<int>(message.GetInteger("value")), 0, 500);
		SetTargetFps(static_cast<uint32_t>(fps));
	}
	else if (message.topic == UI::EngineCommands::MasterVolume)
	{
		if (m_audioDevice && message.Find("value"))
			m_audioDevice->SetMasterVolumn(std::clamp(static_cast<float>(message.GetInteger("value")), 0.0f, 100.0f) / 100.0f);
	}
	else if (message.topic == UI::EngineCommands::ChannelVolume)
	{
		if (m_audioDevice && message.Find("channel") && message.Find("value"))
		{
			const AudioChannelID channel = message.GetUint32("channel");
			m_audioDevice->SetChannelVolumn(channel, std::clamp(static_cast<float>(message.GetInteger("value")), 0.0f, 100.0f) / 100.0f);
		}
	}
	else if (message.topic == UI::EngineCommands::UiInputEnabled)
	{
		if (m_renderer)
		{
			if (auto* rendererUI = m_renderer->GetRendererUI())
				rendererUI->SetUiInputEnabled(message.Find("value") && message.GetInteger("value") != 0);
		}
	}
}
