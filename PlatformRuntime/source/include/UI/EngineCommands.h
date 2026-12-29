#pragma once

// 引擎在消息总线上提供的基础命令。加一条：Table 加一行 + 一个 Make 函数 + ApplyEngineCommand 一个分支。

#include "Input/EngineKey.h"
#include "UI/Message.h"

namespace UI
{
	// 引擎在总线上用的"模块名"
	inline constexpr const char* EngineModuleId = "engine";

	namespace EngineCommands
	{
		inline constexpr const char* TargetFps = "engine.settings.target_fps";
		inline constexpr const char* MasterVolume = "engine.settings.master_volume";
		inline constexpr const char* ChannelVolume = "engine.settings.channel_volume";


		inline constexpr const char* UiInputEnabled = "engine.ui_input_enabled";


		inline constexpr const char* Setting3DBloomOn = "engine.setting3d.bloomon";
		inline constexpr const char* Setting3DSSAOOn = "engine.setting3d.ssaoon";
		inline constexpr const char* Setting3DSSROn = "engine.setting3d.ssron";
		inline constexpr const char* Setting3DSSGIOn = "engine.setting3d.ssgion";
		inline constexpr const char* Setting3DRTROn = "engine.setting3d.rtron";
		inline constexpr const char* Setting3DDDGION = "engine.setting3d.ddgion";
		inline constexpr const char* Setting3DRTGION = "engine.setting3d.rtgion";
		inline constexpr const char* Setting3DVolumeLightOn = "engine.setting3d.volumelighton";
		inline constexpr const char* Setting3DGammaOn = "engine.setting3d.gammaon";
		inline constexpr const char* Setting3DAntiAliasingMode = "engine.setting3d.antialiasingmode";
		inline constexpr const char* Setting3DDDGIProbeDrawOn = "engine.setting3d.ddgiprobe" "drawon";
		inline constexpr const char* Setting3DDrawTransparent = "engine.setting3d.drawtransparent";
		inline constexpr const char* Setting3DSkyboxOn = "engine.setting3d.skyboxon";
		inline constexpr const char* Setting3DExponentialHeightFogOn = "engine.setting3d.exponentialheightfogon";
		inline constexpr const char* Setting3DAtmosphereOn = "engine.setting3d.atmosphereon";
		inline constexpr const char* Setting3DVolumetricCloudOn = "engine.setting3d.volumetriccloudon";
		inline constexpr const char* Setting3DAutoExposureOn = "engine.setting3d.autoexposureon";
		inline constexpr const char* Setting3DLocalExposureOn = "engine.setting3d.localexposureon";
		inline constexpr const char* Setting3DCalculateOcclusionCulling = "engine.setting3d.calculateocclusionculling";
		inline constexpr const char* Setting3DBloomConfig = "engine.setting3d.bloomconfig";
		inline constexpr const char* Setting3DSSRConfig = "engine.setting3d.ssrconfig";
		inline constexpr const char* Setting3DSSGIConfig = "engine.setting3d.ssgiconfig";
		inline constexpr const char* Setting3DRTRConfig = "engine.setting3d.rtrconfig";
		inline constexpr const char* Setting3DRTGIConfig = "engine.setting3d.rtgiconfig";
		inline constexpr const char* Setting3DRayTraceGeneralConfig = "engine.setting3d.raytracegeneralconfig";
		inline constexpr const char* Setting3DVolumeLightConfig = "engine.setting3d.volumelightconfig";
		inline constexpr const char* Setting3DFogConfig = "engine.setting3d.fogconfig";
		inline constexpr const char* Setting3DAtmosphereConfig = "engine.setting3d.atmosphereconfig";
		inline constexpr const char* Setting3DVolumetricCloudConfig = "engine.setting3d.volumetriccloudconfig";
		inline constexpr const char* Setting3DSSAOConfig = "engine.setting3d.ssaoconfig";
		inline constexpr const char* Setting3DPostProcessConfig = "engine.setting3d.postprocessconfig";
		inline constexpr const char* Setting3DTransparentConfig = "engine.setting3d.transparentconfig";
		inline constexpr const char* Setting3DDDGIConfig = "engine.setting3d.ddgiconfig";

		inline constexpr const char* Setting3DGet = "engine.setting3d.get";
		inline constexpr const char* Setting3DState = "engine.setting3d.state";

		struct Desc
		{
			const char* name;
			const char* summary;
		};

