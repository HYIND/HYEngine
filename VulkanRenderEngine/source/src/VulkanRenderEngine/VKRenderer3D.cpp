#include "vkstdafx.h"
#include "VulkanRenderEngine/VKRenderer3D.h"

#include "VulkanRenderEngine/Base/GraphicsPipeline.h"
#include "VulkanRenderEngine/Base/Light.h"
#include "VulkanRenderEngine/Base/AtlasMap.h"

#include "VulkanRenderEngine/RenderPass/GeometryPass.h"
#include "VulkanRenderEngine/RenderPass/LightShadowDepthPass.h"
#include "VulkanRenderEngine/General/AreaLightTextureManager.h"
#include "VulkanRenderEngine/General/IndirectLightingPolicy.h"
#include "VulkanRenderEngine/RenderPass/LightingPass.h"
#include "VulkanRenderEngine/RenderPass/LightDrawPass.h"
#include "VulkanRenderEngine/RenderPass/SSRPass.h"
#include "VulkanRenderEngine/RenderPass/SkyBoxPass.h"
#include "VulkanRenderEngine/RenderPass/SSAOPass.h"
#include "VulkanRenderEngine/RenderPass/EffectPass.h"
#include "VulkanRenderEngine/Base/Effect.h"
#include "VulkanRenderEngine/Base/EffectFrameData.h"
#include "VulkanRenderEngine/RenderPass/TransparentPass.h"
#include "VulkanRenderEngine/RenderPass/RayTraceGeneralPass.h"
#include "VulkanRenderEngine/RenderPass/RayTraceReflectPass.h"
#include "VulkanRenderEngine/RenderPass/RayTraceGIPass.h"
#include "VulkanRenderEngine/RenderPass/AutoExposurePass.h"
#include "VulkanRenderEngine/RenderPass/SSGIPass.h"
#include "VulkanRenderEngine/RenderPass/HZBPass.h"
#include "VulkanRenderEngine/RenderPass/PreCalculatePass.h"
#include "VulkanRenderEngine/RenderPass/AtmospherePreCalculatePass.h"
#include "VulkanRenderEngine/RenderPass/CloudPreCalculatePass.h"
#include "VulkanRenderEngine/RenderPass/SkyIBLDiffusePreCalculatePass.h"
#include "VulkanRenderEngine/RenderPass/IBLPreCalculatePass.h"
#include "VulkanRenderEngine/RenderPass/VolumeCalculatePass.h"
#include "VulkanRenderEngine/General/TAAFilter.h"

#include "VulkanRenderEngine/RenderPass/RTCoreRayTraceGeneralPass.h"
#include "VulkanRenderEngine/RenderPass/RTCoreRayTraceGIPass.h"
#include "VulkanRenderEngine/RenderPass/RTCoreRayTraceReflectPass.h"
#include "VulkanRenderEngine/RenderPass/DDGIProbeUpdatePass.h"
#include "VulkanRenderEngine/RenderPass/DDGIBlendPass.h"
#include "VulkanRenderEngine/RenderPass/DDGIApplyPass.h"
#include "VulkanRenderEngine/RenderPass/DDGIProbeDrawPass.h"
#include "VulkanRenderEngine/RenderPass/EditorPickPass.h"
#include "VulkanRenderEngine/RenderPass/EditorSelectionMaskPass.h"
#include "VulkanRenderEngine/General/EditorViewport.h"
#include "VulkanRenderEngine/General/DDGIDef.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

const std::string Ext_RenderTargetColorBuffer_Name = "renderTargetColorBuffer";
// TAA 用的当前帧 G-Buffer 外部导出（由 gBufferHistoryCopyNode 拷出）
const std::string Ext_TAAGPosition_Name = "taaGPosition";
const std::string Ext_TAAGDepthStencil_Name = "taaGDepthStencil";
const std::string Ext_TAAGMotionVector_Name = "taaGMotionVector";
// 编辑器选中遮罩（RenderTargetData::editorSelectionMask，每个在途帧一张）
const std::string Ext_EditorSelectionMask_Name = "editorSelectionMask";

// ---------------------------------------------------------------------------------------------------
// Pass 并行构造
// Pass 的构造函数里主要是 shader 编译（shaderc）和管线创建，彼此独立，可以并发：
//   * SPIR-V 内存缓存、队列提交、描述符池分配、RenderGraph 资源管理都有锁；
//   * 命令池是 thread_local 的（VKThreadContext），每个工作线程各用各的；
//   * 构造期间的纹理上传（SSAO 噪声图等）都是提交并等待完成的，线程池销毁、工作线程退出时
//     各自的命令池随之释放，不会有还在 GPU 上执行的命令。
// 有顺序依赖的（DDGI 图集布局）和 Pass 之间的连接（SetGeneralBuffer / SetSharedState）仍在调用线程上做。
// 不用流水线的帧线程池：它在 Run() 里才启动，Resize 时也会被 Stop()。
// ---------------------------------------------------------------------------------------------------
namespace
{
	template <typename T>
	using PassTask = std::shared_ptr<ThreadPool::SubmitHandle<std::unique_ptr<T>>>;

	class PassConstructPool
	{
	public:
		PassConstructPool()
			: _pool(std::max(1u, std::thread::hardware_concurrency()))
		{
			_pool.start();
		}
		~PassConstructPool()
		{
			if (_pool.running())
				_pool.stop();
		}
		PassConstructPool(const PassConstructPool&) = delete;
		PassConstructPool& operator=(const PassConstructPool&) = delete;

		// 任务只能按值捕获：get() 抛异常时调用方会提前离开作用域
		template <typename F>
		auto Submit(F&& f) { return _pool.submit(std::forward<F>(f)); }

	private:
		ThreadPool _pool;
	};

	int64_t ElapsedMs(std::chrono::steady_clock::time_point start)
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	}

	void ClearColorTexture(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, const std::shared_ptr<Texture2D>& texture, const vk::ClearColorValue& clearColor)
	{
		if (!texture || texture->IsEmpty())
			return;
		auto image = texture->GetImage();
		auto layout = texture->GetLayout(0);

		if (layout != vk::ImageLayout::eTransferDstOptimal && layout != vk::ImageLayout::eGeneral)
			texture->TransitionLayout(cmd, &layout, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

		vk::ImageSubresourceRange range;
		range.setAspectMask(vk::ImageAspectFlagBits::eColor)
			.setBaseArrayLayer(0)
			.setLayerCount(1)
			.setBaseMipLevel(0)
			.setLevelCount(1);
		cmd->clearColorImage(image, layout, clearColor, range);
	}
}

VKRenderer3D::VKRenderer3D()
{
	scr_width = 0;
	scr_height = 0;
}

VKRenderer3D::~VKRenderer3D()
{}

void VKRenderer3D::OnResize(uint32_t width, uint32_t height, uint32_t flightCount)
{
	// 第一次：建尺寸无关的 Pass（只建一次）+ 中间目标 + 渲染图；
	// 之后只重建和分辨率有关的：中间目标、按新尺寸重建渲染图（复用 Pass，不重新编译 shader）
	scr_width = std::max(1u, width);
	scr_height = std::max(1u, height);
	_targetCount = std::max(1u, flightCount);

	// 分辨率变了，历史颜色与上一帧相机缓存全部失效，否则首帧会拖影
	_taaHistoryValid = false;
	_cameraCacheValid = false;
	_firstPersonTransformCacheValid = false;

	Init_Internal();
	InitRenderGraph();
}

void VKRenderer3D::OnTick()
{
	if (_sceneRenderGraph)
		_sceneRenderGraph->CleanGraphIdleResource();
}

void VKRenderer3D::Init_Internal()
{
	// 与分辨率无关，只创建一次；互相独立，并行构造（见 PassConstructPool）
	{
		PassConstructPool pool;

		PassTask<BloomPass> bloomTask;
		PassTask<SkinnedPass> skinnedTask;
		PassTask<CombinPass> combinTask;
		PassTask<CombinPass> brightExtractTask;
		PassTask<GlobalPostProcessPass> postProcessTask;
		PassTask<FxaaPass> fxaaTask;
		PassTask<SmaaPass> smaaTask;
		PassTask<TAAFilter> taaTask;
		PassTask<AutoExposurePass> autoExposureTask;
		PassTask<PreCalculatePass> preCalculateTask;

		if (!_globalBloomPass)
			bloomTask = pool.Submit([] { return std::make_unique<BloomPass>("shader/bloom/bloomDownSample.comp", "shader/bloom/bloomUpSample.comp"); });
		if (!_skinnedPass)
			skinnedTask = pool.Submit([] { return std::make_unique<SkinnedPass>(); });
		if (!_combinPass)
			combinTask = pool.Submit([] { return std::make_unique<CombinPass>("shader/postprocess/combin.comp"); });
		if (!_brightExtractPass)
			brightExtractTask = pool.Submit([] { return std::make_unique<CombinPass>("shader/postprocess/combin.comp", true); });
		if (!_globalPostProcessPass)
			postProcessTask = pool.Submit([] { return std::make_unique<GlobalPostProcessPass>("shader/postprocess/globalpostprocess.comp"); });
		if (!_fxaaPass)
			fxaaTask = pool.Submit([] { return std::make_unique<FxaaPass>("shader/postprocess/fxaa_low.comp", "shader/postprocess/fxaa_high.comp"); });
		if (!_smaaPass)
			smaaTask = pool.Submit([] {
			return std::make_unique<SmaaPass>(
				"shader/smaa/smaa_edge_detection.comp",
				"shader/smaa/smaa_blending_weight.comp",
				"shader/smaa/smaa_neighborhood_blending.comp");
				});
		if (!_taaFilter)
			taaTask = pool.Submit([] { return std::make_unique<TAAFilter>("shader/Temporal/TAAFilter.comp"); });
		if (!_autoExposurePass)
			autoExposureTask = pool.Submit([] {
			return std::make_unique<AutoExposurePass>(
				"shader/AutoExposure/histogram.comp",
				"shader/AutoExposure/localLuminance.comp",
				"shader/AutoExposure/localBilateral.comp");
				});
		if (!_preCalculatePass)
			preCalculateTask = pool.Submit([] { return std::make_unique<PreCalculatePass>(); });

		if (bloomTask) _globalBloomPass = bloomTask->get();
		if (skinnedTask) _skinnedPass = skinnedTask->get();
		if (combinTask) _combinPass = combinTask->get();
		if (brightExtractTask) _brightExtractPass = brightExtractTask->get();
		if (postProcessTask) _globalPostProcessPass = postProcessTask->get();
		if (fxaaTask) _fxaaPass = fxaaTask->get();
		if (smaaTask) _smaaPass = smaaTask->get();
		if (taaTask) _taaFilter = taaTask->get();
		if (autoExposureTask) _autoExposurePass = autoExposureTask->get();
		if (preCalculateTask) _preCalculatePass = preCalculateTask->get();
	}

	// 编辑器：选中描边（后处理之后画在最终画面上）。游戏里不创建
	if (GlobalConfig::EditorViewportFeatures && !_editorOutlinePass)
		_editorOutlinePass = std::make_unique<EditorOutlinePass>();

	InitRenderTarget();
}

void VKRenderer3D::InitRenderTarget()
{
	_renderTargets.clear();

	const TextureConfig config
	{
		.minFilter = vk::Filter::eLinear,
		.magFilter = vk::Filter::eLinear,
		.wrapU = vk::SamplerAddressMode::eClampToEdge,
		.wrapV = vk::SamplerAddressMode::eClampToEdge,
		.anisotropy = false,
		.gammaCorrection = false
	};

	// G-Buffer 导出/History 用 Nearest 采样，与 SceneRenderGraph 内对应资源一致
	const TextureConfig gBufferConfig
	{
		.minFilter = vk::Filter::eNearest,
		.magFilter = vk::Filter::eNearest,
		.wrapU = vk::SamplerAddressMode::eClampToEdge,
		.wrapV = vk::SamplerAddressMode::eClampToEdge,
		.anisotropy = false,
		.gammaCorrection = false
	};

	// TAA 历史单份跨帧持久，不按 flight 分份；与 RenderTargetData 同尺寸同格式
	_taaHistoryColor = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eR16G16B16A16Sfloat, config);
	_taaPrevGDepthStencil = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eD24UnormS8Uint, gBufferConfig);
	_taaHistoryValid = false;

	// bloom 链级数：每级减半，最后一级的长边不小于 16，最多 6 级、至少 1 级。
	// 用整数算：原来的 floor(log2(max(w, h) / 16)) + 1 在长边 < 16 时得 0 或负数，
	// 0 级时后面取 bloomMipBuffers[0] 越界，负数转 uint32_t 是未定义行为
	const uint32_t bloomMaxDim = std::max(scr_width, scr_height);
	uint32_t bloomLevel = 1;
	while (bloomLevel < 6u && (bloomMaxDim >> bloomLevel) >= 16u)
		++bloomLevel;

	for (uint32_t i = 0; i < _targetCount; i++)
	{
		auto renderTarget = std::make_shared<RenderTargetData>();

		renderTarget->sceneColorBuffer = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eR16G16B16A16Sfloat, config);

		renderTarget->firstPersonColorBuffer = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eR16G16B16A16Sfloat, config);

		renderTarget->combinColorBuffer = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eR16G16B16A16Sfloat, config);
		renderTarget->combinBrightColorBuffer = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eR16G16B16A16Sfloat, config);
		renderTarget->taaResolvedColor = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eR16G16B16A16Sfloat, config);
		renderTarget->taaGPosition = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eR32G32B32A32Sfloat, gBufferConfig);
		renderTarget->taaGDepthStencil = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eD24UnormS8Uint, gBufferConfig);
		renderTarget->taaGMotionVector = std::make_shared<Texture2D>(scr_width, scr_height, GeometryPass::GetMotionVectorFormat(), gBufferConfig);
		renderTarget->autoExposureHistogram = AutoExposurePass::CreateHistogramBuffer();
		const glm::u32vec2 localExposureSize = AutoExposurePass::GetLocalExposureSize(scr_width, scr_height);
		renderTarget->localExposureLuminance = std::make_shared<Texture2D>(localExposureSize.x, localExposureSize.y, vk::Format::eR16G16B16A16Sfloat, config);
		renderTarget->localExposureBilateralTemp = std::make_shared<Texture2D>(localExposureSize.x, localExposureSize.y, vk::Format::eR16G16B16A16Sfloat, config);
		renderTarget->localExposureMap = std::make_shared<Texture2D>(localExposureSize.x, localExposureSize.y, vk::Format::eR16G16B16A16Sfloat, config);

		for (uint32_t level = 0; level < bloomLevel; level++)
		{
			uint32_t currW = std::max(1u, scr_width >> level);
			uint32_t currH = std::max(1u, scr_height >> level);
			renderTarget->bloomMipBuffers.push_back(std::make_shared<Texture2D>(currW, currH, vk::Format::eR16G16B16A16Sfloat, config));
		}

		// 编辑器选中遮罩：只用 texelFetch 读，过滤方式无所谓
		if (GlobalConfig::EditorViewportFeatures)
			renderTarget->editorSelectionMask = std::make_shared<Texture2D>(scr_width, scr_height, EditorSelectionMaskPass::GetMaskFormat(), config);

		_renderTargets.push_back(std::move(renderTarget));
	}

}

std::shared_ptr<DDGIDebugChannel> VKRenderer3D::GetDDGIDebugChannel()
{
	if (!_ddgiDebugChannel)
		_ddgiDebugChannel = std::make_shared<DDGIDebugChannel>();
	return _ddgiDebugChannel;
}

glm::u32vec2 VKRenderer3D::GetSize() const {
	return glm::u32vec2{ scr_width,scr_height };
}

uint32_t VKRenderer3D::GetWidth() const
{
	return scr_width;
}

uint32_t VKRenderer3D::GetHeight() const
{
	return scr_height;
}

Scene3DRenderOption VKRenderer3D::GetOption() const
{
	return _option;
}

void VKRenderer3D::SetOption(Scene3DRenderOption option)
{
	// 抗锯齿模式切换会让历史纹理的抖动约定变化，需重置历史
	if (_option.antiAliasingMode != option.antiAliasingMode)
	{
		_taaHistoryValid = false;
		_cameraCacheValid = false;
	}
	_option = option;
}

void VKRenderer3D::InitRenderGraph()
{
	InitSceneRenderGraph();
}

