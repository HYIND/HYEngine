#pragma once

#include "EngineExport.h"
#include <vector>
#include <memory>
#include <unordered_map>
#include <functional>

#include "glm/glm.hpp"
#include "VulkanRenderEngine/Base/GraphicsPipeline.h"
#include "VulkanRenderEngine/Base/EffectFrameData.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"
#include "VulkanRenderEngine/Base/DynamicBlock.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "./RenderPassBase.h"

namespace VKWrapper { class VKCommandBuffer; }
class HDRIEnvironment;
class BloomPass;
class GlobalPostProcessPass;
class VertexBufferBlock;
class IndexBufferBlock;

// 预览专用的最小摄像机输入：等价于 RenderStateBuilder::SetCamera 的那几项，但预览窗口不需要整个 RenderState。
// 由调用方（编辑器）按简单的 orbit 摄像机算好这些向量/矩阵传进来。
struct HY_ENGINE_API ParticlePreviewCamera
{
	glm::mat4 projection = glm::mat4(1.0f);
	glm::mat4 view = glm::mat4(1.0f);
	glm::vec3 position = glm::vec3(0.0f);
	glm::vec3 direction = glm::vec3(0.0f, 0.0f, -1.0f);
	glm::vec3 directionUp = glm::vec3(0.0f, 1.0f, 0.0f);
	glm::vec3 directionRight = glm::vec3(1.0f, 0.0f, 0.0f);
	float nearPlane = 0.1f;
	float farPlane = 100.0f;
	float fov = 45.0f;
};

// 预览的 HDRI 背景（可选）：background 为空＝不画天空盒，背景保持纯黑（默认）。
// 和材质预览的"环境"概念一致：yaw 是背景绕 Y 轴转的角度，intensity 是背景强度（光照强度的类比）。
struct ParticlePreviewEnvironment
{
	std::shared_ptr<const HDRIEnvironment> background;
	float yaw = 0.0f;
	float intensity = 1.0f;
};

// 预览的后处理：Bloom + 曝光 + 色调映射（ACES），和正式游戏用的是同一套 BloomPass / GlobalPostProcessPass，
// 只是额外需要的"亮部提取"换成了适配单张缓冲的小 compute shader（见 EnsurePreviewPostProcessReady）。
struct ParticlePreviewPostProcess
{
	bool bloomOn = true;
	float bloomThreshold = 1.0f;
	float bloomIntensity = 0.6f;
	float exposure = 1.0f;
};

class HY_ENGINE_API EffectPass : public RenderPassBase
{
public:
	EffectPass(
		const std::string& vertexShaderPath,
		const std::string& colorParticleFragmentShaderPath,
		const std::string& materialParticleFragmentShaderPath = "shader/effect/particle_material.fs",
		const std::string& oitColorParticleFragmentShaderPath = "shader/effect/particle_oit_color.fs",
		const std::string& oitMaterialParticleFragmentShaderPath = "shader/effect/particle_oit_material.fs",
		const std::string& oitCompositeVertexShaderPath = "shader/effect/particle_oit_composite.vs",
		const std::string& oitCompositeFragmentShaderPath = "shader/effect/particle_oit_composite.fs"
	);
	virtual ~EffectPass();

	virtual bool ShouldExecute(RenderGraph::FrameDataRegistry& registry, RenderState& state) override;
	virtual void FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state) override;
	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state) override;

	bool RenderPreview(const EffectFrameData& frameData, const ParticlePreviewCamera& camera, const std::shared_ptr<Texture2D>& output, const ParticlePreviewEnvironment& environment = {}, const ParticlePreviewPostProcess& postProcess = {});

private:
	struct DrawGroup
	{
		bool dynamicMesh = false;
		bool material = false;						// true = 用采样材质的片元着色器
		bool alphaBlend = false;					// true = 走 OIT 累积，false = 直接加色
		uint32_t firstInstance = 0;					// 本组实例在 SSBO 里的起始下标
		uint32_t instanceCount = 0;					// 本组实例数量
		uint32_t indexCount = 0;					// 本组网格的索引数量
		uint32_t firstIndex = 0;					// 本组网格索引在全局索引缓冲里的起点
		int32_t vertexOffset = 0;					// 本组网格顶点在全局顶点缓冲里的起点
	};

