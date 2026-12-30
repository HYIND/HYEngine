#include "RenderEngine/VulkanPresentBridge.h"

#include "Manager/GraphicsContextManager.h"
#include "RenderEngine/Renderer.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include "VulkanRenderEngine/VKContext.h"
#include "VulkanRenderEngine/VKWrapper/VKFence.h"
#include "VulkanRenderEngine/VKWrapper/VKCommandBuffer.h"

#include <dxgi1_5.h>

#pragma comment(lib, "dxgi.lib")

VulkanPresentBridge::VulkanPresentBridge()
{
}

VulkanPresentBridge::~VulkanPresentBridge()
{
	Shutdown();
}

bool VulkanPresentBridge::Initialize(Render::Renderer& renderer, std::string* error)
{
	if (_ready)
		return true;

	auto fail = [&](const char* message) {
		if (error) *error = message;
		return false;
		};

	if (!renderer.HasRenderer())
		return fail("渲染器还没创建");

	// 共用图形上下文必须在界面线程 WM_CREATE 里先建好（GraphicsContextManager::InitSharedGraphicsContext）
	if (!g_pD3DDevice || !g_pD3DContext || !g_pSwapChain)
		return fail("共用图形上下文还没创建（应在启动渲染线程前调用 GraphicsContextManager::InitSharedGraphicsContext()）");

	if (!VKCONTEXT || !VKCONTEXT->GetDevice())
		return fail("Vulkan 设备还没创建");

	// 交换链是否允许 tearing：按建链时带没带 ALLOW_TEARING 标志决定
	DXGI_SWAP_CHAIN_DESC desc{};
	if (SUCCEEDED(g_pSwapChain->GetDesc(&desc)))
		_allowTearing = (desc.Flags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) != 0;

	const uint32_t width = renderer.GetRenderTargetWidth();
	const uint32_t height = renderer.GetRenderTargetHeight();
	if (width == 0 || height == 0)
		return fail("渲染目标尺寸无效");

	_renderer = &renderer;

	// 窗口在桥初始化前被 resize 过的话，直接按当前渲染目标尺寸建槽
	if (_slots.size() != kSlotCount || _slotWidth != width || _slotHeight != height)
	{
		DestroySlots();
		if (!CreateSlots(width, height))
		{
			_renderer = nullptr;
			return fail("创建 D3D11/Vulkan 共享纹理失败");
		}
	}

	_ready = true;
	StartPresentThread();
	return true;
}

bool VulkanPresentBridge::ResizeSharedTexture(uint32_t width, uint32_t height)
{
	if (!g_pD3DDevice || width == 0 || height == 0)
		return false;

	if (_slots.size() == kSlotCount && _slotWidth == width && _slotHeight == height)
		return true;

	// 调用方（PausePresentScope）已经挡住了渲染线程；这里再把在途的 blit/拷贝收尾后重建。
	// 呈现线程本身不停止：Pause 期间队列为空，它只在条件变量上等新帧，不会碰 _slots。
	DestroySlots();
	if (!CreateSlots(width, height))
		return false;
	return true;
}

void VulkanPresentBridge::Shutdown()
{
	_ready = false;
	StopPresentThread();
	DestroySlots();
	_renderer = nullptr;
	_allowTearing = false;
}

void VulkanPresentBridge::PresentFrame()
{
	if (!_ready || !_renderer || !g_pSwapChain)
		return;

	_renderer->WaitImage([this](std::shared_ptr<Texture2D> tex, std::shared_ptr<RenderState> state) {
		if (!tex || tex->IsEmpty())
			return;

		// 1. 拿一个空闲槽（呈现线程处理完才 idle）
		uint32_t slotIndex = 0;
		{
			std::unique_lock<std::mutex> lock(_presentMutex);
			if (!AcquireSlot(lock, slotIndex))
				return;
		}

		// 2. 录 blit + 带 fence 异步提交，不等待本帧 blit
		PresentSlotData& slot = _slots[slotIndex];
		bool submitted = false;
		if (slot.texture && slot.texture->vulkanTexture && slot.fence && VKCONTEXT && VKCONTEXT->GetDevice())
		{
			if (slot.fence->Reset() == vk::Result::eSuccess)
			{
				auto cmd = VKCONTEXT->GetCommandBuffer();
				const bool blitOk = cmd && [&]() {
					// 同格式（R8G8B8A8）直接整帧拷贝，避免带格式转换的 Blit 慢路径；否则回退 Blit
					if (tex->GetFormat() == slot.texture->vulkanTexture->GetFormat())
						return Texture2D::CopyTextureAsync(cmd, tex, slot.texture->vulkanTexture);
					return Texture2D::BlitImageAsync(cmd, tex, slot.texture->vulkanTexture, vk::Filter::eNearest);
					}();

				if (blitOk)
				{
					if (VKCONTEXT->SubmitCommandImmediately(cmd, CmdSyncSeamphore{}, slot.fence) == vk::Result::eSuccess)
					{
						submitted = true;
						std::lock_guard<std::mutex> lock(_presentMutex);
						slot.cmd = std::move(cmd);
						slot.fenceSubmitted = true;
						_pendingSlots.push_back(slotIndex);
					}
				}
			}
		}

		if (!submitted)
		{
			std::lock_guard<std::mutex> lock(_presentMutex);
			slot.idle = true;
			_slotCV.notify_all();
			return;
		}

		_presentCV.notify_all();
		});
}

