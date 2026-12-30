#pragma once

#include "VulkanRenderEngine/SharedTexture.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace VKWrapper { class VKFence; class VKCommandBuffer; }
namespace Render { class Renderer; }

// Game 专用的输出桥：引擎在 Vulkan 里离屏渲染（3D -> 2D 层 -> UI 都已经合成好），
// 这里把那张图搬进 D3D11 交换链的后台缓冲并 Present。
// D3D11 设备、立即上下文和交换链是 Game 共用的图形上下文（Manager/GraphicsContextManager.h），
// 在界面线程 WM_CREATE 里建好；桥只是使用方，不负责创建和释放。
//
// 多帧飞行：桥内部维护 kSlotCount 张共享纹理组成的槽环 + 一条独立的呈现线程。
// 渲染线程只做「取帧 -> 录 blit -> 带 fence 提交 -> 入队」，不再等 GPU、不碰 D3D 拷贝/Present；
// 呈现线程负责「等 Vulkan fence -> CopyResource -> 记 D3D query -> Present -> 等拷贝完成 -> 归还槽」。
class VulkanPresentBridge
{
public:
	static constexpr uint32_t kSlotCount = 3;

	VulkanPresentBridge();
	~VulkanPresentBridge();

	VulkanPresentBridge(const VulkanPresentBridge&) = delete;
	VulkanPresentBridge& operator=(const VulkanPresentBridge&) = delete;

	// 检查共用上下文可用，创建共享纹理槽和呈现线程（渲染线程里调用）
	bool Initialize(Render::Renderer& renderer, std::string* error = nullptr);
	void Shutdown();

	// 显示分辨率变化时按新尺寸重建共享纹理；调用前必须持有 PausePresentScope（本函数内部还会等呈现线程空闲）
	bool ResizeSharedTexture(uint32_t width, uint32_t height);

	// 等引擎产出一帧 -> 异步 blit 到空闲槽 -> 交给呈现线程（不等待本帧呈现）
	void PresentFrame();

	// 暂停/恢复呈现：Pause 会等已提交的帧全部呈现完，并保证之后没有呈现线程在碰交换链/共享纹理。
	// 渲染线程在调用 Pause 之前必须先被挡住（PausePresentScope 已做）。
	void PausePresent();
	void ResumePresent();

	bool IsReady() const { return _ready; }
	std::shared_ptr<SharedTexture> GetSharedTexture() const;

private:
	struct PresentSlotData
	{
		std::shared_ptr<SharedTexture> texture;
		std::shared_ptr<VKWrapper::VKCommandBuffer> cmd;	// 在途 blit 命令缓冲，等 fence 完成后再释放
		std::shared_ptr<VKWrapper::VKFence> fence;			// blit 完成（Vulkan 侧）
		ID3D11Query* copyDoneQuery = nullptr;				// CopyResource 完成（D3D 侧）
		bool fenceSubmitted = false;
		bool idle = true;
	};

	void PresentLoop();
	bool PresentSlot(uint32_t slotIndex);
	void WaitD3DCopyDone(PresentSlotData& slot);

	bool CreateSlots(uint32_t width, uint32_t height);
	void DestroySlots();
	void StartPresentThread();
	void StopPresentThread();

	// 调用时必须持有 _presentMutex；等到有空闲槽或停止（返回 false）
	bool AcquireSlot(std::unique_lock<std::mutex>& lock, uint32_t& outIndex);

private:
	Render::Renderer* _renderer = nullptr;
	bool _allowTearing = false;	// 取自共用交换链建链时的标志

	std::vector<PresentSlotData> _slots;
	uint32_t _slotWidth = 0;
	uint32_t _slotHeight = 0;
	uint32_t _nextSlot = 0;

	std::thread _presentThread;
	std::mutex _presentMutex;
	std::condition_variable _presentCV;	// 渲染线程 -> 呈现线程：有帧待呈现；停止
	std::condition_variable _slotCV;	// 呈现线程 -> 渲染线程：槽已空闲
	std::deque<uint32_t> _pendingSlots;
	bool _presenting = false;
	bool _stopPresent = false;

	bool _ready = false;
};
