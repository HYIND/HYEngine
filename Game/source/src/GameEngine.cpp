#include "stdafx.h"
#include "GameEngine.h"

#include "EngineRuntime.h"
#include "Helper/AudioTool.h"
#include "RenderEngine/Renderer.h"

GameEngine& GameEngine::Instance()
{
	static GameEngine instance;
	return instance;
}

bool GameEngine::Initialize(std::string* error)
{
	if (m_runtime)
		return true;

	auto runtime = std::make_unique<EngineRuntime>();

	EngineRuntimeConfig config;
	config.hostType = EngineHostType::Game;
	config.modules = { EngineRuntimeModule::Input, EngineRuntimeModule::Audio ,EngineRuntimeModule::Render };

	if (!runtime->Initialize(config))
	{
		if (error)
			*error = "EngineRuntime::Initialize 失败";
		return false;
	}

	m_runtime = std::move(runtime);
	return true;
}

void GameEngine::Shutdown()
{
	if (!m_runtime)
		return;

	m_runtime->Shutdown();
	// 设备和实例是引擎建的：引擎停了以后由引擎销毁（共享纹理等宿主的 Vulkan 对象要在调用前释放）
	m_runtime->DestroyRenderContext();
	m_runtime.reset();
}

EngineRuntime& GameEngine::Runtime()
{
	return *m_runtime;
}

std::shared_ptr<AudioDevice> GameEngine::Audio() const
{
	return m_runtime ? m_runtime->GetAudioDevice() : nullptr;
}

std::shared_ptr<EngineInputContext> GameEngine::Input() const
{
	return m_runtime ? m_runtime->GetInputContext() : nullptr;
}

bool GameEngine::CreateRenderer(uint32_t width, uint32_t height, std::string* error)
{
	if (!m_runtime)
	{
		if (error)
			*error = "引擎尚未初始化";
		return false;
	}

	EngineRenderContextDesc desc;
	desc.instanceExtensions = { "VK_KHR_surface", "VK_KHR_win32_surface" };
	desc.width = width;
	desc.height = height;
	if (!m_runtime->CreateRenderContext(desc, error))
		return false;

	auto* renderer = m_runtime->GetRenderer();
	if (!renderer)
	{
		if (error)
			*error = "渲染服务不可用";
		return false;
	}

	if (!renderer->HasRenderer())
	{
		if (error)
			*error = "3D 渲染后端不可用";
		return false;
	}

	// 先启动帧流水线，再启动帧循环
	renderer->Start();
	return true;
}

void GameEngine::SetTargetFps(uint32_t fps)
{
	if (!m_runtime)
		return;

	auto* renderer = m_runtime->GetRenderer();
	if (!renderer)
		return;

	renderer->SetTargetFps(fps);
}

uint32_t GameEngine::GetTargetFps() const
{
	if (!m_runtime)
		return 0;

	auto* renderer = m_runtime->GetRenderer();
	if (!renderer)
		return 0;

	return renderer->GetTargetFps();
}

void GameEngine::StartSceneThread(float logicDeltaMilliseconds, float fixedDeltaMilliseconds)
{
	if (m_runtime)
		m_runtime->StartSceneThread(logicDeltaMilliseconds, fixedDeltaMilliseconds);
}

void GameEngine::StopSceneThread()
{
	if (m_runtime)
		m_runtime->StopSceneThread();
}

void GameEngine::CloseScene()
{
	if (m_runtime)
		m_runtime->CloseScene();
}