void VulkanPresentBridge::PresentLoop()
{
	for (;;)
	{
		uint32_t slotIndex = 0;
		{
			std::unique_lock<std::mutex> lock(_presentMutex);
			_presentCV.wait(lock, [this] { return _stopPresent || !_pendingSlots.empty(); });
			if (_stopPresent)
				break;
			slotIndex = _pendingSlots.front();
			_pendingSlots.pop_front();
			_presenting = true;
		}

		PresentSlot(slotIndex);

		{
			std::lock_guard<std::mutex> lock(_presentMutex);
			_presenting = false;
			// 呈现线程已经等过这套命令的 fence，此刻释放命令缓冲安全（走引擎的延迟销毁）
			_slots[slotIndex].cmd.reset();
			_slots[slotIndex].idle = true;
			_slotCV.notify_all();
			_presentCV.notify_all();
		}
	}

	{
		std::lock_guard<std::mutex> lock(_presentMutex);
		_presenting = false;
		_slotCV.notify_all();
		_presentCV.notify_all();
	}
}

bool VulkanPresentBridge::PresentSlot(uint32_t slotIndex)
{
	if (!g_pSwapChain || !g_pD3DContext)
		return false;
	if (slotIndex >= _slots.size())
		return false;

	PresentSlotData& slot = _slots[slotIndex];
	if (!slot.texture || !slot.texture->d3dTexture)
		return false;

	// 等 Vulkan blit 在 GPU 上完成（本线程阻塞，不挡渲染线程）
	if (slot.fence)
	{
		slot.fence->Wait();
		slot.fenceSubmitted = false;
	}

	ID3D11Texture2D* backBuffer = nullptr;
	if (FAILED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))))
		return false;

	// 共享纹理带 D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX（NTHANDLE 必须组合 KEYEDMUTEX/SHARED），
	// D3D 侧访问前必须 AcquireSync，否则 CopyResource 会被运行时丢弃（黑屏、OSD 残影叠加）。
	// Vulkan 侧不走 keyed mutex，锁始终空闲，AcquireSync(0, 0) 立即成功。
	IDXGIKeyedMutex* mutex = nullptr;
	const bool hasMutex = SUCCEEDED(slot.texture->d3dTexture->QueryInterface(IID_PPV_ARGS(&mutex))) && mutex;
	if (hasMutex && FAILED(mutex->AcquireSync(0, 0)))
	{
		mutex->Release();
		backBuffer->Release();
		return false;
	}

	g_pD3DContext->CopyResource(backBuffer, slot.texture->d3dTexture);
	if (slot.copyDoneQuery)
		g_pD3DContext->End(slot.copyDoneQuery);
	backBuffer->Release();

	if (hasMutex)
	{
		mutex->ReleaseSync(0);
		mutex->Release();
	}

	g_pSwapChain->Present(0, _allowTearing ? DXGI_PRESENT_ALLOW_TEARING : 0);

	// 等 D3D 拷贝真正完成才归还槽，否则下一轮 Vulkan 写同一张共享纹理会和这次读取重叠
	WaitD3DCopyDone(slot);
	return true;
}

void VulkanPresentBridge::WaitD3DCopyDone(PresentSlotData& slot)
{
	if (!slot.copyDoneQuery || !g_pD3DContext)
		return;
	while (g_pD3DContext->GetData(slot.copyDoneQuery, nullptr, 0, 0) == S_FALSE)
		std::this_thread::yield();
}

bool VulkanPresentBridge::AcquireSlot(std::unique_lock<std::mutex>& lock, uint32_t& outIndex)
{
	while (!_stopPresent && _ready)
	{
		if (_slots.size() == kSlotCount)
		{
			const uint32_t index = _nextSlot;
			if (_slots[index].idle)
			{
				_slots[index].idle = false;
				_nextSlot = (index + 1) % kSlotCount;
				outIndex = index;
				return true;
			}
		}
		_slotCV.wait(lock);
	}
	return false;
}

