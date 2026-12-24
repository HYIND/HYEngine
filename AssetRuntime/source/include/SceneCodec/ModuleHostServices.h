#pragma once

#include "EngineExport.h"
#include "Input/EngineKey.h"
#include "Project/AssetMeta.h"
#include "UI/MessageBus.h"

#include <memory>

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

		// 资产解析：模块按资源引用取回工程里已导入的资产，宿主/引擎负责实际加载。
		// assetRef 两种写法都支持（与场景资源解析一致）：先当 GUID 查，查不到再当工程内资源路径查
		// （与 .project 里 assetmetas 的 "path" 一致，例如 "Asset\\Weapon\\SkinnedModel_1_DemoRifle.fbx.meta"）。
		// assetType 指定期望的资产类型；返回类型用 shared_ptr<void> 传递（避免模块头文件依赖具体
		// 资产类型），调用方按 assetType 对应的类型（SkinnedModel / Skeleton / AnimationClip 等）转回去；
		// 解析失败、类型不符或宿主未接入时返回空。
		std::shared_ptr<void> (*resolveAsset)(void* serviceOwner, const char* assetRef, AssetType assetType) = nullptr;
	};
}
