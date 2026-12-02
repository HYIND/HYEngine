#pragma once

#include "CommonData/AssetGUIDDef.h"
#include "Render/Components/ParticleEmitter.h"

// 粒子发射器资产编辑器的实时预览：在一个独立的 World 里挂一个真正的 ParticleSystem 做 CPU 模拟
// （和游戏里跑的是同一份代码，Generator/Updater 的效果所见即所得），每帧把模拟结果交给
// VulkanRenderEngine::EffectPass::RenderPreview 用 GPU 画一帧，复用游戏内的粒子着色器/管线，
// 并且和材质预览一样支持可选的 HDRI 背景、Bloom 后处理，以及可调的发射器朝向（Transform 旋转）。
//   - 只在编辑器主线程（ImGui 线程）调用。
//   - 画的是当前编辑中的参数（不是磁盘上资产原来保存的那份），所以改参数马上能在预览里看到。
//   - 不支持 Custom 网格粒子的真实模型预览（EffectPass::RenderPreview 的限制，退化成内置球）。
namespace ParticleEmitterPreview
{
	// 在当前光标处画 side×side 的预览方格，下面带播放/暂停/重启、摄像机复位、朝向、HDRI、Bloom 的工具区。
	// params 每帧都会被同步到预览用的发射器上。
	void Draw(const EmitterParams& params, float side);

	// 关掉粒子发射器编辑器窗口时调用：世界清空、停止模拟、释放上一次的输出贴图。
	// 下次 Draw 会重新开始（包括 warmup 重新走一遍）。
	void Reset();

	// 编辑器退出时调用（和 MaterialPreview::Shutdown 一样的时机，GPU 空闲、ImGui 后端关闭之前）。
	void Shutdown();
}