bool VulkanPresentBridge::CreateSlots(uint32_t width, uint32_t height)
{
	if (!g_pD3DDevice || width == 0 || height == 0)
		return false;

	auto device = VKCONTEXT ? VKCONTEXT->GetDevice() : nullptr;
	if (!device)
		return false;

	std::vector<PresentSlotData> created(kSlotCount);
	auto cleanup = [](std::vector<PresentSlotData>& slots) {
		for (auto& slot : slots)
		{
			if (slot.copyDoneQuery)
			{
				slot.copyDoneQuery->Release();
				slot.copyDoneQuery = nullptr;
			}
			if (slot.texture)
			{
				ReleaseSharedTexture(slot.texture.get());
				slot.texture.reset();
			}
			slot.cmd.reset();
			slot.fence.reset();
		}
		slots.clear();
		};

	// 共享纹理格式跟随交换链：交换链是 R8G8B8A8_UNORM 时和引擎最终画面同格式，blit 可用 CopyImage 走 DMA 拷贝；
	// 回退到 B8G8R8A8_UNORM 时走带格式转换的 Blit。
	DXGI_FORMAT sharedFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
	DXGI_SWAP_CHAIN_DESC swapDesc{};
	if (SUCCEEDED(g_pSwapChain->GetDesc(&swapDesc)))
		sharedFormat = swapDesc.BufferDesc.Format;

	for (auto& slot : created)
	{
		slot.texture = CreateSharedTexture(g_pD3DDevice, width, height, sharedFormat);
		if (!slot.texture)
		{
			cleanup(created);
			return false;
		}

		D3D11_QUERY_DESC queryDesc{};
		queryDesc.Query = D3D11_QUERY_EVENT;
		if (FAILED(g_pD3DDevice->CreateQuery(&queryDesc, &slot.copyDoneQuery)))
		{
			cleanup(created);
			return false;
		}

		slot.fence = std::make_shared<VKWrapper::VKFence>(device.get());
		if (!slot.fence || !slot.fence->GetHandle())
		{
			cleanup(created);
			return false;
		}

		slot.fenceSubmitted = false;
		slot.idle = true;
	}

	{
		std::lock_guard<std::mutex> lock(_presentMutex);
		_slots = std::move(created);
		_slotWidth = width;
		_slotHeight = height;
		_nextSlot = 0;
		_pendingSlots.clear();
	}
	return true;
}

void VulkanPresentBridge::DestroySlots()
{
	for (auto& slot : _slots)
	{
		if (slot.fence && slot.fenceSubmitted)
			slot.fence->Wait();
		slot.fenceSubmitted = false;
		slot.cmd.reset();
		if (slot.copyDoneQuery)
		{
			WaitD3DCopyDone(slot);
			slot.copyDoneQuery->Release();
			slot.copyDoneQuery = nullptr;
		}
		if (slot.texture)
		{
			ReleaseSharedTexture(slot.texture.get());
			slot.texture.reset();
		}
		slot.fence.reset();
		slot.idle = true;
	}

	_slots.clear();
	{
		std::lock_guard<std::mutex> lock(_presentMutex);
		_pendingSlots.clear();
		_nextSlot = 0;
	}
	_slotWidth = 0;
	_slotHeight = 0;
}

void VulkanPresentBridge::StartPresentThread()
{
	{
		std::lock_guard<std::mutex> lock(_presentMutex);
		_stopPresent = false;
	}
	if (!_presentThread.joinable())
		_presentThread = std::thread(&VulkanPresentBridge::PresentLoop, this);
}

void VulkanPresentBridge::StopPresentThread()
{
	{
		std::lock_guard<std::mutex> lock(_presentMutex);
		_stopPresent = true;
	}
	_presentCV.notify_all();
	_slotCV.notify_all();
	if (_presentThread.joinable())
		_presentThread.join();
}

void VulkanPresentBridge::PausePresent()
{
	std::unique_lock<std::mutex> lock(_presentMutex);
	_presentCV.wait(lock, [this] {
		return !_presentThread.joinable() || _stopPresent || (_pendingSlots.empty() && !_presenting);
		});
}

void VulkanPresentBridge::ResumePresent()
{
	std::lock_guard<std::mutex> lock(_presentMutex);
	_presentCV.notify_all();
}

std::shared_ptr<SharedTexture> VulkanPresentBridge::GetSharedTexture() const
{
	return _slots.empty() ? nullptr : _slots[0].texture;
}
