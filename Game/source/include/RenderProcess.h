#pragma once

#include <mutex>

void RenderLoop(bool* shouldStopRenderThread);

bool IsRenderThread();

void WaitForInitScene3D();
bool IsInitScene3D();

// 暂停出图桥的 PresentFrame 并等待当前帧离开，供宿主安全重建交换链/共享纹理/渲染目标。
// 析构时先解除暂停再放开锁；只应在 UI 线程（窗口消息处理）里使用。
class PausePresentScope
{
public:
	PausePresentScope();
	~PausePresentScope();

	PausePresentScope(const PausePresentScope&) = delete;
	PausePresentScope& operator=(const PausePresentScope&) = delete;

private:
	std::unique_lock<std::mutex> _lock;
};