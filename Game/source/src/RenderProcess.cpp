#include "RenderProcess.h"
#include "GeneralManager/RenderManager.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include "GameEngine.h"

std::thread::id render_thread_id;

namespace
{
	std::atomic<bool> s_pausePresent{ false };
	std::mutex s_presentGate;
}

PausePresentScope::PausePresentScope()
{
	s_pausePresent.store(true, std::memory_order_release);
	_lock = std::unique_lock<std::mutex>(s_presentGate);

	// 还要等桥的呈现线程把已入队的帧全部呈现完，否则 ResizeBuffers 会碰到还在用的后台缓冲
	if (auto bridge = RenderManager::Instance()->getVulkanBridge())
		bridge->PausePresent();
}

PausePresentScope::~PausePresentScope()
{
	if (auto bridge = RenderManager::Instance()->getVulkanBridge())
		bridge->ResumePresent();
	s_pausePresent.store(false, std::memory_order_release);
}

class InitRenderManager
{
public:
	void Init(Task<void>* task)
	{
		StartInit = true;
		this->task = task;
	}
	bool isInitDone()
	{
		if (InitDone)
			return true;

		if (!StartInit)
			return false;

		if (task->is_done())
		{
			InitDone = true;
			return true;
		}
		return false;
	}
	void waitDone()
	{
		if (InitDone)
			return;
		while (!task)
			std::this_thread::sleep_for(std::chrono::milliseconds(5));

		task->sync_wait();
		InitDone = true;
		return;
	}
private:
	Task<void>* task = nullptr;
	bool StartInit = false;
	bool InitDone = false;
};

InitRenderManager InitManager;

class FPSPrinter
{
public:
	void PushFrame(uint32_t micro_delta)
	{
		fpsAccumulator++;
		timeMicroAccumulator += micro_delta;
	}
	bool IsTimeAccumulatorTo(uint32_t toMicroTime)
	{
		return timeMicroAccumulator >= toMicroTime;
	}
	void ClearAndPrint()
	{
		if (fpsAccumulator == 0 || timeMicroAccumulator == 0)
			return;

		float avgCost = float(timeMicroAccumulator) / float(fpsAccumulator) / 1000.f;
		float Fps = 1000.f / avgCost;
		std::cout << std::format("Fps = {} , avg frame cost {} ms\n", Fps, avgCost);

		fpsAccumulator = 0;
		timeMicroAccumulator = 0;
	}

private:
	uint32_t fpsAccumulator = 0;
	uint32_t timeMicroAccumulator = 0;
};

void RenderLoop(bool* shouldStopRenderThread)
{
	render_thread_id = std::this_thread::get_id();

	auto bridge = RenderManager::Instance()->getVulkanBridge();
	auto* renderer = GameEngine::Instance().Runtime().GetRenderer();
	if (bridge && renderer)
	{
		std::string error;
		if (!bridge->Initialize(*renderer, &error))
			std::cerr << std::format("[ Present ] 出图初始化失败：{}\n", error);
	}

	InitManager.Init(new Task<void>(CoroTask::Run([]()->void {})));

	FPSPrinter fpsprinter;

	while (!shouldStopRenderThread || !(*shouldStopRenderThread))
	{
		auto start = Tool::GetTimestampMircoseconds();

		if (s_pausePresent.load(std::memory_order_acquire))
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			continue;
		}
		{
			std::lock_guard<std::mutex> lock(s_presentGate);
			if (!s_pausePresent.load(std::memory_order_acquire) && renderer && bridge)
				bridge->PresentFrame();
		}

		fpsprinter.PushFrame(Tool::GetTimestampMircoseconds() - start);
		if (fpsprinter.IsTimeAccumulatorTo(500000))
			fpsprinter.ClearAndPrint();
	}

}

bool IsRenderThread()
{
	return std::this_thread::get_id() == render_thread_id;
}

void WaitForInitScene3D()
{
	InitManager.waitDone();
}

bool IsInitScene3D()
{
	return InitManager.isInitDone();
}