		inline constexpr Desc Table[] =
		{
			{ TargetFps,       "value = 目标帧率，0 表示不限帧" },
			{ MasterVolume,    "value = 主音量 0-100" },
			{ ChannelVolume,   "channel，value = 0-100" },


			{ UiInputEnabled,  "value = 1 开启引擎 UI 输入，0 关闭（非零按开启处理）" },


			{ Setting3DBloomOn, "enabled = Bloom 开关" },
			{ Setting3DSSAOOn, "enabled = SSAO 开关" },
			{ Setting3DSSROn, "enabled = SSR 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DSSGIOn, "enabled = SSGI 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DRTROn, "enabled = RTR 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DDDGION, "enabled = DDGI 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DRTGION, "enabled = RTGI 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DVolumeLightOn, "enabled = 指数高度雾中的体积光开关（exponentialHeightFogParams.volumeFogOn）" },
			{ Setting3DGammaOn, "enabled = Gamma 校正开关" },
			{ Setting3DAntiAliasingMode, "value = 抗锯齿模式（0 = None 关闭，1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA）" },
			{ Setting3DDDGIProbeDrawOn, "enabled = DDGI 探针可视化开关（调试）" },
			{ Setting3DDrawTransparent, "enabled = 半透明物体绘制开关" },
			{ Setting3DSkyboxOn, "enabled = 天空盒开关" },
			{ Setting3DExponentialHeightFogOn, "enabled = 指数高度雾总开关（flags.exponentialHeightFogOn）" },
			{ Setting3DAtmosphereOn, "enabled = 大气散射开关" },
			{ Setting3DVolumetricCloudOn, "enabled = 体积云开关" },
			{ Setting3DAutoExposureOn, "enabled = 自动曝光开关" },
			{ Setting3DLocalExposureOn, "enabled = 局部曝光开关" },
			{ Setting3DCalculateOcclusionCulling, "enabled = 遮挡剔除计算开关" },
			{ Setting3DBloomConfig, "json = Bloom 参数对象（bloomParams，部分字段合并）" },
			{ Setting3DSSRConfig, "json = SSR 参数对象（ssrTraceParams，部分字段合并）" },
			{ Setting3DSSGIConfig, "json = SSGI 参数对象（ssgiTraceParams，部分字段合并）" },
			{ Setting3DRTRConfig, "json = RTR 参数对象（rayTraceReflectParams，部分字段合并）" },
			{ Setting3DRTGIConfig, "json = RTGI 参数对象（rayTraceGIParams，部分字段合并）" },
			{ Setting3DRayTraceGeneralConfig, "json = 光追通用参数对象（rayTraceGeneralParams，部分字段合并）" },
			{ Setting3DVolumeLightConfig, "json = 体积光参数子集，仅允许 volumeFogOn、VolumeLightScatterPathSampleCount" },
			{ Setting3DFogConfig, "json = 完整指数高度雾参数对象（exponentialHeightFogParams，部分字段合并）" },
			{ Setting3DAtmosphereConfig, "json = 大气散射参数对象（atmosphereParams，部分字段合并）" },
			{ Setting3DVolumetricCloudConfig, "json = 体积云参数对象（volumetricCloudParams，部分字段合并）" },
			{ Setting3DSSAOConfig, "json = SSAO 参数对象（ssaoParams，部分字段合并）" },
			{ Setting3DPostProcessConfig, "json = 后处理参数对象（postProcessParams，部分字段合并）" },
			{ Setting3DTransparentConfig, "json = 半透明参数对象（transparentParams，如 mode：0 排序 / 1 OIT）" },
			{ Setting3DDDGIConfig, "json = DDGI 参数对象（ddgiParams，部分字段合并）" },

			{ Setting3DGet, "返回 Setting3DState，json = 完整当前 Render3DOption" },
		};

		inline Message MakeTargetFps(int fps)
		{
			Message message;
			message.topic = TargetFps;
			message.Set("value", fps);
			return message;
		}

		inline Message MakeMasterVolume(int percent)
		{
			Message message;
			message.topic = MasterVolume;
			message.Set("value", percent);
			return message;
		}

		inline Message MakeChannelVolume(uint32_t channel, int percent)
		{
			Message message;
			message.topic = ChannelVolume;
			message.Set("channel", channel);
			message.Set("value", percent);
			return message;
		}

		inline Message MakeUiInputEnabled(bool enabled)
		{
			Message message;
			message.topic = UiInputEnabled;
			message.Set("value", enabled ? 1 : 0);
			return message;
		}

		inline Message MakeSetting3DFlag(const char* topic, bool enabled)
		{
			Message message;
			message.topic = topic;
			message.Set("enabled", enabled);
			return message;
		}

		inline Message MakeSetting3DBloomOn(bool enabled) { return MakeSetting3DFlag(Setting3DBloomOn, enabled); }
		inline Message MakeSetting3DSSAOOn(bool enabled) { return MakeSetting3DFlag(Setting3DSSAOOn, enabled); }
		inline Message MakeSetting3DSSROn(bool enabled) { return MakeSetting3DFlag(Setting3DSSROn, enabled); }
		inline Message MakeSetting3DSSGIOn(bool enabled) { return MakeSetting3DFlag(Setting3DSSGIOn, enabled); }
		inline Message MakeSetting3DRTROn(bool enabled) { return MakeSetting3DFlag(Setting3DRTROn, enabled); }
		inline Message MakeSetting3DDDGION(bool enabled) { return MakeSetting3DFlag(Setting3DDDGION, enabled); }
		inline Message MakeSetting3DRTGION(bool enabled) { return MakeSetting3DFlag(Setting3DRTGION, enabled); }
		inline Message MakeSetting3DVolumeLightOn(bool enabled) { return MakeSetting3DFlag(Setting3DVolumeLightOn, enabled); }
		inline Message MakeSetting3DGammaOn(bool enabled) { return MakeSetting3DFlag(Setting3DGammaOn, enabled); }

		inline Message MakeSetting3DAntiAliasingMode(int mode)
		{
			Message message;
			message.topic = Setting3DAntiAliasingMode;
			message.Set("value", mode);
			return message;
		}
		inline Message MakeSetting3DDDGIProbeDrawOn(bool enabled) { return MakeSetting3DFlag(Setting3DDDGIProbeDrawOn, enabled); }
		inline Message MakeSetting3DDrawTransparent(bool enabled) { return MakeSetting3DFlag(Setting3DDrawTransparent, enabled); }
		inline Message MakeSetting3DSkyboxOn(bool enabled) { return MakeSetting3DFlag(Setting3DSkyboxOn, enabled); }
		inline Message MakeSetting3DExponentialHeightFogOn(bool enabled) { return MakeSetting3DFlag(Setting3DExponentialHeightFogOn, enabled); }
		inline Message MakeSetting3DAtmosphereOn(bool enabled) { return MakeSetting3DFlag(Setting3DAtmosphereOn, enabled); }
		inline Message MakeSetting3DVolumetricCloudOn(bool enabled) { return MakeSetting3DFlag(Setting3DVolumetricCloudOn, enabled); }
		inline Message MakeSetting3DAutoExposureOn(bool enabled) { return MakeSetting3DFlag(Setting3DAutoExposureOn, enabled); }
		inline Message MakeSetting3DLocalExposureOn(bool enabled) { return MakeSetting3DFlag(Setting3DLocalExposureOn, enabled); }
		inline Message MakeSetting3DCalculateOcclusionCulling(bool enabled) { return MakeSetting3DFlag(Setting3DCalculateOcclusionCulling, enabled); }

		inline Message MakeSetting3DConfig(const char* topic, const std::string& json)
		{
			Message message;
			message.topic = topic;
			message.Set("json", json);
			return message;
		}

		inline Message MakeSetting3DBloomConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DBloomConfig, json); }
		inline Message MakeSetting3DSSRConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DSSRConfig, json); }
		inline Message MakeSetting3DSSGIConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DSSGIConfig, json); }
		inline Message MakeSetting3DRTRConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DRTRConfig, json); }
		inline Message MakeSetting3DRTGIConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DRTGIConfig, json); }
		inline Message MakeSetting3DRayTraceGeneralConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DRayTraceGeneralConfig, json); }
		inline Message MakeSetting3DVolumeLightConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DVolumeLightConfig, json); }
		inline Message MakeSetting3DFogConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DFogConfig, json); }
		inline Message MakeSetting3DAtmosphereConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DAtmosphereConfig, json); }
		inline Message MakeSetting3DVolumetricCloudConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DVolumetricCloudConfig, json); }
		inline Message MakeSetting3DSSAOConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DSSAOConfig, json); }
		inline Message MakeSetting3DPostProcessConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DPostProcessConfig, json); }
		inline Message MakeSetting3DTransparentConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DTransparentConfig, json); }
		inline Message MakeSetting3DDDGIConfig(const std::string& json) { return MakeSetting3DConfig(Setting3DDDGIConfig, json); }

		inline Message MakeSetting3DGet()
		{
			Message message;
			message.topic = Setting3DGet;
			return message;
		}

		inline Message MakeSetting3DState(const std::string& json)
		{
			Message message;
			message.topic = Setting3DState;
			message.Set("json", json);
			return message;
		}
	}

	// 引擎向消息总线广播的输入事件（不是命令，不进 EngineCommands::Table）。
	// 只广播通过宿主输入闸门进入引擎的按键状态变化；鼠标键也用 EngineKey 表示。
	namespace EngineEvents
	{
		inline constexpr const char* KeyState = "engine.input_key_state";
		inline constexpr const char* SceneLoaded = "engine.scene_loaded";
		inline constexpr const char* SceneTransitionFailed = "engine.scene_transition_failed";

		inline Message MakeKeyState(EngineKey key, bool down)
		{
			Message message;
			message.topic = KeyState;
			message.Set("key", static_cast<int64_t>(key));
			message.Set("down", down);
			return message;
		}

		inline Message MakeSceneLoaded(const std::string& scenePath, const std::string& sceneName)
		{
			Message message;
			message.topic = SceneLoaded;
			message.Set("scenePath", scenePath);
			message.Set("sceneName", sceneName);
			return message;
		}

		inline Message MakeSceneTransitionFailed(const std::string& scenePath, const std::string& error)
		{
			Message message;
			message.topic = SceneTransitionFailed;
			message.Set("scenePath", scenePath);
			message.Set("error", error);
			return message;
		}
	}
}