// RenderGraphResource生成器，输入描述信息或者参照物（如其他res，已有的Texture2D），获取资源声明
class ResourceBuilder
{
public:
	ResourceBuilder(std::unique_ptr<RenderGraph::Graph>& graph) :_graph(graph) {}

public:
	RenderGraph::RenderGraphResource CreateTexture(
		uint32_t width, uint32_t height,
		vk::Format format,
		vk::Filter minFilter, vk::Filter magFilter,
		vk::SamplerAddressMode wrapU, vk::SamplerAddressMode wrapV,
		const RenderGraph::ResourceName& name,
		uint32_t maxLevel = 1)
	{
		return _graph->CreateTexture(RenderGraph::TextureDesc{
			.width = width, .height = height, .format = format,
			.minFilter = minFilter, .magFilter = magFilter,
			.wrapU = wrapU, .wrapV = wrapV,
			.maxLevel = std::max(1u,maxLevel) }, name);
	}
	RenderGraph::RenderGraphResource CreateTexture(
		uint32_t width, uint32_t height,
		vk::Format format,
		vk::Filter filter,
		vk::SamplerAddressMode wrap,
		const RenderGraph::ResourceName& name,
		uint32_t maxLevel = 1) {
		return _graph->CreateTexture(RenderGraph::TextureDesc{
			.width = width, .height = height, .format = format,
			.minFilter = filter, .magFilter = filter,
			.wrapU = wrap, .wrapV = wrap,
			.maxLevel = std::max(1u,maxLevel) }, name);
	}

	RenderGraph::RenderGraphResource CreateTexture(
		glm::u32vec2 size,
		vk::Format format,
		vk::Filter minFilter, vk::Filter magFilter,
		vk::SamplerAddressMode wrapU, vk::SamplerAddressMode wrapV,
		const RenderGraph::ResourceName& name,
		uint32_t maxLevel = 1)
	{
		return CreateTexture(size.x, size.y, format, minFilter, magFilter, wrapU, wrapV, name, maxLevel);
	}
	RenderGraph::RenderGraphResource CreateTexture(
		glm::u32vec2 size,
		vk::Format format,
		vk::Filter filter,
		vk::SamplerAddressMode wrap,
		const RenderGraph::ResourceName& name,
		uint32_t maxLevel = 1)
	{
		return CreateTexture(size.x, size.y, format, filter, wrap, name, maxLevel);
	}

	// 3D 体积纹理（depth > 1）
	RenderGraph::RenderGraphResource CreateVolume(
		uint32_t width, uint32_t height, uint32_t depth,
		vk::Format format,
		vk::Filter filter,
		vk::SamplerAddressMode wrap,
		const RenderGraph::ResourceName& name,
		uint32_t maxLevel = 1) {
		return _graph->CreateTexture(RenderGraph::TextureDesc{
			.width = width, .height = height, .depth = std::max(1u, depth), .format = format,
			.minFilter = filter, .magFilter = filter,
			.wrapU = wrap, .wrapV = wrap, .wrapW = wrap,
			.maxLevel = std::max(1u,maxLevel) }, name);
	}

	RenderGraph::RenderGraphResource CreateVolume(
		glm::u32vec3 size,
		vk::Format format,
		vk::Filter filter,
		vk::SamplerAddressMode wrap,
		const RenderGraph::ResourceName& name,
		uint32_t maxLevel = 1)
	{
		return CreateVolume(size.x, size.y, size.z, format, filter, wrap, name, maxLevel);
	}

	RenderGraph::RenderGraphResource CreateTexture(const RenderGraph::RenderGraphResource& other, const RenderGraph::ResourceName& name) {
		return _graph->CreateTexture(std::get<RenderGraph::TextureDesc>(other.desc), name);
	}
	RenderGraph::RenderGraphResource CreateTexture(const std::shared_ptr<Texture2D>& tex, const RenderGraph::ResourceName& name) {
		return CreateTexture(tex->GetWidth(), tex->GetHeight(), tex->GetFormat(), tex->GetMinFilter(), tex->GetMagFilter(), tex->GetWrapU(), tex->GetWrapV(), name, tex->GetMaxLevel());
	}
	RenderGraph::ExternalResource CreateExternalTxture(const RenderGraph::ResourceName& name) {
		return _graph->CreateExternalTexture(name);
	}
	RenderGraph::RenderGraphResource CreateVariableTexture(vk::Format format, vk::Filter filter, vk::SamplerAddressMode wrap, const RenderGraph::ResourceName& name, uint32_t maxLevel = 1) {
		return _graph->CreateTexture(RenderGraph::TextureDesc{
			.width = 1, .height = 1, .format = format,
			.minFilter = filter, .magFilter = filter,
			.wrapU = wrap, .wrapV = wrap,
			.maxLevel = std::max(1u,maxLevel), .isVariable = true }, name);
	}

private:
	std::unique_ptr<RenderGraph::Graph>& _graph;
};

