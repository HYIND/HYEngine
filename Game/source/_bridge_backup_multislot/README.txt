多槽异步呈现桥版本恢复说明（备用补丁）
====================================================================

本目录保存「3 槽共享纹理 + 独立呈现线程 + 异步 blit + 每槽 VKFence / D3D11 event query」版本的桥源码
（不含临时计时统计）。要恢复多帧飞行版本时：

1. 用本目录 VulkanPresentBridge.h / VulkanPresentBridge.cpp 覆盖：
   - Game/source/include/RenderEngine/VulkanPresentBridge.h
   - Game/source/src/RenderEngine/VulkanPresentBridge.cpp

2. 在 Game/source/src/RenderProcess.cpp 的 PausePresentScope 中恢复暂停/恢复调用：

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

3. 可选（当时一并做的交换链调整），在 Game/source/src/GraphicsContextManager.cpp：

   scDesc.BufferCount = 3;	// 三缓冲，减少 Present 反压
   scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

4. 引擎侧 SharedTexture.cpp 无需改回：共享纹理仍需带
   D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX，
   多槽版在 PresentSlot 内用 AcquireSync(0,0)/ReleaseSync(0) 包裹 CopyResource。

5. 当前保留的 R8G8B8A8 交换链 + 同格式 CopyTextureAsync(vkCmdCopyImage) 优化在多槽版里同样保留
   （本备份源码的 PresentFrame 已包含该判断）。