private:
	struct EffectPipelines
	{
		GraphicsPipeline additiveColor, additiveMaterial;
		GraphicsPipeline oitColor, oitMaterial;
	};
	EffectPipelines _staticPipelines, _dynamicPipelines;

	struct DynamicBuffers
	{
		std::shared_ptr<VertexBufferBlock> vertices;
		std::shared_ptr<IndexBufferBlock> indices;
		void Upload(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, const EffectGeometryStream& stream);
	};
	DynamicBuffers _sceneBuffers, _previewBuffers;
	EffectGeometryStream _geometryScratch;
	GraphicsPipeline _oitCompositeShader;		// OIT 合成（全屏三角形）

	std::shared_ptr<StorageBlock> _instanceBuffer;

	std::shared_ptr<StaticModel> _quadModel;
	std::shared_ptr<StaticModel> _sphereModel;
	std::shared_ptr<StaticModel> _cubeModel;
	bool _unitMeshRegistered = false;

	// 预览专用的实例缓冲，和正式渲染的 _instanceBuffer 是两个独立对象（预览每次画的粒子数据来自
	// 编辑器自己模拟的 World，不是这一帧场景里真正的 EffectSystem，不能共用同一块显存）
	std::shared_ptr<StorageBlock> _previewInstanceBuffer;

	void EnsureUnitMeshesRegistered();

	// 真正画粒子的那一段：Additive 两段（直接画）+ AlphaBlend 的 OIT 三段（accum/reveal 累积 →
	// 合成叠到颜色上）。Execute() 和 RenderPreview() 共用这一份，不分别维护两套混合逻辑。
	// colorView/depthView 是最终叠加粒子的目标；clearColorTarget/clearDepthTarget 控制这两个附件
	// 这次调用是否先清空——正式渲染里它们已经被更早的 Pass 填过内容，所以 Execute() 传 false（Load）；
	// 预览窗口是独立的一帧，没有更早的 Pass，RenderPreview() 传 true（Clear）。
	// accumTexture/revealTexture 仅在存在 AlphaBlend 批次时才需要，调用方按 drawGroups 是否含
	// AlphaBlend 决定要不要建它们；drawGroups 不含 AlphaBlend 时传 nullptr 即可。
	// drawBackground：主颜色子通道刚 beginRendering 之后、画粒子之前的一个可选回调，用来画 HDRI 天空盒
	// 背景（预览专用）；Execute() 不传（空回调＝和以前完全一样，不影响正式渲染）。
	void DrawInstances(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		const std::vector<DrawGroup>& drawGroups,
		const std::shared_ptr<StorageBlock>& instanceBuffer,
		const DynamicBuffers& dynamicBuffers,
		const std::shared_ptr<UniformBlock>& cameraCurUBO,
		const std::shared_ptr<UniformBlock>& cameraPrevUBO,
		vk::ImageView colorView, vk::ImageView depthView,
		uint32_t width, uint32_t height,
		const std::shared_ptr<Texture2D>& accumTexture,
		const std::shared_ptr<Texture2D>& revealTexture,
		bool clearColorTarget,
		bool clearDepthTarget,
		const std::function<void(const std::shared_ptr<VKWrapper::VKCommandBuffer>&)>& drawBackground = {});

	struct ModelSubMeshGeometry
	{
		uint32_t indexCount = 0;
		uint32_t firstIndex = 0;
		int32_t vertexOffset = 0;
		uint32_t meshInfoIndex = 0;		// 材质不缓存（缓存持有材质会让它和贴图一直活着，占着 bindless 槽位），用时按下标从模型取
	};

	struct ModelGeometry
	{
		std::weak_ptr<StaticModel> owner;	// 不持有模型：模型释放后这一项作废；地址被新模型复用时也能认出来
		uint32_t version = 0;
		float localRadius = 0.0f;		// 局部空间包围半径（剔除用）
		std::vector<ModelSubMeshGeometry> subMeshes;
	};

	// 自定义模型的几何区间缓存（跨帧，按子网格版本失效；模型释放后的项每帧开头清掉）
	struct SubDraw
	{
		uint32_t indexCount = 0;
		uint32_t firstIndex = 0;
		int32_t vertexOffset = 0;
		const std::shared_ptr<Material>* material = nullptr;
		float localRadius = 0.0f;
	};
	void ResolveSubDraws(const EffectDrawState& state, const EffectMeshRange* dynamicRange, std::vector<SubDraw>& draws);
	const ModelGeometry* GetModelGeometry(const std::shared_ptr<StaticModel>& model);
	std::unordered_map<const StaticModel*, ModelGeometry> _modelGeometries;

	// 每帧实例的 CPU 暂存（复用，避免每帧重新分配）
	std::vector<ParticleInstance> _instanceScratch;

	uint32_t _quadIndexCount = 0;
	uint32_t _quadFirstIndex = 0;
	int32_t _quadVertexOffset = 0;

	uint32_t _sphereIndexCount = 0;
	uint32_t _sphereFirstIndex = 0;
	int32_t _sphereVertexOffset = 0;

	uint32_t _cubeIndexCount = 0;
	uint32_t _cubeFirstIndex = 0;
	int32_t _cubeVertexOffset = 0;

	// 内置网格的局部包围半径（剔除用，注册网格时从 AABB 算）
	float _quadRadius = 0.7072f;
	float _sphereRadius = 0.5f;
	float _cubeRadius = 0.8661f;

	std::vector<std::shared_ptr<StaticModel>> _frameModels;

	// ---------------- 预览专用：HDRI 天空盒 ----------------
	struct PreviewMeshBuffers
	{
		std::shared_ptr<VertexBufferBlock> vertices;
		std::shared_ptr<IndexBufferBlock> indices;
		uint32_t indexCount = 0;
	};
	GraphicsPipeline _previewSkyShader;
	PreviewMeshBuffers _previewSkyTriangle;
	bool _previewSkyReady = false;
	void EnsurePreviewSkyReady();

	// ---------------- 预览专用：Bloom + 色调映射 ----------------
	ComputePipeline _previewBloomExtractShader;
	std::unique_ptr<BloomPass> _previewBloomPass;
	std::unique_ptr<GlobalPostProcessPass> _previewPostProcessPass;
	bool _previewPostProcessPipelinesReady = false;

	std::shared_ptr<Texture2D> _previewBrightBuffer;
	std::vector<std::shared_ptr<Texture2D>> _previewBloomMipBuffers;
	uint32_t _previewBloomWidth = 0;
	uint32_t _previewBloomHeight = 0;

	std::shared_ptr<Texture2D> _previewNeutralLocalExposureMap;	// 1x1，R 通道 0（exp2(0)=1，等于不做局部曝光调整）

	void EnsurePreviewPostProcessPipelinesReady();
	// 按输出分辨率（重新）建亮部缓冲 + bloom mip 链；分辨率不变就跳过
	void EnsurePreviewBloomTargets(uint32_t width, uint32_t height);
};