void VKRenderer3D::InitSceneRenderGraph()
{
	static auto MakeConbinIndirectLightingPass = []()-> auto {

		auto makeCombinShader = [&](const std::string& path) -> std::shared_ptr<ComputePipeline>
			{
				auto shader = std::make_shared<ComputePipeline>();

				ComputePipelineConfig config;
				config.AddDefineMacro("COMBIN_MODE", 1);
				config.AddDefineMacro("PRESERVE_FIRST_ALPHA", 1);
				config.AddDefineMacro("SkipBrightOutput", "");
				config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
				config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
				config.computePath = path;

				config
					.AddStorageImage(0)
					.AddStorageImage(1)
					.AddUnifromVariableTextureArray(2, 20)
					.AddPushConstant(sizeof(uint32_t) + sizeof(float));

				if (config.Validate())
					shader->Create(config);

				return shader;
			};

		return MakeLambdaPass(
			[_shader = makeCombinShader("shader/postprocess/combin.comp")]
			(RenderGraph::PassFrameCmdContext& cmdCtx, const RenderGraph::PassFrameContext& ctx, RenderState& state) mutable -> void
			{
				if (!_shader)
					return;

				auto sceneColorBuffer = ctx.GetExternal(0);
				if (!sceneColorBuffer || sceneColorBuffer->IsEmpty())
					return;

				auto cmd = cmdCtx.GetCmd();

				std::vector<std::shared_ptr<Texture2D>> all_tex;
				const auto policy = GetIndirectLightingPolicy(state);
				const auto target = state.option.denoiseDebug.target;
				using DebugTarget = Scene3DRenderOption::DenoiseDebugTarget;
				int32_t debugInput = -1;
				if (state.option.denoiseDebug.Active())
				{
					if (target == DebugTarget::SSGI && policy.RunsSSGI()) debugInput = 0;
					else if (target == DebugTarget::SSR && policy.RunsSSR()) debugInput = 1;
					else if (target == DebugTarget::RayTraceReflect && policy.RunsRTR()) debugInput = 2;
					else if (target == DebugTarget::RayTraceGI && policy.RunsRTGI()) debugInput = 3;
				}
				if (debugInput >= 0)
				{
					if (auto tex = ctx.GetOptionalInput(uint32_t(debugInput))) all_tex.push_back(tex);
				}
				else
				{
					for (auto& slot : ctx.inputs)
						if (auto tex = slot.As<Texture2D>()) all_tex.push_back(tex);
					const uint32_t normalOptionalCount = std::min(3u, static_cast<uint32_t>(ctx.optionInputs.size()));
					for (uint32_t i = 0; i < normalOptionalCount; ++i)
						if (auto tex = ctx.optionInputs[i].As<Texture2D>()) all_tex.push_back(tex);
				}
				if (all_tex.empty()) return;

				uint32_t width = sceneColorBuffer->GetWidth();
				uint32_t height = sceneColorBuffer->GetHeight();

				ComputeBindingRecord binding;

				binding.SetStorageImage(sceneColorBuffer, vk::ImageAspectFlagBits::eColor, 0);
				binding.SetUniformTextureArray(all_tex, vk::ImageAspectFlagBits::eColor, 2);

				uint32_t count = (uint32_t)all_tex.size();

				_shader->Bind(cmd, binding);
				_shader->SetPushConstants(cmd, &count, sizeof(count));

				cmd->dispatch((width + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (height + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);

				cmd->SubmitToQueue();
			});
		};


	static auto MakeLightingWithGIPass = []()-> auto {
		auto shader = std::make_shared<ComputePipeline>();
		ComputePipelineConfig config;
		config.AddDefineMacro("COMBIN_MODE", 1);
		config.AddDefineMacro("PRESERVE_FIRST_ALPHA", 1);
		config.AddDefineMacro("SkipBrightOutput", "");
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		config.computePath = "shader/postprocess/combin.comp";
		config.AddStorageImage(0).AddStorageImage(1).AddUnifromVariableTextureArray(2, 20).AddPushConstant(sizeof(uint32_t) + sizeof(float));
		if (config.Validate()) shader->Create(config);

		return MakeLambdaPass([_shader = shader](RenderGraph::PassFrameCmdContext& cmdCtx, const RenderGraph::PassFrameContext& ctx, RenderState&) mutable {
			auto outImage = ctx.GetOutput(0);
			auto baseColor = ctx.GetExternal(0);
			auto gi = ctx.GetInput(0);
			if (!_shader || !outImage || !baseColor || !gi || outImage->IsEmpty()) return;
			std::vector<std::shared_ptr<Texture2D>> inputs{ baseColor, gi };
			ComputeBindingRecord binding;
			binding.SetStorageImage(outImage, vk::ImageAspectFlagBits::eColor, 0);
			binding.SetUniformTextureArray(inputs, vk::ImageAspectFlagBits::eColor, 2);
			auto cmd = cmdCtx.GetCmd();
			const uint32_t count = uint32_t(inputs.size());
			_shader->Bind(cmd, binding);
			_shader->SetPushConstants(cmd, &count, sizeof(count));
			const auto size = outImage->GetSize();
			cmd->dispatch((size.x + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X,
				(size.y + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);
			cmd->SubmitToQueue();
			});
		};

	// 间接光分支合成：把本帧实际运行的探针 / 光追 GI 合并为 GI_output。
	// 可选输入只会拿到本帧真正执行过的 Pass 的输出（没执行的 Pass 不会分配输出纹理）；
	// 一个都没有时把输出清零（瞬态纹理来自纹理池，内容未定义）。
	static auto MakeIndirectBranchCombinPass = []()-> auto {

		auto shader = std::make_shared<ComputePipeline>();
		{
			ComputePipelineConfig config;
			config.AddDefineMacro("COMBIN_MODE", 1);
			config.AddDefineMacro("SkipBrightOutput", "");
			config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
			config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
			config.computePath = "shader/postprocess/combin.comp";

			config
				.AddStorageImage(0)
				.AddStorageImage(1)
				.AddUnifromVariableTextureArray(2, 20)
				.AddPushConstant(sizeof(uint32_t) + sizeof(float));

			if (config.Validate())
				shader->Create(config);
		}

		return MakeLambdaPass(
			[_shader = shader]
			(RenderGraph::PassFrameCmdContext& cmdCtx, const RenderGraph::PassFrameContext& ctx, RenderState& state) mutable -> void
			{
				auto outImage = ctx.GetOutput(0);
				if (!_shader || !outImage || outImage->IsEmpty())
					return;

				std::vector<std::shared_ptr<Texture2D>> all_tex;
				for (auto& slot : ctx.optionInputs) {
					if (auto tex = slot.As<Texture2D>()) all_tex.push_back(tex);
				}

				auto cmd = cmdCtx.GetCmd();
				outImage->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

				if (all_tex.empty())
				{
					vk::ClearColorValue clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
					vk::ImageSubresourceRange range;
					range.setAspectMask(vk::ImageAspectFlagBits::eColor)
						.setBaseArrayLayer(0)
						.setLayerCount(1)
						.setBaseMipLevel(0)
						.setLevelCount(1);
					cmd->clearColorImage(outImage->GetImage(), vk::ImageLayout::eGeneral, clearColor, range);
					outImage->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
					cmd->SubmitToQueue();
					return;
				}

				ComputeBindingRecord binding;
				binding.SetStorageImage(outImage, vk::ImageAspectFlagBits::eColor, 0);
				binding.SetUniformTextureArray(all_tex, vk::ImageAspectFlagBits::eColor, 2);

				uint32_t count = (uint32_t)all_tex.size();
				_shader->Bind(cmd, binding);
				_shader->SetPushConstants(cmd, &count, sizeof(count));

				auto size = outImage->GetSize();
				cmd->dispatch((size.x + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (size.y + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);

				cmd->SubmitToQueue();
			});
		};

	uint32_t width = scr_width;
	uint32_t height = scr_height;

	// 按新尺寸重建时旧图先留着：新图建好后把尺寸无关的持久资源（DDGI 图集等）连同内容接手过来，再释放旧图
	auto oldGraph = std::move(_sceneRenderGraph);
	_sceneRenderGraph = std::make_unique<RenderGraph::Graph>("SceneRenderGraph");

	// Pass 只在第一次构建渲染图时创建（shader 都在构造函数里编译）；resize 重建渲染图时复用同一批 Pass 对象，
	// 只按新尺寸重新声明一组资源。Pass 之间的连接（共享的光追 buffer、DDGI 共享状态）也随对象保留
	const bool rebuild = _scenePasses != nullptr;
	if (!_scenePasses)
	{
		const auto constructStart = std::chrono::steady_clock::now();

		// ---- 1. 在本线程先做：有顺序依赖的、Pass 之间共享的 ----

		// DDGI 图集布局取决于设备的纹理尺寸上限，必须在创建 DDGI 管线（注入布局宏）之前确定
		{
			auto device = VKCONTEXT->GetDevice();
			const auto& limits = device->GetPhysicalDeviceProperties().properties.limits;
			const auto physicalDevice = device->GetPhysicalDevice();
			const auto r11Props = physicalDevice.getFormatProperties(vk::Format::eB10G11R11UfloatPack32);
			const bool r11Storage = physicalDevice.getFeatures().shaderStorageImageExtendedFormats
				&& (r11Props.optimalTilingFeatures & vk::FormatFeatureFlagBits::eStorageImage)
				&& (r11Props.optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImageFilterLinear);
			DDGIAtlasLayout::Configure(limits.maxImageDimension2D, r11Storage);
			const auto& layout = DDGIAtlasLayout::Get();
			std::cout << std::format("[ DDGI ] capacity={} budget={} probesPerRow={} rows={} irradiance={}\n",
				layout.capacity, layout.budget, layout.probesPerRow, layout.rows, layout.irradianceR11 ? "R11G11B10" : "RGBA16F");
		}
		if (!_ddgiDebugChannel)
			_ddgiDebugChannel = std::make_shared<DDGIDebugChannel>();

		// 描述符池是懒创建的，外层的空判断不是原子的：先在本线程建好，免得多个线程同时进入
		VKCONTEXT->GetDescriptorPool();

		// DDGI Pass 共享跨帧状态，保证同一帧的体积布局、更新列表逐位一致
		auto ddgiSharedState = std::make_shared<DDGISharedState>(_ddgiDebugChannel);
		// 体积拆成 Lut（提前算散射 / 透射率）和 Combine（不透明完成后合成），两者共享本帧的 Lut 是否有效
		auto volumeShared = std::make_shared<VolumePassShared>();

		// ---- 2. 并行构造（按值捕获；管线多的先提交） ----
		PassConstructPool pool;

		auto effectTask = pool.Submit([] { return std::make_unique<EffectPass>("shader/effect/particle.vs", "shader/effect/particle_color.fs", "shader/effect/particle_material.fs"); });

		auto transparentTask = pool.Submit([] {
			return std::make_unique<TransparentPass>(
				"shader/Transparent/transparent_static.vs", "shader/Transparent/transparent_static.fs",
				"shader/Transparent/transparent_static.vs", "shader/Transparent/transparent_oit.fs",
				"shader/Transparent/transparent_oit_composite.vs", "shader/Transparent/transparent_oit_composite.fs");
			});

		auto lightingShadowDepthTask = pool.Submit([] {
			return std::make_unique<LightShadowDepthPass>(
				"shader/lighting/AMDViewport_Dirlightshadow_StaticMesh.vs",
				"shader/lighting/AMDViewport_Dirlightshadow.fs",
				"shader/lighting/AMDViewport_Pointlightshadow_StaticMesh.vs",
				"shader/lighting/AMDViewport_Pointlightshadow.fs",
				"shader/lighting/AMDViewport_AreaLightshadow.fs",
				"shader/lighting/AreaShadowEvsmBlur.comp");
			});

		auto hzbTask = pool.Submit([] {
			return std::make_unique<HZBPass>(
				"shader/HZB/depth.vs",
				"shader/HZB/depth.fs",
				"shader/HZB/HZBGenerate.comp",
				"shader/HZB/occlusionCulling.comp",
				"shader/HZB/occlusionCullingCompact.comp");
			});

		auto atmospherePreCalculateTask = pool.Submit([] {
			return std::make_unique<AtmospherePreCalculatePass>(
				"shader/Atmosphere/TransmittanceLut.comp",
				"shader/Atmosphere/MultiScatteringLut.comp",
				"shader/Atmosphere/SkyViewLut.comp",
				"shader/Atmosphere/SkyCubeGenerate.comp");
			});
		auto cloudPreCalculateTask = pool.Submit([] {
			return std::make_unique<CloudPreCalculatePass>("shader/Cloud/CloudCubeGenerate.comp");
			});
		auto skyIblDiffuseTask = pool.Submit([] {
			return std::make_unique<SkyIBLDiffusePreCalculatePass>();
			});

		// 光追三件套：General 只建几个空 buffer，留在本线程建（Reflect / GI / DDGIUpdate 要用它的 GeneralBuffer，连接在汇合后做）
		std::unique_ptr<RenderPassBase> generalPass;
		std::shared_ptr<RTCoreRayTraceGeneralBuffer> rtCoreGeneralBuffer;
		std::shared_ptr<RayTraceGeneralBuffer> rtGeneralBuffer;
		PassTask<RTCoreRayTraceReflectPass> rtCoreReflectTask;
		PassTask<RTCoreRayTraceGIPass> rtCoreGITask;
		PassTask<RayTraceReflectPass> rtReflectTask;
		PassTask<RayTraceGIPass> rtGITask;
		PassTask<DDGIProbeUpdateRTCorePass> ddgiUpdateRTCoreTask;
		PassTask<DDGIProbeUpdatePass> ddgiUpdateTask;
		if (GlobalConfig::RTCoreEnable)
		{
			rtCoreReflectTask = pool.Submit([] {
				return std::make_unique<RTCoreRayTraceReflectPass>(
					"shader/RTCoreRayTrace/RayTraceReflect.rgen", "shader/RTCoreRayTrace/Miss.rmiss", "shader/RTCoreRayTrace/ClosestHit.rchit",
					"", "", "");
				});
			rtCoreGITask = pool.Submit([] {
				return std::make_unique<RTCoreRayTraceGIPass>(
					"shader/RTCoreRayTrace/RayTraceGI.rgen", "shader/RTCoreRayTrace/Miss.rmiss", "shader/RTCoreRayTrace/ClosestHit.rchit",
					"", "", "");
				});

			auto t_generalPass = std::make_unique<RTCoreRayTraceGeneralPass>();
			rtCoreGeneralBuffer = t_generalPass->GetGeneralBuffer();
			generalPass = std::move(t_generalPass);
			ddgiUpdateRTCoreTask = pool.Submit([] {
				return std::make_unique<DDGIProbeUpdateRTCorePass>(
					"shader/DDGI/DDGIProbeUpdate.rgen", "shader/RTCoreRayTrace/Miss.rmiss", "shader/DDGI/DDGIClosestHit.rchit",
					"", "", "");
				});
		}
		else
		{
			rtReflectTask = pool.Submit([] { return std::make_unique<RayTraceReflectPass>("shader/RayTrace/RayTraceReflect.comp"); });
			rtGITask = pool.Submit([] { return std::make_unique<RayTraceGIPass>("shader/RayTrace/RayTraceGI.comp"); });

			auto t_generalPass = std::make_unique<RayTraceGeneralPass>();
			rtGeneralBuffer = t_generalPass->GetGeneralBuffer();
			generalPass = std::move(t_generalPass);
			ddgiUpdateTask = pool.Submit([] {
				return std::make_unique<DDGIProbeUpdatePass>();
				});
		}
		auto ddgiBlendTask = pool.Submit([] { return std::make_unique<DDGIBlendPass>("shader/DDGI/DDGIBlend.comp"); });
		auto ddgiApplyTask = pool.Submit([] { return std::make_unique<DDGIApplyPass>("shader/DDGI/DDGIApply.comp"); });
		auto ddgiProbeDrawTask = pool.Submit([] { return std::make_unique<DDGIProbeDrawPass>("shader/DDGI/DDGIProbeDraw.vs", "shader/DDGI/DDGIProbeDraw.fs"); });

		auto geometryTask = pool.Submit([] {
			return std::make_unique<GeometryPass>(
				"shader/gbuffer/geometrypass_StaticMesh.vs",
				"shader/gbuffer/geometrypass_StaticMesh.fs");
			});
		auto ssaoTask = pool.Submit([] { return std::make_unique<SSAOPass>("shader/ssao/ssao.comp", "shader/ssao/ssaoblur.comp"); });
		auto lightingTask = pool.Submit([] { return std::make_unique<LightingPass>("shader/lighting/lightingpass.comp"); });
		auto lightDrawTask = pool.Submit([] { return std::make_unique<LightDrawPass>("shader/lighting/lightMesh.vs", "shader/lighting/lightMesh.fs"); });
		auto skyBoxTask = pool.Submit([] { return std::make_unique<SkyBoxPass>("shader/skybox/skybox.comp"); });
		auto skyboxPreCalculateTask = pool.Submit([] { return std::make_unique<SkyBoxPreCalculatePass>(); });
		auto iblPreCalculateTask = pool.Submit([] {
			return std::make_unique<IBLPreCalculatePass>("shader/Cloud/CloudSkyComposite.comp");
			});
		auto ssrTask = pool.Submit([] { return std::make_unique<SSRPass>("shader/ssr/SSReflect.comp"); });
		auto ssgiTask = pool.Submit([] { return std::make_unique<SSGIPass>("shader/ssr/SSGI.comp"); });

		auto volumeLutTask = pool.Submit([volumeShared] { return std::make_unique<VolumeLutPass>("shader/Volume/VolumeLut.comp", volumeShared); });
		auto volumeCombineTask = pool.Submit([volumeShared] { return std::make_unique<VolumeCombinePass>("shader/Volume/VolumeCalculate.comp", volumeShared); });

		auto gBufferHistoryCopyTask = pool.Submit([] { return std::make_unique<GBufferHistoryCopyPass>(); });

		// 间接光合成：漫反射 / 镜面
		auto giCombinTask = pool.Submit([] { return MakeIndirectBranchCombinPass(); });
		auto lightingWithGITask = pool.Submit([] { return MakeLightingWithGIPass(); });
		auto combinIndirectLightingTask = pool.Submit([] { return MakeConbinIndirectLightingPass(); });

		// ---- 3. 汇合 ----
		auto atmospherePreCalculatePass = atmospherePreCalculateTask->get();
		auto skyboxPreCalculatePass = skyboxPreCalculateTask->get();
		auto cloudPreCalculatePass = cloudPreCalculateTask->get();
		auto skyIblDiffusePass = skyIblDiffuseTask->get();
		auto iblPreCalculatePass = iblPreCalculateTask->get();
		auto hzbPass = hzbTask->get();
		auto lightingShadowDepthPass = lightingShadowDepthTask->get();
		auto geometryPass = geometryTask->get();
		auto ssaoPass = ssaoTask->get();
		auto lightingPass = lightingTask->get();
		auto skyBoxPass = skyBoxTask->get();
		std::unique_ptr<DDGIProbeUpdatePassBase> ddgiUpdatePass;
		if (GlobalConfig::RTCoreEnable)
			ddgiUpdatePass = ddgiUpdateRTCoreTask->get();
		else
			ddgiUpdatePass = ddgiUpdateTask->get();
		auto ddgiBlendPass = ddgiBlendTask->get();
		auto ddgiApplyPass = ddgiApplyTask->get();
		auto ddgiProbeDrawPass = ddgiProbeDrawTask->get();
		auto ssrPass = ssrTask->get();
		auto ssgiPass = ssgiTask->get();
		auto giCombinPass = giCombinTask->get();
		auto lightingWithGIPass = lightingWithGITask->get();
		auto combinIndirectLightingPass = combinIndirectLightingTask->get();
		auto lightDrawPass = lightDrawTask->get();
		auto volumeLutPass = volumeLutTask->get();
		auto volumeCombinePass = volumeCombineTask->get();
		auto transparentPass = transparentTask->get();
		auto effectPass = effectTask->get();
		auto gBufferHistoryCopyPass = gBufferHistoryCopyTask->get();

		// ---- 4. Pass 之间的连接（与原先串行构造时的顺序一致） ----
		ddgiUpdatePass->SetSharedState(ddgiSharedState);
		ddgiBlendPass->SetSharedState(ddgiSharedState);
		ddgiApplyPass->SetSharedState(ddgiSharedState);
		ddgiProbeDrawPass->SetSharedState(ddgiSharedState);

		std::unique_ptr<RenderPassBase> reflectPass;
		std::unique_ptr<RenderPassBase> giPass;
		if (GlobalConfig::RTCoreEnable)
		{
			auto t_reflectPass = rtCoreReflectTask->get();
			auto t_giPass = rtCoreGITask->get();

			t_reflectPass->SetGeneralBuffer(rtCoreGeneralBuffer);
			t_giPass->SetGeneralBuffer(rtCoreGeneralBuffer);
			static_cast<DDGIProbeUpdateRTCorePass*>(ddgiUpdatePass.get())->SetGeneralBuffer(rtCoreGeneralBuffer);

			reflectPass = std::move(t_reflectPass);
			giPass = std::move(t_giPass);
		}
		else
		{
			auto t_reflectPass = rtReflectTask->get();
			auto t_giPass = rtGITask->get();

			t_reflectPass->SetGeneralBuffer(rtGeneralBuffer);
			t_giPass->SetGeneralBuffer(rtGeneralBuffer);
			static_cast<DDGIProbeUpdatePass*>(ddgiUpdatePass.get())->SetGeneralBuffer(rtGeneralBuffer);

			reflectPass = std::move(t_reflectPass);
			giPass = std::move(t_giPass);
		}

		std::cout << std::format("[ Renderer ] 场景 Pass 并行构造完成，耗时 {} ms\n", ElapsedMs(constructStart));

		auto passes = std::make_unique<ScenePasses>();
		passes->hzbMaxLevel = hzbPass->GetMaxLevel();
		passes->atmospherePreCalculate = std::move(atmospherePreCalculatePass);
		passes->skyboxPreCalculate = std::move(skyboxPreCalculatePass);
		passes->cloudPreCalculate = std::move(cloudPreCalculatePass);
		passes->skyIblDiffusePreCalculate = std::move(skyIblDiffusePass);
		passes->iblPreCalculate = std::move(iblPreCalculatePass);
		passes->hzb = std::move(hzbPass);
		passes->lightingShadowDepth = std::move(lightingShadowDepthPass);
		passes->geometry = std::move(geometryPass);
		passes->ssao = std::move(ssaoPass);
		passes->lighting = std::move(lightingPass);
		passes->skyBox = std::move(skyBoxPass);
		passes->rayTraceGeneral = std::move(generalPass);
		passes->rayTraceReflect = std::move(reflectPass);
		passes->rayTraceGI = std::move(giPass);
		passes->ssr = std::move(ssrPass);
		passes->ssgi = std::move(ssgiPass);
		passes->ddgiUpdate = std::move(ddgiUpdatePass);
		passes->ddgiBlend = std::move(ddgiBlendPass);
		passes->ddgiApply = std::move(ddgiApplyPass);
		passes->ddgiProbeDraw = std::move(ddgiProbeDrawPass);
		passes->giCombin = std::move(giCombinPass);
		passes->lightingWithGI = std::move(lightingWithGIPass);
		passes->combinIndirectLighting = std::move(combinIndirectLightingPass);
		passes->lightDraw = std::move(lightDrawPass);
		passes->volumeLut = std::move(volumeLutPass);
		passes->volumeCombine = std::move(volumeCombinePass);
		passes->transparent = std::move(transparentPass);
		passes->effect = std::move(effectPass);
		passes->gBufferHistoryCopy = std::move(gBufferHistoryCopyPass);

		// 编辑器视口：拾取（读回实体 ID 缓冲）。游戏里不创建
		if (GlobalConfig::EditorViewportFeatures)
		{
			auto editorPickPass = std::make_unique<EditorPickPass>();
			editorPickPass->SetChannel(_editorViewportChannel);
			passes->editorPick = std::move(editorPickPass);
			passes->editorSelectionMask = std::make_unique<EditorSelectionMaskPass>();
		}

		_scenePasses = std::move(passes);
	}
	auto& P = *_scenePasses;

	auto& sceneColorBuffer = _renderTargets[0]->sceneColorBuffer;

	auto Ext_RenderTargetColorBuffer = _sceneRenderGraph->CreateExternalTexture(Ext_RenderTargetColorBuffer_Name);
	auto Ext_TAAGPosition = _sceneRenderGraph->CreateExternalTexture(Ext_TAAGPosition_Name);
	auto Ext_TAAGDepthStencil = _sceneRenderGraph->CreateExternalTexture(Ext_TAAGDepthStencil_Name);
	auto Ext_TAAGMotionVector = _sceneRenderGraph->CreateExternalTexture(Ext_TAAGMotionVector_Name);

	ResourceBuilder resbuilder(_sceneRenderGraph);

	auto hzbMap = resbuilder.CreateTexture(width, height, vk::Format::eD32Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "HZBMap", P.hzbMaxLevel);
	auto hzbMinDepthMap = resbuilder.CreateTexture(width, height, vk::Format::eD32Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "HZBMinDepthMap", P.hzbMaxLevel);

	auto gPosition = resbuilder.CreateTexture(width, height, vk::Format::eR32G32B32A32Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "gPosition");
	auto gNormal = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "gNormal");
	auto gDepthStencil = resbuilder.CreateTexture(width, height, vk::Format::eD24UnormS8Uint, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "gDepthStencil");
	// 运动矢量只用 .xy、自发光只用 .rgb：格式由 GeometryPass 统一决定（管线的附件格式必须一致），设备不支持时回退 RGBA16F
	auto gMotionVector = resbuilder.CreateTexture(width, height, GeometryPass::GetMotionVectorFormat(), vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "gMotionVector");

	auto gAlbedoOpacity = resbuilder.CreateTexture(width, height, vk::Format::eR8G8B8A8Unorm, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "gAlbedoOpacity");
	auto gMetallicRoughness = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "gMetallicRoughness");
	auto gEmission = resbuilder.CreateTexture(width, height, GeometryPass::GetEmissionFormat(), vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "gEmission");

	// 编辑器：实体 ID 缓冲（GeometryPass 的第 7 个输出，存 entityId + 1，0 = 没有物体），给拾取读回。
	// 必须和 GeometryPass 管线有没有这个附件一致（两边都看 GlobalConfig::EditorViewportFeatures）
	std::optional<RenderGraph::RenderGraphResource> gEntityId;
	if (GeometryPass::HasEntityIdOutput())
		gEntityId = resbuilder.CreateTexture(width, height, GeometryPass::GetEntityIdFormat(), vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "gEntityId");

	// SSAO / SSR / SSGI 共用低分辨率
	const uint32_t ssLowResWidth = std::max(1u, width / 2);
	const uint32_t ssLowResHeight = std::max(1u, height / 2);
	auto ssaoOutPut = resbuilder.CreateTexture(ssLowResWidth, ssLowResHeight, vk::Format::eR8Unorm, vk::Filter::eLinear, vk::SamplerAddressMode::eClampToEdge, "ssaoOutPutBuffer");

	// RTR / RTGI：按 2/3 分辨率追踪、时域累积、空域滤波（rtLowRes 的 Temp / Persistent），
	// 最后一步联合双边上采样 + 材质重新调制写到全分辨率输出（IndirectUpsample），合成 Pass 直接读全分辨率结果
	const uint32_t rtLowResWidth = std::max(1u, (width * 2) / 3);
	const uint32_t rtLowResHeight = std::max(1u, (height * 2) / 3);
	auto rtLowRes = [&](const RenderGraph::ResourceName& name) {
		return resbuilder.CreateTexture(rtLowResWidth, rtLowResHeight, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eLinear, vk::SamplerAddressMode::eClampToEdge, name);
		};
	auto rayTraceReflect_Output = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "rayTraceReflect_Output");
	auto rayTraceGI_Output = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "rayTraceGI_Output");

	auto ssLowRes = [&](const RenderGraph::ResourceName& name) {
		return resbuilder.CreateTexture(ssLowResWidth, ssLowResHeight, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eLinear, vk::SamplerAddressMode::eClampToEdge, name);
		};

	auto ssr_Output = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "ssr_Output");
	auto ssgi_Output = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "ssgi_Output");

	// DDGI 资源按探针池容量一次性分配（布局见 DDGIDef.h），rayData 只按每帧更新预算分配。
	// 四张图集都是持久资源：按世界格子滚动寻址、原地更新（探针更新读上一帧结果 → 混合写本帧结果 → 采样方读），没有 history。
	// 辐照度 / 深度图集必须 Linear 采样，Nearest 会让探针在方向上阶跃
	const auto ddgiRayDataSize = DDGIAtlasLayout::RayDataSize();
	const auto ddgiIrradianceSize = DDGIAtlasLayout::IrradianceAtlasSize();
	const auto ddgiDepthSize = DDGIAtlasLayout::DepthAtlasSize();
	const auto ddgiProbeTexelSize = DDGIAtlasLayout::ProbeTexelSize();
	auto ddgiRayData = resbuilder.CreateTexture(ddgiRayDataSize.x, ddgiRayDataSize.y, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "ddgiRayData");
	auto ddgiIrradianceAtlas = resbuilder.CreateTexture(ddgiIrradianceSize.x, ddgiIrradianceSize.y, DDGIAtlasLayout::IrradianceFormat(), vk::Filter::eLinear, vk::SamplerAddressMode::eClampToEdge, "ddgiIrradianceAtlas");
	auto ddgiDepthAtlas = resbuilder.CreateTexture(ddgiDepthSize.x, ddgiDepthSize.y, vk::Format::eR16G16Sfloat, vk::Filter::eLinear, vk::SamplerAddressMode::eClampToEdge, "ddgiDepthAtlas");
	// 每探针 1 texel：probeData = (偏移, 已更新次数 n + 背面比例)，probeStats = 突变检测统计量（只有 Blend 读写）
	auto ddgiProbeData = resbuilder.CreateTexture(ddgiProbeTexelSize.x, ddgiProbeTexelSize.y, vk::Format::eR32G32B32A32Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "ddgiProbeData");
	auto ddgiProbeStats = resbuilder.CreateTexture(ddgiProbeTexelSize.x, ddgiProbeTexelSize.y, vk::Format::eR32G32B32A32Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "ddgiProbeStats");
	auto ddgi_Output = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eLinear, vk::SamplerAddressMode::eClampToEdge, "ddgi_Output");
	// 全分辨率 GI 分支与含 GI 的场景颜色；后者供 SSR / SSGI 读取。
	auto GI_Output = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "GI_Output");
	auto lightingWithGI = resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "lightingWithGI");
	auto atlasShadowMap = resbuilder.CreateVariableTexture(vk::Format::eD32Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "atlasShadow");

	// 上一帧的 G-Buffer（持久资源）：RTR / RTGI / SSR / SSGI / VolumeLut 声明成 Persistent 直接读（追加在各自 Persistent 列表末尾），
	// 都读完之后由 gBufferHistoryCopyNode 把本帧的结果拷进来，给下一帧用
	auto gPositionHistory = resbuilder.CreateTexture(gPosition, "gPositionHistory");
	auto gNormalHistory = resbuilder.CreateTexture(gNormal, "gNormalHistory");
	auto gDepthStencilHistory = resbuilder.CreateTexture(gDepthStencil, "gDepthStencilHistory");
	// 表面物体 ID 的历史（可选，只有 gEntityId 存在时才建）：RTGI / RTR 的时域降噪用它做「物体身份是否相同」的判定
	std::optional<RenderGraph::RenderGraphResource> gEntityIdHistory;
	if (gEntityId)
		gEntityIdHistory = resbuilder.CreateTexture(*gEntityId, "gEntityIdHistory");


	// 不透明物体
	auto preCalculateNode = _sceneRenderGraph->AddNode("preCalculateNode");
	auto atmospherePreCalculateNode = _sceneRenderGraph->AddNode("atmospherePreCalculateNode");
	auto skyboxPreCalculateNode = _sceneRenderGraph->AddNode("skyboxPreCalculateNode");
	auto skyIblDiffusePreCalculateNode = _sceneRenderGraph->AddNode("skyIblDiffusePreCalculateNode");
	auto cloudPreCalculateNode = _sceneRenderGraph->AddNode("cloudPreCalculateNode");
	auto iblPreCalculateNode = _sceneRenderGraph->AddNode("iblPreCalculateNode");
	auto hzbNode = _sceneRenderGraph->AddNode("hzbNode");
	auto geometryNode = _sceneRenderGraph->AddNode("geometry");
	auto lightingShadowDepthNode = _sceneRenderGraph->AddNode("lightingShadowDepthNode");
	auto ssaoNode = _sceneRenderGraph->AddNode("ssaoNode");
	auto lightingNode = _sceneRenderGraph->AddNode("lightingNode");
	auto skyBoxNode = _sceneRenderGraph->AddNode("skyBoxNode");
	auto rayTraceGeneralNode = _sceneRenderGraph->AddNode("rayTraceGeneralNode");
	auto rayTraceReflectNode = _sceneRenderGraph->AddNode("rayTraceReflectNode");
	auto rayTraceGINode = _sceneRenderGraph->AddNode("rayTraceGINode");
	auto ssrNode = _sceneRenderGraph->AddNode("ssrNode");
	auto ssgiNode = _sceneRenderGraph->AddNode("ssgiNode");
	auto ddgiUpdateNode = _sceneRenderGraph->AddNode("ddgiUpdateNode");
	auto ddgiBlendNode = _sceneRenderGraph->AddNode("ddgiBlendNode");
	auto ddgiApplyNode = _sceneRenderGraph->AddNode("ddgiApplyNode");
	auto ddgiProbeDrawNode = _sceneRenderGraph->AddNode("ddgiProbeDrawNode");
	auto giCombinNode = _sceneRenderGraph->AddNode("giCombinNode");
	auto lightingWithGINode = _sceneRenderGraph->AddNode("lightingWithGINode");
	auto combinIndirectLightingNode = _sceneRenderGraph->AddNode("combinIndirectLightingNode");
	auto lightDrawNode = _sceneRenderGraph->AddNode("lightDrawNode");
	auto opaqueFence = _sceneRenderGraph->AddFence("opaqueFence");

	// 透明物体
	auto effectNode = _sceneRenderGraph->AddNode("effectNode");
	auto transparentNode = _sceneRenderGraph->AddNode("transparentNode");
	auto transprantFence = _sceneRenderGraph->AddFence("transprantFence");
	transprantFence->After(opaqueFence);

	// 体积：Lut 只依赖几何 / SSAO / 阴影 / 大气预计算，和光照那一段并行；Combine 在不透明完成后合成
	auto volumeLutNode = _sceneRenderGraph->AddNode("volumeLutNode");
	auto volumeCombineNode = _sceneRenderGraph->AddNode("volumeCombineNode");
	// G-Buffer 历史：读历史的节点都执行完后，把本帧的 gPosition / gNormal / gDepthStencil 拷进历史
	auto gBufferHistoryCopyNode = _sceneRenderGraph->AddNode("gBufferHistoryCopyNode");
	// 后处理
	using RenderGraphResource = RenderGraph::RenderGraphResource;
	using TextureLayout = RenderGraph::TextureLayout;
	using RenderGraphResourceLayout = RenderGraph::RenderGraphResourceLayout;
	using ResourceData = RenderGraph::PassNode::ResourceData;
	using ExternalResourceData = RenderGraph::PassNode::ExternalResourceData;

	auto computeReadLayout = RenderGraph::RenderGraphResourceLayout{ .data = TextureLayout{.stage = ImageLayout::BindStage::Compute, .usage = ImageLayout::BindUsage::Read} };
	auto computeWriteLayout = RenderGraph::RenderGraphResourceLayout{ .data = TextureLayout{.stage = ImageLayout::BindStage::Compute, .usage = ImageLayout::BindUsage::Write} };
	auto graphicsReadLayout = RenderGraph::RenderGraphResourceLayout{ .data = TextureLayout{.stage = ImageLayout::BindStage::Graphics, .usage = ImageLayout::BindUsage::Read} };
	auto graphicsWriteLayout = RenderGraph::RenderGraphResourceLayout{ .data = TextureLayout{.stage = ImageLayout::BindStage::Graphics, .usage = ImageLayout::BindUsage::Write} };
	auto transferReadLayout = RenderGraph::RenderGraphResourceLayout{ .data = TextureLayout{.stage = ImageLayout::BindStage::Transfer, .usage = ImageLayout::BindUsage::Read} };
	auto transferWriteLayout = RenderGraph::RenderGraphResourceLayout{ .data = TextureLayout{.stage = ImageLayout::BindStage::Transfer, .usage = ImageLayout::BindUsage::Write} };
	auto rayTracingReadLayout = RenderGraph::RenderGraphResourceLayout{ .data = TextureLayout{.stage = ImageLayout::BindStage::RayTracing, .usage = ImageLayout::BindUsage::Read} };
	auto rayTracingWriteLayout = RenderGraph::RenderGraphResourceLayout{ .data = TextureLayout{.stage = ImageLayout::BindStage::RayTracing, .usage = ImageLayout::BindUsage::Write} };


	atmospherePreCalculateNode->SetRenderPass(P.atmospherePreCalculate);

	skyboxPreCalculateNode->SetRenderPass(P.skyboxPreCalculate);

	// 原始天空 diffuse：排在背景源（大气 / 天空盒）之后、云之前——云的环境项从这里取
	skyIblDiffusePreCalculateNode->SetRenderPass(P.skyIblDiffusePreCalculate)
		.After(atmospherePreCalculateNode, skyboxPreCalculateNode);

	cloudPreCalculateNode->SetRenderPass(P.cloudPreCalculate)
		.After(atmospherePreCalculateNode, skyIblDiffusePreCalculateNode, lightingShadowDepthNode);

	iblPreCalculateNode->SetRenderPass(P.iblPreCalculate)
		.After(atmospherePreCalculateNode, skyboxPreCalculateNode, cloudPreCalculateNode, skyIblDiffusePreCalculateNode);

	hzbNode->SetRenderPass(P.hzb)
		.Temp(ResourceData{ resbuilder.CreateTexture(width, height, vk::Format::eD32Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "hzbPass_temp"), graphicsWriteLayout })
		.Output(ResourceData{ hzbMap, computeWriteLayout }, ResourceData{ hzbMinDepthMap, computeWriteLayout })
		.After(preCalculateNode)
		.Before(geometryNode);

	lightingShadowDepthNode->SetRenderPass(P.lightingShadowDepth)
		.Output(ResourceData{ atlasShadowMap ,graphicsWriteLayout })
		.After(preCalculateNode)
		.Before(lightingNode);

	geometryNode->SetRenderPass(P.geometry)
		.Output(
			ResourceData{ gPosition ,graphicsWriteLayout },
			ResourceData{ gNormal ,graphicsWriteLayout },
			ResourceData{ gAlbedoOpacity ,graphicsWriteLayout },
			ResourceData{ gMetallicRoughness ,graphicsWriteLayout },
			ResourceData{ gMotionVector ,graphicsWriteLayout },
			ResourceData{ gEmission ,graphicsWriteLayout }
		)
		.After(hzbNode, preCalculateNode)
		.Before(lightingNode)
		.FrameLocal(ResourceData{ gDepthStencil, graphicsWriteLayout });
	if (gEntityId)
	{
		geometryNode->Output(ResourceData{ *gEntityId, graphicsWriteLayout });		// Output 6
		// 透明物体写实体 ID 时用的临时深度：不透明深度的拷贝，透明物体在上面做深度测试并写入（gDepthStencil 不动）
		geometryNode->Temp(ResourceData{ resbuilder.CreateTexture(gDepthStencil, "geometry_editorTransparentDepth"), graphicsWriteLayout });	// Temp 0
	}

	ssaoNode->SetRenderPass(P.ssao)
		.Input(ResourceData{ gPosition ,computeReadLayout }, ResourceData{ gNormal,computeReadLayout })
		.Temp(ResourceData{ resbuilder.CreateTexture(ssaoOutPut, "ssaoColorBuffer"), computeWriteLayout })
		.Output(ResourceData{ ssaoOutPut, computeWriteLayout })
		.After(geometryNode)
		.Before(lightingNode)
		.FrameLocal(ResourceData{ gDepthStencil, graphicsWriteLayout });

	lightingNode->SetRenderPass(P.lighting)
		.Input(
			ResourceData{ gPosition, computeReadLayout },
			ResourceData{ gNormal, computeReadLayout },
			ResourceData{ gAlbedoOpacity, computeReadLayout },
			ResourceData{ gMetallicRoughness, computeReadLayout },
			ResourceData{ atlasShadowMap, computeReadLayout },
			ResourceData{ ssaoOutPut, computeReadLayout },
			ResourceData{ gEmission, computeReadLayout }
		)
		.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, computeWriteLayout })
		.After(atmospherePreCalculateNode, skyboxPreCalculateNode, iblPreCalculateNode, lightingShadowDepthNode, ssaoNode)
		.Before(opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil, computeReadLayout });

	// 天空在间接光合成之后画：天空像素没有间接光，合成会把场景颜色整张拷出再写回，
	// 和天空并行执行时会把天空覆盖掉；场景颜色是外部资源，图里不会自动推出这条依赖
	skyBoxNode->SetRenderPass(P.skyBox)
		.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, computeWriteLayout })
		.After(geometryNode, combinIndirectLightingNode)
		.Before(lightDrawNode, opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil ,computeReadLayout });

	rayTraceGeneralNode->SetRenderPass(P.rayTraceGeneral);

	rayTraceReflectNode->SetRenderPass(P.rayTraceReflect)
		.Input(
			ResourceData{ gPosition, computeReadLayout }, ResourceData{ gNormal, computeReadLayout }, ResourceData{ gAlbedoOpacity, computeReadLayout },
			ResourceData{ gMetallicRoughness, computeReadLayout }, ResourceData{ atlasShadowMap, computeReadLayout }, ResourceData{ ssaoOutPut,computeReadLayout },
			ResourceData{ gMotionVector, computeReadLayout }
		)
		.Temp(
			ResourceData{ rtLowRes("rayTraceReflect_Temp1"), computeWriteLayout },
			ResourceData{ rtLowRes("rayTraceReflect_Temp2"), computeWriteLayout },
			ResourceData{ rtLowRes("rayTraceReflect_Temp3"), computeWriteLayout },
			ResourceData{ rtLowRes("rayTraceReflect_Temp4"), computeWriteLayout },
			ResourceData{ rtLowRes("rayTraceReflect_Temp5"), computeWriteLayout },		// 空域滤波结果，上采样的输入
			ResourceData{ rtLowRes("rayTraceReflect_HitMotion"), computeWriteLayout },	// 第一次反弹命中点的运动
			// Temp 6：第一次反弹命中物体 ID（可选信号，软硬光追都写；软件没有命中运动但一样写它）
			ResourceData{ resbuilder.CreateTexture(rtLowResWidth, rtLowResHeight, GeometryPass::GetEntityIdFormat(), vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "rayTraceReflect_HitEntityId"), computeWriteLayout }
		)
		.Output(ResourceData{ rayTraceReflect_Output, computeWriteLayout })
		.Persistent(
			ResourceData{ rtLowRes("rayTraceReflect_historyColorTexture"), computeReadLayout },
			ResourceData{ rtLowRes("rayTraceReflect_historyMomentTexture"), computeReadLayout },
			// 上一帧的 G-Buffer（Persistent 2 ~ 4）
			ResourceData{ gPositionHistory, computeReadLayout },
			ResourceData{ gNormalHistory, computeReadLayout },
			ResourceData{ gDepthStencilHistory, computeReadLayout },
			// Persistent 5：命中物体 ID 的历史（与 Temp 6 配对，本 Pass 自己手动拷贝，不走 IndirectSignalDenoiser）
			ResourceData{ resbuilder.CreateTexture(rtLowResWidth, rtLowResHeight, GeometryPass::GetEntityIdFormat(), vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "rayTraceReflect_HitEntityIdHistory"), computeReadLayout }
		)
		.After(atmospherePreCalculateNode, skyboxPreCalculateNode, iblPreCalculateNode, lightingShadowDepthNode, geometryNode, rayTraceGeneralNode)
		.Before(opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil, computeReadLayout });
	if (gEntityId)
	{
		rayTraceReflectNode->Input(ResourceData{ *gEntityId, computeReadLayout });					// Input 7：当前帧表面物体 ID
		rayTraceReflectNode->Persistent(ResourceData{ *gEntityIdHistory, computeReadLayout });			// Persistent 6：上一帧表面物体 ID
	}

	rayTraceGINode->SetRenderPass(P.rayTraceGI)
		.Input(
			ResourceData{ gPosition, computeReadLayout }, ResourceData{ gNormal, computeReadLayout }, ResourceData{ gAlbedoOpacity,computeReadLayout },
			ResourceData{ gMetallicRoughness, computeReadLayout }, ResourceData{ atlasShadowMap, computeReadLayout }, ResourceData{ ssaoOutPut, computeReadLayout },
			ResourceData{ gMotionVector, computeReadLayout }
		)
		.Temp(
			ResourceData{ rtLowRes("rayTraceGI_Temp1"), computeWriteLayout },
			ResourceData{ rtLowRes("rayTraceGI_Temp2"), computeWriteLayout },
			ResourceData{ rtLowRes("rayTraceGI_Temp3"), computeWriteLayout },
			ResourceData{ rtLowRes("rayTraceGI_Temp4"), computeWriteLayout },
			ResourceData{ rtLowRes("rayTraceGI_Temp5"), computeWriteLayout }		// 空域滤波结果，上采样的输入
			// RTGI 现在是纯漫反射光追GI，只有这一路（Temp 0 ~ 4），不再有镜面通道
		)
		.Output(ResourceData{ rayTraceGI_Output, computeWriteLayout })
		.Persistent(
			ResourceData{ rtLowRes("rayTraceGI_historyColorTexture"), computeReadLayout },
			ResourceData{ rtLowRes("rayTraceGI_historyMomentTexture"), computeReadLayout },
			// 上一帧的 G-Buffer（Persistent 2 ~ 4）
			ResourceData{ gPositionHistory, computeReadLayout },
			ResourceData{ gNormalHistory, computeReadLayout },
			ResourceData{ gDepthStencilHistory, computeReadLayout }
		)
		.After(atmospherePreCalculateNode, skyboxPreCalculateNode, iblPreCalculateNode, lightingShadowDepthNode, geometryNode, rayTraceGeneralNode)
		.Before(opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil, computeReadLayout });
	if (gEntityId)
	{
		rayTraceGINode->Input(ResourceData{ *gEntityId, computeReadLayout });					// Input 7：当前帧表面物体 ID
		rayTraceGINode->Persistent(ResourceData{ *gEntityIdHistory, computeReadLayout });		// Persistent 5：上一帧表面物体 ID
	}

	ssrNode->SetRenderPass(P.ssr)
		.Input(
			ResourceData{ gPosition, computeReadLayout }, ResourceData{ gNormal, computeReadLayout }, ResourceData{ gAlbedoOpacity,computeReadLayout },
			ResourceData{ gMetallicRoughness, computeReadLayout }, ResourceData{ atlasShadowMap, computeReadLayout }, ResourceData{ ssaoOutPut, computeReadLayout },
			ResourceData{ gMotionVector, computeReadLayout },
			ResourceData{ hzbMinDepthMap, computeReadLayout },
			ResourceData{ lightingWithGI, computeReadLayout }
		)
		.Temp(
			ResourceData{ ssLowRes("ssrPass_temp1"), computeWriteLayout },
			ResourceData{ ssLowRes("ssrPass_temp2"), computeWriteLayout },
			ResourceData{ ssLowRes("ssrPass_temp3"), computeWriteLayout },
			ResourceData{ ssLowRes("ssrPass_temp4"), computeWriteLayout },
			ResourceData{ ssLowRes("ssrPass_temp5"), computeWriteLayout }		// 空域滤波结果（已去调制），乘回反射率后写输出
		)
		.Output(ResourceData{ ssr_Output, computeWriteLayout })
		.Persistent(
			ResourceData{ ssLowRes("ssrPass_historyColorTexture"), computeReadLayout },
			ResourceData{ ssLowRes("ssrPass_historyMomentTexture"), computeReadLayout },
			// 上一帧的 G-Buffer（Persistent 2 ~ 4）
			ResourceData{ gPositionHistory, computeReadLayout },
			ResourceData{ gNormalHistory, computeReadLayout },
			ResourceData{ gDepthStencilHistory, computeReadLayout }
		)
		.After(atmospherePreCalculateNode, skyboxPreCalculateNode, iblPreCalculateNode, geometryNode, lightingWithGINode)
		.Before(opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil, computeReadLayout });

	ssgiNode->SetRenderPass(P.ssgi)
		.Input(
			ResourceData{ gPosition, computeReadLayout }, ResourceData{ gNormal, computeReadLayout }, ResourceData{ gAlbedoOpacity,computeReadLayout },
			ResourceData{ gMetallicRoughness, computeReadLayout }, ResourceData{ atlasShadowMap, computeReadLayout }, ResourceData{ ssaoOutPut, computeReadLayout },
			ResourceData{ gMotionVector, computeReadLayout },
			ResourceData{ hzbMinDepthMap, computeReadLayout },
			ResourceData{ ssaoOutPut, computeReadLayout },
			ResourceData{ lightingWithGI, computeReadLayout }
		)
		.Temp(
			ResourceData{ ssLowRes("ssgiPass_temp1"), computeWriteLayout },
			ResourceData{ ssLowRes("ssgiPass_temp2"), computeWriteLayout },
			ResourceData{ ssLowRes("ssgiPass_temp3"), computeWriteLayout },
			ResourceData{ ssLowRes("ssgiPass_temp4"), computeWriteLayout },
			ResourceData{ ssLowRes("ssgiPass_temp5"), computeWriteLayout }		// 漫反射空域滤波结果
			// SSGI 现在是纯漫反射屏幕空间GI，只有这一路（Temp 0 ~ 4），不再有镜面通道
		)
		.Output(ResourceData{ ssgi_Output, computeWriteLayout })
		.Persistent(
			ResourceData{ ssLowRes("ssgiPass_historyColorTexture"), computeReadLayout },
			ResourceData{ ssLowRes("ssgiPass_historyMomentTexture"), computeReadLayout },
			// 上一帧的 G-Buffer（Persistent 2 ~ 4）
			ResourceData{ gPositionHistory, computeReadLayout },
			ResourceData{ gNormalHistory, computeReadLayout },
			ResourceData{ gDepthStencilHistory, computeReadLayout }
		)
		.After(atmospherePreCalculateNode, skyboxPreCalculateNode, iblPreCalculateNode, geometryNode, lightingWithGINode)
		.Before(opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil, computeReadLayout });

	// 先清零本帧的重置列表（probeData / probeStats），再光追；多次反弹读的是图集里上一帧的结果
	ddgiUpdateNode->SetRenderPass(P.ddgiUpdate)
		.Input(ResourceData{ atlasShadowMap, computeReadLayout })
		.Output(ResourceData{ ddgiRayData, computeWriteLayout })
		.Persistent(
			ResourceData{ ddgiIrradianceAtlas, computeReadLayout },
			ResourceData{ ddgiDepthAtlas, computeReadLayout },
			ResourceData{ ddgiProbeData, computeWriteLayout },
			ResourceData{ ddgiProbeStats, computeWriteLayout }
		)
		.After(atmospherePreCalculateNode, skyboxPreCalculateNode, iblPreCalculateNode, lightingShadowDepthNode, rayTraceGeneralNode)
		.Before(ddgiBlendNode);

	// 原地更新：只读写更新列表里的探针
	ddgiBlendNode->SetRenderPass(P.ddgiBlend)
		.Input(ResourceData{ ddgiRayData, computeReadLayout })
		.Persistent(
			ResourceData{ ddgiIrradianceAtlas, computeWriteLayout },
			ResourceData{ ddgiDepthAtlas, computeWriteLayout },
			ResourceData{ ddgiProbeData, computeWriteLayout },
			ResourceData{ ddgiProbeStats, computeWriteLayout }
		)
		.After(ddgiUpdateNode)
		.Before(ddgiApplyNode);

	ddgiApplyNode->SetRenderPass(P.ddgiApply)
		.Input(
			ResourceData{ gPosition, computeReadLayout },
			ResourceData{ gNormal, computeReadLayout },
			ResourceData{ gAlbedoOpacity, computeReadLayout },
			ResourceData{ ssaoOutPut, computeReadLayout },
			ResourceData{ gMetallicRoughness, computeReadLayout }
		)
		.Persistent(
			ResourceData{ ddgiIrradianceAtlas, computeReadLayout },
			ResourceData{ ddgiDepthAtlas, computeReadLayout },
			ResourceData{ ddgiProbeData, computeReadLayout }
		)
		.Output(ResourceData{ ddgi_Output, computeWriteLayout })
		.After(geometryNode, ssaoNode, ddgiBlendNode, iblPreCalculateNode)
		.Before(opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil, computeReadLayout });

	{

		// GI 分支仅选择 DDGI / RTGI 的互斥结果。SSGI 独立读取 lightingWithGI，最后单独合成。
		giCombinNode->SetRenderPass(P.giCombin)
			.InputOption(
				ResourceData{ ddgi_Output, computeReadLayout },
				ResourceData{ rayTraceGI_Output, computeReadLayout }
			)
			.Output(ResourceData{ GI_Output, computeWriteLayout })
			.After(ddgiApplyNode, rayTraceGINode)
			.Before(opaqueFence);

		lightingWithGINode->SetRenderPass(P.lightingWithGI)
			.Input(ResourceData{ GI_Output, computeReadLayout })
			.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, computeReadLayout })
			.Output(ResourceData{ lightingWithGI, computeWriteLayout })
			.After(lightingNode, giCombinNode)
			.Before(opaqueFence);

		// 最终合成直接写回 Ext：lightingWithGI + SSGI + SSR + RTR，保留 lightingWithGI 的 alpha。
		combinIndirectLightingNode->SetRenderPass(P.combinIndirectLighting)
			.Input(ResourceData{ lightingWithGI, computeReadLayout })
			.InputOption(ResourceData{ ssgi_Output, computeReadLayout }, ResourceData{ ssr_Output, computeReadLayout }, ResourceData{ rayTraceReflect_Output, computeReadLayout }, ResourceData{ rayTraceGI_Output, computeReadLayout })
			.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, computeWriteLayout })
			.After(lightingWithGINode, ssgiNode, ssrNode, rayTraceReflectNode)
			.Before(opaqueFence);
	}

	lightDrawNode->SetRenderPass(P.lightDraw)
		.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, graphicsWriteLayout })
		.After(combinIndirectLightingNode)
		.Before(opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil, graphicsWriteLayout });

	ddgiProbeDrawNode->SetRenderPass(P.ddgiProbeDraw)
		.Persistent(
			ResourceData{ ddgiIrradianceAtlas, graphicsReadLayout },
			ResourceData{ ddgiDepthAtlas, graphicsReadLayout },
			ResourceData{ ddgiProbeData, graphicsReadLayout }
		)
		.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, graphicsWriteLayout })
		.After(combinIndirectLightingNode, lightDrawNode, ddgiBlendNode)
		.Before(opaqueFence)
		.FrameLocal(ResourceData{ gDepthStencil, graphicsWriteLayout });

	{
		// 散射链路（VolumeLut 散射步进 → TAA → Gauss）跑半分辨率，像素数与步进开销降到 1/4；
		// 透射率按每个全分辨率像素自己的深度独立计算，保证物体/天空边缘准确。
		auto scatterResolution = glm::u32vec2(std::max(1u, width / 2), std::max(1u, height / 2));
		auto fullResolution = glm::u32vec2(width, height);
		// 线性过滤：TAAFilter 的历史纹理会按 historyUV（带小数偏移）双线性采样；
		// VolumeCombine 用 scatterDepth 做深度感知双边上采样，避免物体像素采到「追踪天空」的散射。
		// 与主画面 _taaHistoryColor 的 eLinear 保持一致，避免体积历史重投影吸附到整纹素。
		auto scatterColorRes = resbuilder.CreateTexture(scatterResolution, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eLinear, vk::SamplerAddressMode::eClampToEdge, "");
		// 半分辨率散射纹素实际使用的终点深度（原始非线性深度）：Combine 双边上采样据此剔除「追踪天空」的散射
		auto scatterDepthRes = resbuilder.CreateTexture(scatterResolution, vk::Format::eR32Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "");
		auto tramsmittanceRes = resbuilder.CreateTexture(fullResolution, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "");

		// Lut 和 Combine 之间传递的四张图
		auto volumeScatterColor = resbuilder.CreateTexture(scatterColorRes, "volumeLutNode_ScatterColor");
		auto volumeTramsmittance = resbuilder.CreateTexture(tramsmittanceRes, "volumeLutNode_Tramsmittance");
		auto volumeGaussScatterColor = resbuilder.CreateTexture(scatterColorRes, "volumeLutNode_GaussScatterColor");
		auto volumeScatterDepth = resbuilder.CreateTexture(scatterDepthRes, "volumeLutNode_ScatterDepth");

		volumeLutNode->SetRenderPass(P.volumeLut)
			.Input(
				ResourceData{ gPosition, computeReadLayout }, ResourceData{ gNormal, computeReadLayout },
				ResourceData{ atlasShadowMap, computeReadLayout },
				ResourceData{ gMotionVector, computeReadLayout }
			)
			.Output(
				ResourceData{ volumeScatterColor, computeWriteLayout },
				ResourceData{ volumeTramsmittance, computeWriteLayout },
				ResourceData{ volumeGaussScatterColor, computeReadLayout },
				ResourceData{ volumeScatterDepth, computeWriteLayout }
			)
			.Temp(ResourceData{ resbuilder.CreateTexture(scatterColorRes, "volumeLutNode_TAAScatterColorTexture"), computeReadLayout })
			.Persistent(
				ResourceData{ resbuilder.CreateTexture(scatterColorRes, "volumeLutNode_HistoryScatterColorTexture"), computeReadLayout },
				// 上一帧的 G-Buffer（Persistent 1 ~ 3）
				ResourceData{ gPositionHistory, computeReadLayout },
				ResourceData{ gNormalHistory, computeReadLayout },
				ResourceData{ gDepthStencilHistory, computeReadLayout }
			)
			.FrameLocal(ResourceData{ gDepthStencil, computeReadLayout })
			.After(atmospherePreCalculateNode, skyIblDiffusePreCalculateNode, lightingShadowDepthNode, geometryNode)
			.Before(volumeCombineNode);

		volumeCombineNode->SetRenderPass(P.volumeCombine)
			.Input(
				ResourceData{ volumeScatterColor, computeReadLayout },
				ResourceData{ volumeTramsmittance, computeReadLayout },
				ResourceData{ volumeGaussScatterColor, computeReadLayout },
				ResourceData{ volumeScatterDepth, computeReadLayout }
			)
			.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, computeWriteLayout })
			.Temp(ResourceData{ resbuilder.CreateTexture(sceneColorBuffer, "volumeCombineNode_TempSceneColor"), computeWriteLayout })
			.FrameLocal(ResourceData{ gDepthStencil, computeReadLayout })
			.After(opaqueFence, volumeLutNode)
			.Before(transprantFence);
	}

	// 把本帧的 gPosition / gNormal / gDepthStencil 拷进历史，同时导出 TAA 需要的当前帧 G-Buffer
	gBufferHistoryCopyNode->SetRenderPass(P.gBufferHistoryCopy)
		.Input(
			ResourceData{ gPosition, transferReadLayout },
			ResourceData{ gNormal, transferReadLayout },
			ResourceData{ gMotionVector, transferReadLayout }
		)
		.Persistent(
			ResourceData{ gPositionHistory, transferWriteLayout },
			ResourceData{ gNormalHistory, transferWriteLayout },
			ResourceData{ gDepthStencilHistory, transferWriteLayout }
		)
		.External(
			ExternalResourceData{ Ext_TAAGPosition, transferWriteLayout },
			ExternalResourceData{ Ext_TAAGDepthStencil, transferWriteLayout },
			ExternalResourceData{ Ext_TAAGMotionVector, transferWriteLayout }
		)
		.After(opaqueFence, volumeLutNode)
		.FrameLocal(ResourceData{ gDepthStencil, transferReadLayout });
	if (gEntityId)
	{
		gBufferHistoryCopyNode->Input(ResourceData{ *gEntityId, transferReadLayout });				// Input 3
		gBufferHistoryCopyNode->Persistent(ResourceData{ *gEntityIdHistory, transferWriteLayout });	// Persistent 3
	}

	transparentNode->SetRenderPass(P.transparent)
		.Input(ResourceData{ atlasShadowMap, graphicsReadLayout })
		.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, graphicsWriteLayout })
		.After(opaqueFence, volumeCombineNode)
		.Before(effectNode, transprantFence)
		.Temp(
			ResourceData{ resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "transparentNode_oitAccum"), graphicsWriteLayout },
			ResourceData{ resbuilder.CreateTexture(width, height, vk::Format::eR16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "transparentNode_oitReveal"), graphicsWriteLayout }
		)
		.FrameLocal(ResourceData{ gDepthStencil, graphicsWriteLayout });

	effectNode->SetRenderPass(P.effect)
		.External(ExternalResourceData{ Ext_RenderTargetColorBuffer, graphicsWriteLayout })
		.After(opaqueFence, volumeCombineNode, transparentNode)
		.Before(transprantFence)
		.Temp(
			ResourceData{ resbuilder.CreateTexture(width, height, vk::Format::eR16G16B16A16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "effectNode_oitAccum"), graphicsWriteLayout },
			ResourceData{ resbuilder.CreateTexture(width, height, vk::Format::eR16Sfloat, vk::Filter::eNearest, vk::SamplerAddressMode::eClampToEdge, "effectNode_oitReveal"), graphicsWriteLayout }
		)
		.FrameLocal(ResourceData{ gDepthStencil, graphicsWriteLayout });

	// 编辑器拾取：几何之后读实体 ID 缓冲和 gPosition。只有编辑器提交了请求的那一帧真正执行（见 EditorPickPass）。
	// 两张图都按 computeReadLayout 读：gPosition 同时有 SSAO / 光照等读者，渲染图不给同一资源的多个读者排序，布局必须一致
	RenderGraph::PassNode* editorPickNode = nullptr;
	if (gEntityId && P.editorPick)
	{
		editorPickNode = _sceneRenderGraph->AddNode("editorPickNode");
		editorPickNode->SetRenderPass(P.editorPick)
			.Input(ResourceData{ *gEntityId, computeReadLayout })
			.Input(ResourceData{ gPosition, computeReadLayout })
			.After(geometryNode);
	}

	// 编辑器选中遮罩：几何（含蒙皮）之后，读实体 ID 缓冲判断可见性。排在拾取之后：两者都要切实体 ID 缓冲的布局，不能并行
	if (gEntityId && P.editorSelectionMask)
	{
		auto Ext_EditorSelectionMask = _sceneRenderGraph->CreateExternalTexture(Ext_EditorSelectionMask_Name);
		auto editorSelectionMaskNode = _sceneRenderGraph->AddNode("editorSelectionMaskNode");
		editorSelectionMaskNode->SetRenderPass(P.editorSelectionMask)
			.Input(ResourceData{ *gEntityId, graphicsReadLayout })
			.External(ExternalResourceData{ Ext_EditorSelectionMask, graphicsWriteLayout })
			.After(geometryNode);
		if (editorPickNode)
			editorSelectionMaskNode->After(editorPickNode);
	}

	_sceneRenderGraph->Compile();

	if (oldGraph)
	{
		const uint32_t inherited = _sceneRenderGraph->InheritPersistentResources(*oldGraph);
		oldGraph.reset();
		std::cout << std::format("[ Renderer ] 渲染图按 {}x{} 重建，沿用 {} 个尺寸无关的持久资源\n", width, height, inherited);
	}
	// 尺寸相关的资源（含时域历史）都是新分配的：通知各 Pass 清历史
	if (rebuild)
		P.ForEach([&](RenderPassBase& pass) { pass.OnResize(width, height); });
}

