#pragma once

#include "EngineExport.h"
#include "Input/EngineKey.h"
#include "Project/AssetMeta.h"
#include "UI/Message.h"

#include <memory>

class World;

namespace NComponentCodec
{
	using ModuleMessageHandler = void (*)(void* handlerOwner, const UI::Message& source,
		UI::Message& dest, World& world);

	struct HY_ENGINE_API ModuleHostServices
	{
		// serviceOwner 是引擎自己传回来的不透明句柄，调用服务回调时会用到
		void* serviceOwner = nullptr;

		// 消息服务由引擎托管，不向 DLL 暴露 MessageBus 对象。
		bool (*registerMessageHandler)(void* serviceOwner, const char* moduleId, const char* topic,
			void* handlerOwner, ModuleMessageHandler handler) = nullptr;
		bool (*postMessage)(void* serviceOwner, const UI::Message* source) = nullptr;
		bool (*sendMessage)(void* serviceOwner, const UI::Message* source, UI::Message* dest) = nullptr;

		bool Post(const UI::Message& source) const
		{
			return serviceOwner && postMessage && postMessage(serviceOwner, &source);
		}
		// 同步请求：跨线程入队按 FIFO 执行并取回 dest；
		// 同线程（派发上下文内）立即执行、可能插队；无活动上下文时返回 false。
		bool Send(const UI::Message& source, UI::Message& dest) const
		{
			return serviceOwner && sendMessage && sendMessage(serviceOwner, &source, &dest);
		}
		bool Send(const UI::Message& source) const
		{
			UI::Message ignored;
			return Send(source, ignored);
		}

		// 请求切换场景。uiPath 可为空；非空时由引擎在加载期间显示该转场 UI。
		void (*requestSceneChange)(void* serviceOwner, const char* sceneAsset, const char* uiPath) = nullptr;
		void (*requestQuit)(void* serviceOwner) = nullptr;
		void (*requestCursorCaptured)(void* serviceOwner, bool captured) = nullptr;
		void (*requestMouseInputEnabled)(void* serviceOwner, bool enabled) = nullptr;
		void (*requestKeyboardInputEnabled)(void* serviceOwner, bool enabled) = nullptr;
		void (*requestInputEnabled)(void* serviceOwner, bool enabled) = nullptr;		// 同时请求开/关鼠标与键盘输入

		void (*setWorldTimeScale)(void* serviceOwner, float scale) = nullptr;

		bool (*isKeyDown)(void* serviceOwner, EngineKey key) = nullptr;

		// 资产解析：模块按资源引用取回工程里已导入的资产，宿主/引擎负责实际加载。
		// assetRef ：GUID / 资源路径
		// assetType 指定期望的资产类型；返回类型用 shared_ptr<void> 传递（避免模块头文件依赖具体
		// 资产类型），调用方按 assetType 对应的类型（SkinnedModel / Skeleton / AnimationClip 等）转回去；
		// 解析失败、类型不符或宿主未接入时返回空。
		std::shared_ptr<void> (*resolveAsset)(void* serviceOwner, const char* assetRef, AssetType assetType) = nullptr;
	};
}
