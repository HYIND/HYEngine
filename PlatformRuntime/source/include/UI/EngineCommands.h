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
	}

	// 引擎向消息总线广播的输入事件（不是命令，不进 EngineCommands::Table）。
	// 只广播通过宿主输入闸门进入引擎的按键状态变化；鼠标键也用 EngineKey 表示。
	namespace EngineEvents
	{
		inline constexpr const char* KeyState = "engine.input_key_state";

		inline Message MakeKeyState(EngineKey key, bool down)
		{
			Message message;
			message.topic = KeyState;
			message.Set("key", static_cast<int64_t>(key));
			message.Set("down", down);
			return message;
		}
	}
}