void VKRenderer3D::OnDispatch(FrameJob& job, const FrameJob* prev, uint32_t stageIndex)
{
	auto data = std::make_shared<Frame3DData>();
	auto& state = *job.state;

	state.option = _option;
	data->renderTarget = _renderTargets[job.flightIndex % _renderTargets.size()];

	state.curFrameSkinnedData = std::make_shared<FrameHistoryData>();
	state.preFrameSkinnedData = prev ? prev->state->curFrameSkinnedData : nullptr;

	data->skipScene = !_sceneRenderEnabled.load(std::memory_order_acquire);

	// 相机历史只跟真正画过场景的帧走，3D 关闭的帧不参与
	if (!data->skipScene)
		ResolveFrameHistory(state, *data);

	// 编辑器选中：这一帧用的快照（遮罩 Pass 和描边 Pass 读同一份）。没选东西时为空，两个 Pass 都跳过
	state.editorSelection.reset();
	if (GlobalConfig::EditorViewportFeatures && !data->skipScene)
	{
		auto selection = _editorViewportChannel->GetSelection();
		if (selection && !selection->Empty())
		{
			auto frameSelection = std::make_shared<EditorFrameSelection>();
			frameSelection->selection = std::move(selection);
			frameSelection->style = _editorViewportChannel->GetStyle();
			state.editorSelection = std::move(frameSelection);
		}
	}

	job.stageData[stageIndex] = std::move(data);
}

