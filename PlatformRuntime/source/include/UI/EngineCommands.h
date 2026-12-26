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
		inline constexpr const char* Setting3DSSROn = "engine.setting3d.ssron";
		inline constexpr const char* Setting3DSSGIOn = "engine.setting3d.ssgion";
		inline constexpr const char* Setting3DRTROn = "engine.setting3d.rtron";
		inline constexpr const char* Setting3DDDGION = "engine.setting3d.ddgion";
		inline constexpr const char* Setting3DRTGION = "engine.setting3d.rtgion";
		inline constexpr const char* Setting3DVolumeLightOn = "engine.setting3d.volumelighton";
		inline constexpr const char* Setting3DBloomConfig = "engine.setting3d.bloomconfig";
		inline constexpr const char* Setting3DSSRConfig = "engine.setting3d.ssrconfig";
		inline constexpr const char* Setting3DSSGIConfig = "engine.setting3d.ssgiconfig";
		inline constexpr const char* Setting3DRTRConfig = "engine.setting3d.rtrconfig";
		inline constexpr const char* Setting3DRTGIConfig = "engine.setting3d.rtgiconfig";
		inline constexpr const char* Setting3DRayTraceGeneralConfig = "engine.setting3d.raytracegeneralconfig";
		inline constexpr const char* Setting3DVolumeLightConfig = "engine.setting3d.volumelightconfig";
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
			{ Setting3DSSROn, "enabled = SSR 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DSSGIOn, "enabled = SSGI 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DRTROn, "enabled = RTR 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DDDGION, "enabled = DDGI 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DRTGION, "enabled = RTGI 开关（引擎不做互斥，直接赋值）" },
			{ Setting3DVolumeLightOn, "enabled = 指数高度雾中的体积光开关" },
			{ Setting3DBloomConfig, "json = Bloom 参数对象" },
			{ Setting3DSSRConfig, "json = SSR 参数对象" },
			{ Setting3DSSGIConfig, "json = SSGI 参数对象" },
			{ Setting3DRTRConfig, "json = RTR 参数对象" },
			{ Setting3DRTGIConfig, "json = RTGI 参数对象" },
			{ Setting3DRayTraceGeneralConfig, "json = 光追通用参数对象" },
			{ Setting3DVolumeLightConfig, "json = 体积光参数对象" },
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
		inline Message MakeSetting3DSSROn(bool enabled) { return MakeSetting3DFlag(Setting3DSSROn, enabled); }
		inline Message MakeSetting3DSSGIOn(bool enabled) { return MakeSetting3DFlag(Setting3DSSGIOn, enabled); }
		inline Message MakeSetting3DRTROn(bool enabled) { return MakeSetting3DFlag(Setting3DRTROn, enabled); }
		inline Message MakeSetting3DDDGION(bool enabled) { return MakeSetting3DFlag(Setting3DDDGION, enabled); }
		inline Message MakeSetting3DRTGION(bool enabled) { return MakeSetting3DFlag(Setting3DRTGION, enabled); }
		inline Message MakeSetting3DVolumeLightOn(bool enabled) { return MakeSetting3DFlag(Setting3DVolumeLightOn, enabled); }

		inline Message MakeSetting3DConfig(const char* topic, const std::string& json)
		{
			Message message;
			message.topic = topic;
			message.Set("json", json);
			return message;
		}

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
	}
}
