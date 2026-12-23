#pragma once

#include "EngineExport.h"
#include "Input/EngineKey.h"
#include "UI/MessageBus.h"

namespace NComponentCodec
{
	struct HY_ENGINE_API ModuleHostServices
	{
		// UI 事件总线
		// 为空表示宿主没有开 UI 服务，模块应该静默跳过注册
		UI::MessageBus* messageBus = nullptr;

		// serviceOwner 是引擎自己传回来的不透明句柄，调用服务回调时会用到
		void* serviceOwner = nullptr;

		void (*requestSceneChange)(void* serviceOwner, const char* sceneAsset) = nullptr;
		void (*requestQuit)(void* serviceOwner) = nullptr;
		void (*requestCursorCaptured)(void* serviceOwner, bool captured) = nullptr;
		void (*requestMouseInputEnabled)(void* serviceOwner, bool enabled) = nullptr;
		void (*requestKeyboardInputEnabled)(void* serviceOwner, bool enabled) = nullptr;
		void (*requestInputEnabled)(void* serviceOwner, bool enabled) = nullptr;		// 同时请求开/关鼠标与键盘输入

		void (*setWorldTimeScale)(void* serviceOwner, float scale) = nullptr;

		bool (*isKeyDown)(void* serviceOwner, EngineKey key) = nullptr;
	};
}