// 每帧固定 8 段，顺序是：
//   1 SetupRenderState   2 SetupIndirectDrawData   3 PreCalculate   4 Skinned   5 预计算 + 蒙皮的提交
//   6 清中间目标          7 SceneRenderGraph        8 后处理（Combin / Bloom / PostProcess → 最终画面）+ 收尾
// 3D 关闭时各段照样进出（空段），只在第 8 段把最终画面清黑。
// 要加段、减段，或者让某一段按条件跳过，都会让前后帧的段对不上号（见 VKFramePipeline.h）。
void VKRenderer3D::Execute(FrameJob& job, uint32_t stageIndex)
{
	auto* data = job.GetStageData<Frame3DData>(stageIndex);
	auto& state = job.state;
	if (!data || !state || !job.sync)
		return;

	auto& sync = *job.sync;
	RenderFrameProfile* profile = job.Profile();
	const bool skip = data->skipScene;
	auto& renderTarget = data->renderTarget;

	{
		FlightSync::ProgressScope syncScope(sync);
		RenderProfileScope scope(profile, RenderProfileStep::SetupRenderState);
		if (!skip)
			SetupRenderState(*state, *data);
	}

	{
		FlightSync::ProgressScope syncScope(sync);
		RenderProfileScope scope(profile, RenderProfileStep::UpdateShadowAtlas);
		if (!skip)
			UpdateShadowAtlas(*state);
	}

	{
		FlightSync::ProgressScope syncScope(sync);
		RenderProfileScope scope(profile, RenderProfileStep::UpdateLODLevels);
		if (!skip)
			UpdateLODLevels(*state);
	}

	{
		FlightSync::ProgressScope syncScope(sync);
		RenderProfileScope scope(profile, RenderProfileStep::SetupIndirectDrawData);
		if (!skip)
			SetupIndirectDrawData(state);
	}

	{
		std::shared_ptr<VKWrapper::VKCommandBuffer> cmd;
		if (!skip)
			cmd = VKCONTEXT->GetCommandBuffer();

		{
			FlightSync::ProgressScope syncScope(sync);
			RenderProfileScope scope(profile, RenderProfileStep::PreCalculate);
			if (!skip)
				_preCalculatePass->Execute(cmd, *state);
		}

		{
			FlightSync::ProgressScope syncScope(sync);
			RenderProfileScope scope(profile, RenderProfileStep::Skinned);
			if (!skip)
				_skinnedPass->Execute(cmd, *state);
		}

		{
			FlightSync::ProgressScope syncScope(sync);
			RenderProfileScope scope(profile, RenderProfileStep::PreSubmit);
			if (!skip)
			{
				ClearColorTexture(cmd, renderTarget->sceneColorBuffer, vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 1.0f });
				ClearColorTexture(cmd, renderTarget->firstPersonColorBuffer, vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 0.0f });
				cmd->SubmitNowAndWait();
			}
		}
	}

	{
		FlightSync::ProgressScope syncScope(sync);
		RenderProfileScope scope(profile, RenderProfileStep::SceneGraph);
		if (!skip)
		{
			std::unordered_map<std::string, std::shared_ptr<Texture2D>> externalResources = {
				{ Ext_RenderTargetColorBuffer_Name, renderTarget->sceneColorBuffer },
				{ Ext_TAAGPosition_Name, renderTarget->taaGPosition },
				{ Ext_TAAGDepthStencil_Name, renderTarget->taaGDepthStencil },
				{ Ext_TAAGMotionVector_Name, renderTarget->taaGMotionVector }
			};
			if (renderTarget->editorSelectionMask)
				externalResources.emplace(Ext_EditorSelectionMask_Name, renderTarget->editorSelectionMask);
			_sceneRenderGraph->Execute(state, externalResources);
		}
	}

	// 后处理：Combin / Bloom / PostProcess 这几个 Pass 各帧共用，放进同一段，同一时间只有一帧在用。
	// Finish 也并在这一段里：只记一下 EV100
	{
		FlightSync::ProgressScope syncScope(sync);
		if (skip)
		{
			auto cmd = VKCONTEXT->GetCommandBuffer();
			ClearColorTexture(cmd, job.finalColor, vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 1.0f });
			cmd->SubmitNowAndWait();
		}
		else
		{
			{
				RenderProfileScope scope(profile, RenderProfileStep::Combin);
				_combinPass->Draw(renderTarget->combinColorBuffer, renderTarget->combinBrightColorBuffer,
					{ renderTarget->sceneColorBuffer ,renderTarget->firstPersonColorBuffer }, state->option.bloomParams.threshold);
			}

			// 主画面 TAA：Combin 之后、AutoExposure 之前的线性 HDR 空间累积。
			// 历史颜色与上一帧 G-Buffer 单份跨帧持久，与 _cameraCache 的「上一帧」语义对应。
			std::shared_ptr<Texture2D> hdrColor = renderTarget->combinColorBuffer;
			const bool taaEnabled = state->option.antiAliasingMode == Scene3DRenderOption::AntiAliasingMode::TAA
				&& _taaFilter && _taaHistoryColor && _taaPrevGDepthStencil;
			if (taaEnabled)
			{
				auto cmd = VKCONTEXT->GetCommandBuffer();
				if (_taaHistoryValid)
				{
					// 历史有效性由「3x3 颜色 AABB + clipError 降权 + 深度消隐」负责（见 TAAFilter.comp）：
					// 法线 / 世界坐标 / 深度相等这类几何一致性硬门控已移除（两帧 jitter 亚像素错位会在轮廓和远景整片误拒）；
					// 深度消隐用上一帧 3x3 邻域视深范围做软判定，不再对轮廓二值跳过。
					// 参数来自 RenderOption::taaParams（后处理面板 → 抗锯齿 → TAA 时可调）。
					const auto& taa = state->option.taaParams;
					TAAFilter::Params params{
						 .historyWeight = taa.historyWeight,
						 .motionWeightScale = taa.motionWeightScale,
						 .depthRelTolerance = taa.depthRelTolerance,
						 .depthSlopeTolerance = taa.depthSlopeTolerance,
						 .clipDecayStrength = taa.clipDecayStrength
					};
					_taaFilter->Execute(cmd,
						renderTarget->combinColorBuffer, _taaHistoryColor,
						renderTarget->taaGPosition, renderTarget->taaGDepthStencil,
						renderTarget->taaGMotionVector, _taaPrevGDepthStencil,
						renderTarget->taaResolvedColor,
						params,
						state->camera.curUBO, state->camera.prevUBO
					);
					Texture2D::CopyTextureAsync(cmd, renderTarget->taaResolvedColor, _taaHistoryColor);
				}
				else
				{
					// 首帧/Resize/切模式：直接以当前帧作为历史，跳过滤波
					Texture2D::CopyTextureAsync(cmd, renderTarget->combinColorBuffer, renderTarget->taaResolvedColor);
					Texture2D::CopyTextureAsync(cmd, renderTarget->combinColorBuffer, _taaHistoryColor);
				}
				Texture2D::CopyTextureAsync(cmd, renderTarget->taaGDepthStencil, _taaPrevGDepthStencil);
				cmd->SubmitNowAndWait();
				hdrColor = renderTarget->taaResolvedColor;
				_taaHistoryValid = true;
			}
			else
			{
				_taaHistoryValid = false;
			}

			// 主流顺序是 TAA → Bloom：TAA 模式下亮部提取改读解算后的颜色，
			// 原来亮部来自每帧带 jitter 的 Combin 原始输出，高亮 / 霓虹边缘的辉光会逐帧抖。
			if (taaEnabled && _brightExtractPass)
			{
				_brightExtractPass->Draw(renderTarget->combinColorBuffer, renderTarget->combinBrightColorBuffer,
					{ hdrColor }, state->option.bloomParams.threshold);
			}

			{
				RenderProfileScope scope(profile, RenderProfileStep::AutoExposure);
				_autoExposurePass->Process(
					hdrColor,
					renderTarget->autoExposureHistogram,
					renderTarget->localExposureLuminance,
					renderTarget->localExposureBilateralTemp,
					renderTarget->localExposureMap,
					renderTarget->localExposureMapIsNeutral,
					*state);
			}

			auto& option = state->option;
			if (option.flags.bloomOn)
			{
				RenderProfileScope scope(profile, RenderProfileStep::Bloom);
				_globalBloomPass->Draw(renderTarget->combinBrightColorBuffer, renderTarget->bloomMipBuffers);
			}

			{
				const auto aaMode = option.antiAliasingMode;
				const FxaaPass::Quality fxaaQuality = aaMode == Scene3DRenderOption::AntiAliasingMode::FXAAHigh ? FxaaPass::Quality::High : FxaaPass::Quality::Low;
				const bool fxaaEnabled = (aaMode == Scene3DRenderOption::AntiAliasingMode::FXAALow || aaMode == Scene3DRenderOption::AntiAliasingMode::FXAAHigh) && _fxaaPass && _fxaaPass->IsValid(fxaaQuality);
				const bool smaaEnabled = aaMode == Scene3DRenderOption::AntiAliasingMode::SMAA && _smaaPass && _smaaPass->IsValid();
				const bool aaEnabled = fxaaEnabled || smaaEnabled;
				const bool ldrNeedsCreate = aaEnabled
					&& (!renderTarget->ldrColorBuffer
						|| renderTarget->ldrColorBuffer->GetWidth() != scr_width
						|| renderTarget->ldrColorBuffer->GetHeight() != scr_height);
				if (ldrNeedsCreate)
				{
					const TextureConfig ldrConfig
					{
						.minFilter = vk::Filter::eLinear,
						.magFilter = vk::Filter::eLinear,
						.wrapU = vk::SamplerAddressMode::eClampToEdge,
						.wrapV = vk::SamplerAddressMode::eClampToEdge,
						.anisotropy = false,
						.gammaCorrection = false
					};
					renderTarget->ldrColorBuffer = std::make_shared<Texture2D>(scr_width, scr_height, vk::Format::eR8G8B8A8Unorm, ldrConfig);
				}

				{
					RenderProfileScope scope(profile, RenderProfileStep::PostProcess);
					_globalPostProcessPass->Draw(
						aaEnabled ? renderTarget->ldrColorBuffer : job.finalColor,
						hdrColor, renderTarget->bloomMipBuffers[0], renderTarget->localExposureMap,
						option.flags.bloomOn, option.flags.gammaOn, false,
						option.bloomParams.intensity,
						pow(2.0f, option.postProcessParams.EV100), option.postProcessParams.gamma
					);
					if (fxaaEnabled)
						_fxaaPass->Draw(job.finalColor, renderTarget->ldrColorBuffer, fxaaQuality);
					else if (smaaEnabled)
						_smaaPass->Draw(job.finalColor, renderTarget->ldrColorBuffer);
				}

				// 编辑器选中描边
				if (_editorOutlinePass && state->editorSelection && renderTarget->editorSelectionMask)
					_editorOutlinePass->Draw(job.finalColor, renderTarget->editorSelectionMask, *state->editorSelection);
			}
		}

		RenderProfileScope scope(profile, RenderProfileStep::Finish);
	}
}

