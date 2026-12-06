#pragma once

#include "VulkanRenderEngine/Base/AtlasMap.h"
#include "VulkanRenderEngine/Base/GraphicsPipeline.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"
#include "VulkanRenderEngine/Base/Light.h"
#include "VulkanRenderEngine/General/RenderItem.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/Base/DynamicBlock.h"
#include "RenderPassBase.h"


class LightShadowDepthPass :public RenderPassBase
{
private:
	// 面光源 EVSM 的子图模糊任务:每盏投影的面光源各自占一个子图矩形,模糊必须在矩形内做
	struct AreaEvsmBlurParam {
		AtlasMap::AtlasRect rect;
		float radius = 0.0f;	// 模糊半径(texel),按子图宽度的比例 × 灯尺寸因子换算
	};

	struct SelfContext {
		std::shared_ptr<AtlasMap> atlas = std::make_shared<AtlasMap>();

		// 面光源阴影用自己的一套图集:主图是 dir/spot/point/area 共同撑大的,而 EVSM 是 RGBA16F 且要两张,
		// 共用的话聚光灯一多就白白摊上几十上百 MB 空矩形,反之面光源调大尺寸也会连累所有聚光灯。
		// 这个 AtlasMap 留在 SelfContext 里是对的:它每帧重建,分配 id 自然从 0 开始,不会跨帧累积矩形
		// (纹理本身不能每帧重建,见下方成员注释)
		std::shared_ptr<AtlasMap> areaAtlas = std::make_shared<AtlasMap>(512, 512, 4096);

		// 面光源模糊任务(纯 CPU 数据,每帧重建一次很便宜)
		std::vector<AreaEvsmBlurParam> areaEvsmBlurParams;

		uint32_t staticOneSideCommandSize = 0;
		uint32_t staticTwoSideCommandSize = 0;
		uint32_t skinnedOneSideCommandSize = 0;
		uint32_t skinnedTwoSideCommandSize = 0;

		std::shared_ptr<StorageBlock> ssbo_StaticMesh_TransformAndMaterialIndices;
		std::shared_ptr<StorageBlock> ssbo_StaticMesh_WorldAABB;
		std::shared_ptr<StorageBlock> ssbo_SkinnedMesh_TransformAndMaterialIndices;
		std::shared_ptr<VertexBufferBlock> skinnedMesh_VertexBuffer;

		std::shared_ptr<IndirectBufferBlock> oneSideIndirectCommandBuffer = std::make_shared<IndirectBufferBlock>();
		std::shared_ptr<IndirectBufferBlock> twoSideIndirectCommandBuffer = std::make_shared<IndirectBufferBlock>();
		std::shared_ptr<IndirectBufferBlock> skinnedOneSideIndirectCommandBuffer = std::make_shared<IndirectBufferBlock>();
		std::shared_ptr<IndirectBufferBlock> skinnedTwoSideIndirectCommandBuffer = std::make_shared<IndirectBufferBlock>();

		std::shared_ptr<StorageBlock> ssbo_dirLightMeta = std::make_shared<StorageBlock>();
		std::shared_ptr<StorageBlock> ssbo_dirLightCascade = std::make_shared<StorageBlock>();
		std::shared_ptr<StorageBlock> ssbo_dirLightCascadeDistances = std::make_shared<StorageBlock>();
		std::shared_ptr<StorageBlock> ssbo_pointLightMeta = std::make_shared<StorageBlock>();
		std::shared_ptr<StorageBlock> ssbo_spotLightMeta = std::make_shared<StorageBlock>();
		std::shared_ptr<StorageBlock> ssbo_areaLightMeta = std::make_shared<StorageBlock>();
	};


public:
	LightShadowDepthPass(
		const std::string& dirLightShadowStaticMeshVertexShaderPath,
		const std::string& dirLightShadowFragmentShaderPath,
		const std::string& pointLightShadowStaticMeshVertexShaderPath,
		const std::string& pointLightShadowFragmentShaderPath,
		const std::string& areaLightShadowFragmentShaderPath,
		const std::string& areaShadowEvsmBlurComputeShaderPath
	);
	virtual ~LightShadowDepthPass();
	virtual void FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state);
	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state);

