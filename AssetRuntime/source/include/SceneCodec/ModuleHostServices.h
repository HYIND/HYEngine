#pragma once

#include "EngineExport.h"
#include "UI/MessageBus.h"

namespace NComponentCodec
{
	struct HY_ENGINE_API ModuleHostServices
	{
		// UI 事件总线
		// 为空表示宿主没有开 UI 服务，模块应该静默跳过注册
		UI::MessageBus* messageBus = nullptr;

		// serviceOwner 是引擎自己传回来的不透明句柄，调用request会用到
		void* serviceOwner = nullptr;
		void (*requestSceneChange)(void* serviceOwner, const char* sceneAsset) = nullptr;
		void (*requestQuit)(void* serviceOwner) = nullptr;

		// 世界时间缩放（1 = 正常运行，0 = 冻结玩法逻辑但场景线程/UI 仍可响应）
		void (*setWorldTimeScale)(void* serviceOwner, float scale) = nullptr;
		// 鼠标光标是否由玩法锁定（游戏内隐藏并居中捕获；菜单/暂停时释放）
		void (*setCursorCaptured)(void* serviceOwner, bool captured) = nullptr;
	};
}