camera_compData VKRenderer3D::BuildCameraCompData(const RenderState& state) const
{
	const auto& camera = state.camera;

	camera_compData cameraData{};
	cameraData.view = camera.view;
	cameraData.invView = glm::inverse(camera.view);
	glm::mat4 invTrans = glm::mat3(glm::transpose(cameraData.invView));
	cameraData.invTransViewRow1 = invTrans[0];
	cameraData.invTransViewRow2 = invTrans[1];
	cameraData.invTransViewRow3 = invTrans[2];
	cameraData.position = camera.position;
	cameraData.direction = camera.direction;
	cameraData.directionUp = camera.directionUp;
	cameraData.directionRight = camera.directionRight;
	cameraData.nearPlane = camera.nearPlane;
	cameraData.farPlane = camera.farPlane;
	cameraData.fov = camera.fov;

	// 未抖动矩阵：motion vector、HZB、TAA 历史权重等几何判定用它，保持稳定
	const glm::mat4 nonJitteredProjView = camera.projection * camera.view;
	cameraData.nonJitteredProjection = camera.projection;
	cameraData.invNonJitteredProjection = glm::inverse(camera.projection);
	cameraData.nonJitteredProjView = nonJitteredProjView;
	cameraData.invNonJitteredProjView = glm::inverse(nonJitteredProjView);

	// 抖动只加在投影矩阵的平移项 P[2][0]/[2][1]（NDC 偏移，与深度无关），
	// 并同步重算 projView / invProjection / invProjView 保持自洽。
	// view.z < 0、clip.w = -view.z，故 P[2][0] 取 -jitterNDC.x 使 NDC 偏移为 +jitterNDC.x。
	const bool taaEnabled = state.option.antiAliasingMode == Scene3DRenderOption::AntiAliasingMode::TAA;
	glm::vec2 jitterUV(0.0f);
	if (taaEnabled && scr_width > 0 && scr_height > 0)
	{
		const glm::vec2 jitterPx = TAAFilter::GetJitterPixels(state.renderRecord.frameIndex);
		const glm::vec2 jitterNDC = jitterPx * 2.0f / glm::vec2(static_cast<float>(scr_width), static_cast<float>(scr_height));
		cameraData.projection = camera.projection;
		cameraData.projection[2][0] = -jitterNDC.x;
		cameraData.projection[2][1] = -jitterNDC.y;
		jitterUV = jitterNDC * 0.5f;
	}
	else
	{
		cameraData.projection = camera.projection;
	}
	cameraData.projView = cameraData.projection * cameraData.view;
	cameraData.invProjection = glm::inverse(cameraData.projection);
	cameraData.invProjView = glm::inverse(cameraData.projView);
	cameraData.jitterUV = glm::vec4(jitterUV, 0.0f, 0.0f);
	return cameraData;
}