private:
	// atlas 服务 dir/spot/point,areaAtlas 单独服务面光源(两套图的子图坐标互不相干)
	void CalculateShadowAtlas(RenderState& state, AtlasMap& atlas, AtlasMap& areaAtlas);
	void SetupLightingData(SelfContext& ctx, std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderState& state);
	void DispatchAreaShadowEvsmBlur(SelfContext& ctx, const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, uint32_t atlasWidth, uint32_t atlasHeight);

private:
	enum class PreRecordLightType { Dir = 0, Point, Area };
	struct PreRecordData {
		PreRecordLightType type;
		std::vector<glm::mat4> shadowMatrices;
		std::vector<DynamicViewport> viewPorts;

		// 这一批的斜率深度偏移（depthBias slopeFactor）。depthBias 是每次绘制一个值，不能按视口区分，
		// 所以偏移不同的灯不能放进同一批
		float slopeBias = 0.0f;

		std::shared_ptr<StorageBlock> ssbo_ShadowMatrices = std::make_shared<StorageBlock>();
		std::shared_ptr<StorageBlock> ssbo_LightProps = std::make_shared<StorageBlock>();

		std::shared_ptr<IndirectBufferBlock> staticOneSideInidrectCommands;
		std::shared_ptr<IndirectBufferBlock> staticTwoSideInidrectCommands;
		std::shared_ptr<IndirectBufferBlock> skinnedOneSideIndirectCommands;
		std::shared_ptr<IndirectBufferBlock> skinnedTwoSideIndirectCommands;

		PreRecordData() = default;
		PreRecordData(PreRecordLightType t) :type(t) {}
		PreRecordData(PreRecordData&& other) noexcept {
			type = other.type;
			shadowMatrices = std::move(other.shadowMatrices);
			viewPorts = std::move(other.viewPorts);
			slopeBias = other.slopeBias;

			ssbo_ShadowMatrices = std::move(other.ssbo_ShadowMatrices);
			ssbo_LightProps = std::move(other.ssbo_LightProps);
			other.ssbo_ShadowMatrices = std::make_shared<StorageBlock>();
			other.ssbo_LightProps = std::make_shared<StorageBlock>();

			staticOneSideInidrectCommands = std::move(other.staticOneSideInidrectCommands);
			staticTwoSideInidrectCommands = std::move(other.staticTwoSideInidrectCommands);
			skinnedOneSideIndirectCommands = std::move(other.skinnedOneSideIndirectCommands);
			skinnedTwoSideIndirectCommands = std::move(other.skinnedTwoSideIndirectCommands);
		}
	};

	void PreRecordDirAndSpotLight(std::vector<PreRecordData>& datas, SelfContext& ctx, RenderState& state);
	void PreRecordPointLight(std::vector<PreRecordData>& datas, SelfContext& ctx, RenderState& state);
	// 面光源单独一批:它和 dir/spot 的渲染方式一样(单个透视视锥),但要多写一个 EVSM 颜色附件,
	// 而 Vulkan 要求同一次 render pass 里所有管线附件一致,所以必须单独 beginRendering
	void PreRecordAreaLight(std::vector<PreRecordData>& datas, SelfContext& ctx, RenderState& state);
	void PreRecordCulling(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		SelfContext& ctx,
		PreRecordData& data,
		std::vector<bool>& shouldCullings
	);
	void PreRecordRenderScene(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		SelfContext& ctx,
		PreRecordData& data,
		DynamicRenderInfo& renderInfo,
		std::shared_ptr<GraphicsPipeline>& shader_StaticMesh,
		GraphicsBindingRecord& shader_StaticMesh_Binding,
		GraphicsBindingRecord& shader_SkinnedMesh_Binding,
		// 面光源那条通道要多清一个颜色附件(EVSM 矩图);dir/spot/point 只有深度附件
		bool clearEvsmColor = false
	);

private:
	std::shared_ptr<GraphicsPipeline> _dirLightShadowDepthStaticMeshShader;
	std::shared_ptr<GraphicsPipeline> _pointLightShadowDepthStaticMeshShader;
	std::shared_ptr<GraphicsPipeline> _areaLightShadowDepthStaticMeshShader;
	std::shared_ptr<ComputePipeline> _frustumCullingShader;
	std::shared_ptr<ComputePipeline> _areaShadowEvsmBlurShader;

	std::shared_ptr<Texture2D> _areaShadowDepth;
	std::shared_ptr<Texture2D> _areaShadowEvsm;
	std::shared_ptr<Texture2D> _areaShadowEvsmTemp;
	bool _areaEvsmInSampleLayout = false;
};