void VKRenderer3D::ResolveFrameHistory(RenderState& state, Frame3DData& data)
{
	// 相机：prev 取上一张真正画过场景的帧，cur 取本帧
	data.cameraCurData = BuildCameraCompData(state);
	data.cameraPrevData = _cameraCacheValid ? _cameraCache : data.cameraCurData;
	_cameraCache = data.cameraCurData;
	_cameraCacheValid = true;

	// 第一人称变形同样按帧缓存：首帧没有上一帧就退化为当前值（零相机运动）
	state.camera.prevFirstPersonTransform = _firstPersonTransformCacheValid
		? _firstPersonTransformCache
		: state.camera.firstPersonTransform;
	_firstPersonTransformCache = state.camera.firstPersonTransform;
	_firstPersonTransformCacheValid = true;

	// 蒙皮重投影历史在构建 FrameData 时已经挂好（cur/preFrameSkinnedData），这里不用再管。

	auto& staticRenderData = state.objects.sceneStaticRenderData;
	auto& skinnedRenderData = state.objects.sceneSkinnedRenderData;
	const uint32_t frameIndex = state.renderRecord.frameIndex;

	// 同一物体可能被拆成多个 item（不透明/透明、多个 mesh），它们共享同一份 history，
	// 所以必须先把所有 item 的 prev 都解析完，再统一推进，否则后面的 item 会读到刚被推进的值。
	auto resolve = [](auto& items)
		{
			if (items.empty())
				return;

			std::for_each(
				std::execution::par_unseq,
				items.begin(),
				items.end(),
				[&](auto& item) {
					if (item.transformHistory)
					{
						const auto& history = *item.transformHistory;
						item.prevTransform = history.valid ? history.prevTransform : item.transform;// 第一次出现（或物体被剔除过几帧）时没有可用的 prev，退化成零运动
					}
				});
		};

	auto commit = [frameIndex](auto& items)
		{
			if (items.empty())
				return;

			for (auto& item : items)
			{
				if (item.transformHistory)
				{
					auto& history = *item.transformHistory;
					if (history.committedFrame != frameIndex) // 同一物体的多个 item 拿到的是同一个 transform，一帧推进一次就够
					{
						history.prevTransform = item.transform;
						history.valid = true;
						history.committedFrame = frameIndex;
					}
				}
			}
		};

	resolve(staticRenderData.opaqueOneSideItems);
	resolve(staticRenderData.opaqueTwoSideItems);
	resolve(staticRenderData.transparentOneSideItems);
	resolve(staticRenderData.transparentTwoSideItems);
	resolve(staticRenderData.opaqueOneSideFPItems);
	resolve(staticRenderData.opaqueTwoSideFPItems);
	resolve(staticRenderData.transparentOneSideFPItems);
	resolve(staticRenderData.transparentTwoSideFPItems);
	resolve(skinnedRenderData.opaqueOneSideItems);
	resolve(skinnedRenderData.opaqueTwoSideItems);
	resolve(skinnedRenderData.transparentOneSideItems);
	resolve(skinnedRenderData.transparentTwoSideItems);
	resolve(skinnedRenderData.opaqueOneSideFPItems);
	resolve(skinnedRenderData.opaqueTwoSideFPItems);
	resolve(skinnedRenderData.transparentOneSideFPItems);
	resolve(skinnedRenderData.transparentTwoSideFPItems);

	commit(staticRenderData.opaqueOneSideItems);
	commit(staticRenderData.opaqueTwoSideItems);
	commit(staticRenderData.transparentOneSideItems);
	commit(staticRenderData.transparentTwoSideItems);
	commit(staticRenderData.opaqueOneSideFPItems);
	commit(staticRenderData.opaqueTwoSideFPItems);
	commit(staticRenderData.transparentOneSideFPItems);
	commit(staticRenderData.transparentTwoSideFPItems);
	commit(skinnedRenderData.opaqueOneSideItems);
	commit(skinnedRenderData.opaqueTwoSideItems);
	commit(skinnedRenderData.transparentOneSideItems);
	commit(skinnedRenderData.transparentTwoSideItems);
	commit(skinnedRenderData.opaqueOneSideFPItems);
	commit(skinnedRenderData.opaqueTwoSideFPItems);
	commit(skinnedRenderData.transparentOneSideFPItems);
	commit(skinnedRenderData.transparentTwoSideFPItems);
}

void VKRenderer3D::SetupRenderState(RenderState& state, const Frame3DData& data)
{
	auto cmd = VKCONTEXT->GetCommandBuffer();

	state.camera.prevUBO = std::make_shared<UniformBlock>(sizeof(camera_compData));
	state.camera.curUBO = std::make_shared<UniformBlock>(sizeof(camera_compData));

	state.camera.prevUBO->WriteDataAsync(cmd, &data.cameraPrevData, sizeof(camera_compData));
	state.camera.curUBO->WriteDataAsync(cmd, &data.cameraCurData, sizeof(camera_compData));
	VKCONTEXT->SubmitCommandImmediatelyAndWait(cmd);

	state.framebuffer.width = scr_width;
	state.framebuffer.height = scr_height;
}

namespace
{
	// 阴影选级的阈值，单位是 shadow map 的 texel。
	// 比主视图的 1.5 px 宽：PCF/EVSM 本来就把阴影糊掉了几个 texel，2~3 texel 的几何误差
	// 在最终画面上看不出来，而多降一级省下的三角形是实打实的。
	constexpr float kShadowThresholdTexels = 2.5f;

	// 简化误差是在 mesh 局部空间算的，而距离是世界空间的。取 transform 三轴长度的最大值当
	// 缩放因子（比取行列式稳：非均匀缩放时行列式会被压小，该降级的地方就不降了）。
	float LodErrorScale(const glm::mat4& mat)
	{
		return std::max({ glm::length(glm::vec3(mat[0])),
						  glm::length(glm::vec3(mat[1])),
						  glm::length(glm::vec3(mat[2])) });
	}

	// 一组选级参数完全相同的 shadow map。选级只按「位置 + texel 密度」区分，点光源六面同组。
	// 组里记 viewDraws 的区间（first/count）而不是指针数组：区间要在 push 完才定，指针会失效。
	struct ShadowViewGroup
	{
		uint32_t first = 0;
		uint32_t count = 0;
		glm::vec3 lightPos = glm::vec3(0.0f);
		float ppwu = 0.0f;			// texel / 世界单位
		bool orthographic = false;	// 正交投影距离固定取 1
	};
}

void VKRenderer3D::UpdateShadowAtlas(RenderState& state)
{
	auto& lights = state.lights;

	// 图集每帧重建：id 从 0 开始按遍历顺序递增，不用维护"哪些 id 过期了"。
	// 初始尺寸沿用原来的设定（主图 256、面光图 512，面光上限 8192 以容纳 4096 面光源 + 其他面光）。
	lights.shadowAtlas = std::make_shared<AtlasMap>();
	lights.areaAtlas = std::make_shared<AtlasMap>(512, 512, 8192);

	auto& atlas = *lights.shadowAtlas;
	auto& areaAtlas = *lights.areaAtlas;

	// 相机没就绪时 fov / 近平面是退化值，投影矩阵会变成垃圾，此时不建级联也就没有阴影
	const bool canCascade = state.camera.fov > 1e-3f && state.camera.nearPlane > 0.0f
		&& state.camera.farPlane > state.camera.nearPlane;

	// ── 方向光：级联几何 + 子图分配一起做 ──
	// 级联几何（分割、光空间矩阵、包围球）原来在 LightShadowDepthPass 里算，但那边太晚：
	// LOD 选级要用包围球半径，而选级必须早于 SetupIndirectDrawData。所以整段挪到 update 阶段，
	// shadow pass 只负责画。
	for (auto& info : lights.dirLightInfos)
	{
		if (!info || !info->light || !info->light->GetCastShadow())
			continue;

		const auto& light = *info->light;
		const uint32_t cascadeLevel = std::max(1u, light.GetCascadeLevel());

		if (!canCascade)
		{
			info->cascades.clear();
			continue;
		}

		const float aspect = std::abs(state.camera.projection[1][1] / state.camera.projection[0][0]);
		const float nearPlane = state.camera.nearPlane;
		// 阴影距离和相机远平面分开：级联只在 [near, min(far, 阴影距离)] 内切分，
		// 远平面再大也不会把近处级联拉远。超出阴影距离的部分在 shader 里按无阴影处理
		const float shadowFar = std::max(std::min(state.camera.farPlane, light.GetShadowDistance()), nearPlane * 2.0f);

		const auto splits = CalculateCascadeSplit(state.camera.fov, aspect, nearPlane, shadowFar, cascadeLevel, light.GetCascadeSplitLambda());

		// 先按级联数建好槽位（shadowDraw 挂在 cascadeData 上，UpdateLODLevels 要用），
		// 再逐个算几何、分配子图。分配失败就截断：后面的级联这一帧不画。
		info->cascades.resize(splits.size());
		for (uint32_t i = 0; i < uint32_t(info->cascades.size()); ++i)
		{
			auto& cascade = info->cascades[i];
			cascade.lightSpaceMatrix = light.GetLightSpaceMatrixWithFrustumCorners(
				splits[i].projection, state.camera.view, &cascade.center, &cascade.radius);
			cascade.cascadePlaneDistance = splits[i].farPlane;

			uint32_t id = 0;
			const uint32_t size = light.GetCascadeTileSize(i);
			if (!atlas.AllocateSpace(size, size, id))
			{
				info->cascades.resize(i);
				break;
			}
			cascade.id = id;
		}
	}

	// ── 聚光灯：一张 ──
	for (auto& info : lights.spotLightInfos)
	{
		if (!info || !info->light || !info->light->GetCastShadow())
			continue;

		uint32_t id = 0;
		const uint32_t size = std::max(1u, info->light->GetShadowMapSize());
		if (!atlas.AllocateSpace(size, size, id))
			continue;

		if (!info->atlas)
			info->atlas = std::make_shared<SpotLightInfo::Atlas>();
		info->atlas->id = id;
	}

	// ── 点光源：六面各一张，未分到的那面标记出来（后面的 PreRecord 会跳过它） ──
	for (auto& info : lights.pointLightInfos)
	{
		if (!info || !info->light || !info->light->GetCastShadow())
			continue;

		const uint32_t size = std::max(1u, info->light->GetShadowMapSize());
		if (!info->atlas)
			info->atlas = std::make_shared<PointLightInfo::Atlas>();

		for (uint32_t face = 0; face < uint32_t(std::size(info->atlas->ids)); ++face)
		{
			uint32_t id = 0;
			info->atlas->enable[face] = atlas.AllocateSpace(size, size, id);
			if (info->atlas->enable[face])
				info->atlas->ids[face] = id;
		}
	}

	// ── 面光源：虚拟聚光灯视锥只占一块矩形，分到 areaAtlas（不占主图） ──
	for (auto& info : lights.areaLightInfos)
	{
		if (!info || !info->light || !info->light->GetCastShadow())
			continue;

		uint32_t id = 0;
		const uint32_t size = std::max(1u, info->light->GetShadowMapSize());
		if (!areaAtlas.AllocateSpace(size, size, id))
		{
			// 图集每帧重建且 id 从 0 递增：不清掉旧 id 可能命中本帧另一盏灯的矩形
			info->atlas.reset();
			continue;
		}

		if (!info->atlas)
			info->atlas = std::make_shared<AreaLightInfo::Atlas>();
		info->atlas->id = id;
	}
}

void VKRenderer3D::UpdateLODLevels(RenderState& state)
{
	// pixelsPerWorldUnit = 屏幕高度 / (2 tan(fovY/2))：1 世界单位在距离 1 处占多少像素。
	// 相机参数还没就绪（height/fov 为 0）时不选级，全部保持 0 级，等价于没有 LOD。
	const bool canSelect = state.framebuffer.height > 0 && state.camera.fov > 1e-3f;
	const float pixelsPerWorldUnit = canSelect
		? float(state.framebuffer.height) / (2.0f * std::tan(glm::radians(state.camera.fov) * 0.5f))
		: 0.0f;

	const glm::vec3 camPos = state.camera.position;

	auto& sceneStatic = state.objects.sceneStaticRenderData;
	auto& opaqueOneSideItems = sceneStatic.opaqueOneSideItems;
	auto& opaqueTwoSideItems = sceneStatic.opaqueTwoSideItems;
	auto& transparentOneSideItems = sceneStatic.transparentOneSideItems;
	auto& transparentTwoSideItems = sceneStatic.transparentTwoSideItems;

	// 主视图和阴影共用同一条选级公式，只有 ppwu、距离、阈值不同
	auto levelOf = [](const std::shared_ptr<StaticMeshLOD>& lod, float ppwu, float distance,
		float errorScale, float thresholdPixels) -> uint8_t
		{
			if (!lod || lod->Count() == 0 || ppwu <= 0.0f)
				return 0;

			const size_t level = SelectLOD(*lod, ppwu, distance, errorScale, thresholdPixels);
			return uint8_t(std::min<size_t>(level, 255));
		};

	// ── 先把这一帧所有 shadow map 的选级参数收齐 ──
	// 组 = 位置和 texel 密度都相同的几张图，一组只选一次级。点光源的六面正好是这样：同一个位置、
	// 同一个 ppwu，对同一个 item 必然选出同一级，算一次写六份就行 —— 光源一多，这里省得最多。
	auto& lights = state.lights;

	std::vector<ShadowViewDrawData*> viewDraws;		// 扁平存放，组里只记区间
	std::vector<ShadowViewGroup> groups;

	for (auto& info : lights.dirLightInfos)
	{
		if (!info || !info->light)
			continue;

		const auto& light = *info->light;

		for (uint32_t i = 0; i < uint32_t(info->cascades.size()); ++i)
		{
			auto& cascade = info->cascades[i];

			// radius 为 0 说明这一帧没算出有效视锥（相机没就绪），没有可选的图
			if (cascade.radius <= 0.0f)
			{
				cascade.shadowDraw.Clear();
				continue;
			}

			cascade.shadowDraw.oneSideItemLodLevels.resize(opaqueOneSideItems.size());
			cascade.shadowDraw.twoSideItemLodLevels.resize(opaqueTwoSideItems.size());

			// 每级的 tile 和 radius 都不同 → ppwu 不同 → 不能合并，一级一组
			groups.push_back({ uint32_t(viewDraws.size()), 1, glm::vec3(0.0f),
				float(light.GetCascadeTileSize(i)) / (2.0f * cascade.radius), true });
			viewDraws.push_back(&cascade.shadowDraw);
		}
	}

	for (auto& info : lights.spotLightInfos)
	{
		if (!info || !info->light || !info->atlas)
			continue;

		const auto& light = *info->light;
		const uint32_t tile = std::max(1u, light.GetShadowMapSize());

		// GetOuterCutOffAngle 是**半角**（度）：SpotLight::GetLightSpaceMatrix 里用的是
		// radians(angle * 2)，所以这里 tan(半角) 才是投影的半宽比例。
		const float halfAngle = glm::radians(std::max(light.GetOuterCutOffAngle(), 0.5f));

		info->shadowDraw.oneSideItemLodLevels.resize(opaqueOneSideItems.size());
		info->shadowDraw.twoSideItemLodLevels.resize(opaqueTwoSideItems.size());
		groups.push_back({ uint32_t(viewDraws.size()), 1, light.GetPosition(),
			float(tile) / (2.0f * std::tan(halfAngle)), false });
		viewDraws.push_back(&info->shadowDraw);
	}

	for (auto& info : lights.pointLightInfos)
	{
		if (!info || !info->light || !info->atlas)
			continue;

		const auto& light = *info->light;
		const uint32_t tile = std::max(1u, light.GetShadowMapSize());
		const uint32_t first = uint32_t(viewDraws.size());

		for (uint32_t face = 0; face < uint32_t(info->shadowDraw.size()); ++face)
		{
			if (!info->atlas->enable[face])
				continue;

			info->shadowDraw[face].oneSideItemLodLevels.resize(opaqueOneSideItems.size());
			info->shadowDraw[face].twoSideItemLodLevels.resize(opaqueTwoSideItems.size());
			viewDraws.push_back(&info->shadowDraw[face]);
		}

		// 立方体面是 90 度视锥：2 * tan(45°) = 2，所以 ppwu 就是 tile / 2
		if (const uint32_t count = uint32_t(viewDraws.size()) - first; count > 0)
			groups.push_back({ first, count, light.GetPosition(), float(tile) * 0.5f, false });
	}

	for (auto& info : lights.areaLightInfos)
	{
		if (!info || !info->light || !info->atlas)
			continue;

		const auto& light = *info->light;
		const uint32_t tile = std::max(1u, light.GetShadowMapSize());

		// GetShadowConeAngle 是**全角**（度）：AreaLight::GetLightSpaceMatrix 里直接
		// radians(angle)，所以这里要用半角。
		const float coneAngle = glm::radians(std::max(light.GetShadowConeAngle(), 1.0f));

		info->shadowDraw.oneSideItemLodLevels.resize(opaqueOneSideItems.size());
		info->shadowDraw.twoSideItemLodLevels.resize(opaqueTwoSideItems.size());
		groups.push_back({ uint32_t(viewDraws.size()), 1, light.GetPosition(),
			float(tile) / (2.0f * std::tan(coneAngle * 0.5f)), false });
		viewDraws.push_back(&info->shadowDraw);
	}

	// 世界 AABB 不再单独攒一张表：合并成一个循环之后，每个 item 的 AABB 就在它自己的
	// 迭代里被主视图和所有 shadow map 用完，没有第二处要读。
	//
	// item 在**外层**、shadow map 在**内层**。反过来的话每个 item 的 transform / meshinfo 要被
	// 每张图各读一遍，30 张图就是 30 遍大对象遍历，缓存全废 —— 这是光源一多就慢的主因。
	// 两个正反面列表各跑一遍：各自的阴影 lod 表独立（oneSideItemLodLevels / twoSideItemLodLevels）
	auto updateOpaqueList = [&](std::vector<VKRenderObjectData::SceneStaticRenderData::StaticMeshItem>& items, bool twoSide)
		{
			std::for_each(std::execution::par_unseq, items.begin(), items.end(),
				[&](auto& item)
				{
					const size_t i = size_t(&item - items.data());

					auto writeLevel = [&](ShadowViewDrawData& view, uint8_t level)
						{
							(twoSide ? view.twoSideItemLodLevels : view.oneSideItemLodLevels)[i] = level;
						};

					AABB worldAABB;
					if (canSelect && item.meshinfo.mesh)
					{
						worldAABB = item.meshinfo.mesh->GetAABB();
						worldAABB.MakeTransform(item.transform);
					}

					const auto& lod = item.meshinfo.meshLod;

					if (!worldAABB.isValid())
					{
						item.lodLevel = 0;
						for (const ShadowViewGroup& group : groups)
							for (uint32_t k = 0; k < group.count; ++k)
								writeLevel(*viewDraws[group.first + k], 0);
						item.shadowLodMin = 0;
						item.shadowLodMax = 0;
						return;
					}

					// 变换只在这里读一次，主视图和所有 shadow map 共用
					const float errorScale = LodErrorScale(item.transform);

					// 距离取 LOD0 世界包围盒到相机的**最近**距离，不是中心距离：紧贴相机的一大块地面，
					// 中心可能在几十米外，用中心算会直接跳到最粗一级。
					const glm::vec3 closest = glm::clamp(camPos, worldAABB.min, worldAABB.max);
					item.lodLevel = levelOf(lod, pixelsPerWorldUnit,
						glm::length(camPos - closest), errorScale, 1.5f);

					// 阴影侧：这个 item 在本帧所有 shadow map 里用到的最细 / 最粗级。局部变量累加即可，
					// 不必再开一遍数组、也不必再回头扫一遍 item 去写回。
					uint8_t minLevel = 255;
					uint8_t maxLevel = 0;

					for (const ShadowViewGroup& group : groups)
					{
						// 正交投影没有 1/d 衰减：距离固定成 1，ppwu 就退化成"每世界单位多少 texel"，
						// levelOf 里的 error * ppwu / 1 恰好是"误差占几个 texel"。
						float distance = 1.0f;
						if (!group.orthographic)
						{
							const glm::vec3 lightClosest = glm::clamp(group.lightPos, worldAABB.min, worldAABB.max);
							distance = glm::length(group.lightPos - lightClosest);
						}

						const uint8_t level = levelOf(lod, group.ppwu, distance, errorScale, kShadowThresholdTexels);

						for (uint32_t k = 0; k < group.count; ++k)
							writeLevel(*viewDraws[group.first + k], level);

						minLevel = std::min(minLevel, level);
						maxLevel = std::max(maxLevel, level);
					}

					// 没有任何 shadow view 时 min 仍是 255（相当于"阴影不需要低模"），归一成 0；
					// 有 view 但全部选 0 级时 min 本来就是 0，不受影响。
					item.shadowLodMin = minLevel == 255 ? uint8_t(0) : minLevel;
					item.shadowLodMax = maxLevel;
				});
		};
	updateOpaqueList(opaqueOneSideItems, false);
	updateOpaqueList(opaqueTwoSideItems, true);

	// 只做主视图选级、不碰 shadow view 的列表：普通透明物体，以及全部第一人称叠加层列表（FP 不投影）。
	// extraTransform 为第一人称变换（普通透明传单位阵），模型矩阵统一用变换后的空间算包围盒和误差。
	auto updateMainViewList = [&](std::vector<VKRenderObjectData::SceneStaticRenderData::StaticMeshItem>& items, const glm::mat4& extraTransform)
		{
			std::for_each(std::execution::par_unseq, items.begin(), items.end(),
				[&](auto& item)
				{
					const glm::mat4 model = extraTransform * item.transform;

					AABB worldAABB;
					if (canSelect && item.meshinfo.mesh)
					{
						worldAABB = item.meshinfo.mesh->GetAABB();
						worldAABB.MakeTransform(model);
					}

					if (!worldAABB.isValid())
					{
						item.lodLevel = 0;
						return;
					}

					const glm::vec3 closest = glm::clamp(camPos, worldAABB.min, worldAABB.max);
					const float errorScale = LodErrorScale(model);
					item.lodLevel = levelOf(item.meshinfo.meshLod, pixelsPerWorldUnit,
						glm::length(camPos - closest), errorScale, 1.5f);
				});
		};
	const glm::mat4 identity(1.0f);
	updateMainViewList(transparentOneSideItems, identity);
	updateMainViewList(transparentTwoSideItems, identity);

	// 第一人称叠加层：四份静态列表都不投阴影，只选主视图 LOD；AABB/误差用 firstPersonTransform * transform
	const glm::mat4& firstPersonTransform = state.camera.firstPersonTransform;
	updateMainViewList(sceneStatic.opaqueOneSideFPItems, firstPersonTransform);
	updateMainViewList(sceneStatic.opaqueTwoSideFPItems, firstPersonTransform);
	updateMainViewList(sceneStatic.transparentOneSideFPItems, firstPersonTransform);
	updateMainViewList(sceneStatic.transparentTwoSideFPItems, firstPersonTransform);
}

void VKRenderer3D::SetupIndirectDrawData(std::shared_ptr<RenderState>& state)
{
	std::unordered_set<Material*> willUpdateMaterials;
	std::unordered_set<Mesh*> willUpdateMeshs;
	std::unordered_set<SkinnedMesh*> willUpdateSkinneds;

	auto indirectManager = IndirectDrawManager::Instance();

	BindlessTextureManager::Instance()->RefreshChangedTextures();

	AreaLightTextureManager::Instance()->RefreshChangedTextures();
	for (auto& info : state->lights.areaLightInfos)
	{
		if (!info || !info->light)
			continue;
		if (auto texture = info->light->GetTexture())
			AreaLightTextureManager::Instance()->RegisterOrUpdateTexture(texture);
	}

	{
		auto updateMesh = [&](auto& items)
			{
				for (auto& item : items)
				{
					auto& mesh = item.meshinfo.mesh;
					auto& material = item.meshinfo.material;

					if (material->GetNeedUpdateIndirectDraw())
						willUpdateMaterials.insert(material.get());

					using MeshType = std::remove_cv_t<std::remove_reference_t<decltype(*mesh)>>;

					if (mesh->GetNeedUpdateIndirectDraw())
					{
						willUpdateMeshs.insert(mesh.get());

						if constexpr (std::is_same_v<MeshType, SkinnedMesh>)
							willUpdateSkinneds.insert(mesh.get());
					}

					if constexpr (std::is_same_v<MeshType, StaticMesh>)
					{
						const auto& lod = item.meshinfo.meshLod;
						if (lod && lod->Count() > 0)
						{
							uint32_t lo = item.lodLevel;
							uint32_t hi = item.lodLevel;
							if (item.shadowLodMax > 0)
							{
								lo = std::min<uint32_t>(lo, item.shadowLodMin);
								hi = std::max<uint32_t>(hi, item.shadowLodMax);
							}

							// At 会把越界的级 clamp 到最粗一级，所以 hi 不必再和 Count() 比
							for (uint32_t level = lo; level <= hi; ++level)
							{
								if (level == 0)
									continue;

								const auto& lodMesh = lod->At(level);
								if (lodMesh && lodMesh != mesh && lodMesh->GetNeedUpdateIndirectDraw())
									willUpdateMeshs.insert(lodMesh.get());
							}
						}
					}
				}
			};

		updateMesh(state->objects.sceneStaticRenderData.opaqueOneSideItems);
		updateMesh(state->objects.sceneStaticRenderData.opaqueTwoSideItems);
		updateMesh(state->objects.sceneStaticRenderData.transparentOneSideItems);
		updateMesh(state->objects.sceneStaticRenderData.transparentTwoSideItems);
		updateMesh(state->objects.sceneStaticRenderData.opaqueOneSideFPItems);
		updateMesh(state->objects.sceneStaticRenderData.opaqueTwoSideFPItems);
		updateMesh(state->objects.sceneStaticRenderData.transparentOneSideFPItems);
		updateMesh(state->objects.sceneStaticRenderData.transparentTwoSideFPItems);
		updateMesh(state->objects.sceneSkinnedRenderData.opaqueOneSideItems);
		updateMesh(state->objects.sceneSkinnedRenderData.opaqueTwoSideItems);
		updateMesh(state->objects.sceneSkinnedRenderData.transparentOneSideItems);
		updateMesh(state->objects.sceneSkinnedRenderData.transparentTwoSideItems);
		updateMesh(state->objects.sceneSkinnedRenderData.opaqueOneSideFPItems);
		updateMesh(state->objects.sceneSkinnedRenderData.opaqueTwoSideFPItems);
		updateMesh(state->objects.sceneSkinnedRenderData.transparentOneSideFPItems);
		updateMesh(state->objects.sceneSkinnedRenderData.transparentTwoSideFPItems);

		// 粒子用到的材质 / 自定义模型：按批次登记（一个批次内渲染参数相同，不用逐粒子看）
		auto updateEffectDrawState = [&](const EffectDrawState& renderInfo)
			{
				auto& material = renderInfo.material;
				if (material && material->GetNeedUpdateIndirectDraw())
					willUpdateMaterials.insert(material.get());

				if (renderInfo.geometry == EffectGeometry::Model && renderInfo.model)
				{
					for (auto& info : renderInfo.model->GetMeshInfos())
					{
						if (info.mesh && info.mesh->GetNeedUpdateIndirectDraw())
							willUpdateMeshs.insert(info.mesh.get());

						if (info.material && info.material->GetNeedUpdateIndirectDraw())
							willUpdateMaterials.insert(info.material.get());
					}
				}
			};

		for (auto& frame : state->objects.sceneStaticRenderData.effectFrames)
		{
			if (!frame)
				continue;
			for (auto& batch : frame->batches)
				updateEffectDrawState(batch.state);
		}
	}

	if (!willUpdateMeshs.empty())
	{
		indirectManager->WithWriteLock(
			{ IndirectDrawManager::SharedLockType::Mesh },
			[&]()
			{
				std::for_each(std::execution::seq, willUpdateMeshs.begin(), willUpdateMeshs.end(),
					[&](auto& meshptr) {
						indirectManager->SetupMesh_LockFree(*meshptr);
						meshptr->SetNeedUpdateIndirectDraw(false);
					});
			});
	}


	if (!willUpdateMaterials.empty())
	{
		indirectManager->WithWriteLock(
			{ IndirectDrawManager::SharedLockType::Material },
			[&]()
			{
				std::for_each(std::execution::seq, willUpdateMaterials.begin(), willUpdateMaterials.end(),
					[&](auto& materialptr) {
						materialptr->SetNeedUpdateIndirectDraw(false);
						indirectManager->SetupMaterial_LockFree(*materialptr);
					});
			});
	}

	if (!willUpdateSkinneds.empty())
	{
		indirectManager->WithWriteLock(
			{ IndirectDrawManager::SharedLockType::Skinned },
			[&]()
			{
				std::for_each(std::execution::seq, willUpdateSkinneds.begin(), willUpdateSkinneds.end(),
					[&](SkinnedMesh* mesh) {
						indirectManager->SetupSkinned_LockFree(*mesh);
					});
			});
	}
}
