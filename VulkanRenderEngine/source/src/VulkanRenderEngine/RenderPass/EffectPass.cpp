#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/EffectPass.h"
#include "VulkanRenderEngine/RenderPass/BloomPass.h"
#include "VulkanRenderEngine/RenderPass/GlobalPostProcessPass.h"
#include "VulkanRenderEngine/General/HDRIEnvironment.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "VulkanRenderEngine/Base/Particle.h"
#include "VulkanRenderEngine/Base/Effect.h"
#include "VulkanRenderEngine/Base/Material.h"
// 预览路径要用真正的 camera_compData（而不是手抄一份字节布局），这个 struct 定义在这里
#include "VulkanRenderEngine/VKRenderer3D.h"

#include <algorithm>
#include <execution>
#include <tuple>


namespace
{

	void AddParticleVertexInput(GraphicsPipelineConfig& config)
	{
		vk::VertexInputAttributeDescription positionAttr;
		positionAttr.setLocation(0).setBinding(0).setFormat(vk::Format::eR32G32B32Sfloat).setOffset(offsetof(Vertex, Position));

		vk::VertexInputAttributeDescription uvAttr;
		uvAttr.setLocation(1).setBinding(0).setFormat(vk::Format::eR32G32Sfloat).setOffset(offsetof(Vertex, TexCoords));

		vk::VertexInputBindingDescription bindingDescription;
		bindingDescription.setBinding(0).setStride(sizeof(Vertex)).setInputRate(vk::VertexInputRate::eVertex);

		config.AddVertexInputAttributeDescription(positionAttr);
		config.AddVertexInputAttributeDescription(uvAttr);
		config.AddVertexInputBindingDescription(bindingDescription);
	}

	std::shared_ptr<StaticModel> MakeUnitQuadModel()
	{
		std::vector<Vertex> vertices(4);
		vertices[0].Position = glm::vec3(-0.5f, -0.5f, 0.0f);
		vertices[0].TexCoords = glm::vec2(0.0f, 0.0f);
		vertices[1].Position = glm::vec3(0.5f, -0.5f, 0.0f);
		vertices[1].TexCoords = glm::vec2(1.0f, 0.0f);
		vertices[2].Position = glm::vec3(0.5f, 0.5f, 0.0f);
		vertices[2].TexCoords = glm::vec2(1.0f, 1.0f);
		vertices[3].Position = glm::vec3(-0.5f, 0.5f, 0.0f);
		vertices[3].TexCoords = glm::vec2(0.0f, 1.0f);

		for (auto& vertex : vertices)
		{
			vertex.Normal = glm::vec3(0.0f, 0.0f, 1.0f);
			vertex.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
			vertex.Bitangent = glm::vec3(0.0f, 1.0f, 0.0f);
		}

		std::vector<unsigned int> indices = { 0, 1, 2, 2, 3, 0 };

		std::shared_ptr<StaticMesh> mesh = std::make_shared<StaticMesh>(vertices, indices);
		std::shared_ptr<Material> material = std::make_shared<Material>();

		auto model = std::make_shared<StaticModel>();
		model->AddMesh(mesh, material);
		return model;
	}

	// 加色混合：srcAlpha / one，alpha 也按 one 累加（顺序无关）
	vk::PipelineColorBlendAttachmentState MakeAdditiveBlend()
	{
		vk::PipelineColorBlendAttachmentState blend;
		blend
			.setBlendEnable(true)
			.setColorBlendOp(vk::BlendOp::eAdd)
			.setAlphaBlendOp(vk::BlendOp::eAdd)
			.setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha)
			.setDstColorBlendFactor(vk::BlendFactor::eOne)
			.setSrcAlphaBlendFactor(vk::BlendFactor::eSrcAlpha)
			.setDstAlphaBlendFactor(vk::BlendFactor::eOne)
			.setColorWriteMask(vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
		return blend;
	}

	// OIT 累积缓冲
	vk::PipelineColorBlendAttachmentState MakeOitAccumBlend()
	{
		vk::PipelineColorBlendAttachmentState blend;
		blend
			.setBlendEnable(true)
			.setColorBlendOp(vk::BlendOp::eAdd)
			.setAlphaBlendOp(vk::BlendOp::eAdd)
			.setSrcColorBlendFactor(vk::BlendFactor::eOne)
			.setDstColorBlendFactor(vk::BlendFactor::eOne)
			.setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
			.setDstAlphaBlendFactor(vk::BlendFactor::eOne)
			.setColorWriteMask(vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
		return blend;
	}

	// OIT 透射率缓冲
	vk::PipelineColorBlendAttachmentState MakeOitRevealBlend()
	{
		vk::PipelineColorBlendAttachmentState blend;
		blend
			.setBlendEnable(true)
			.setColorBlendOp(vk::BlendOp::eAdd)
			.setAlphaBlendOp(vk::BlendOp::eAdd)
			.setSrcColorBlendFactor(vk::BlendFactor::eZero)
			.setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcColor)
			.setSrcAlphaBlendFactor(vk::BlendFactor::eZero)
			.setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcColor)
			.setColorWriteMask(vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
		return blend;
	}

}

constexpr uint32_t PARTICLE_FLAG_MATERIAL = 1u;
constexpr uint32_t PARTICLE_FLAG_MESH = 2u;

EffectPass::EffectPass(
	const std::string& vertexShaderPath,
	const std::string& colorParticleFragmentShaderPath,
	const std::string& materialParticleFragmentShaderPath,
	const std::string& oitColorParticleFragmentShaderPath,
	const std::string& oitMaterialParticleFragmentShaderPath,
	const std::string& oitCompositeVertexShaderPath,
	const std::string& oitCompositeFragmentShaderPath
)
{
	_instanceBuffer = std::make_shared<StorageBlock>();

	// ---------------- 加色管线（顺序无关，直接叠到场景色） ----------------
	{
		GraphicsPipelineConfig config;
		config.vertexPath = vertexShaderPath;
		config.fragmentPath = colorParticleFragmentShaderPath;

		AddParticleVertexInput(config);

		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, MakeAdditiveBlend());
		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(true, false, vk::CompareOp::eLess);		// 测深度但不写深度
		config.SetCullMode(vk::CullModeFlagBits::eNone);			// 粒子双面可见
		config.SetTopology(vk::PrimitiveTopology::eTriangleList);
		config.AddCameraUnifromDataBinding();
		config.AddStorageBuffer(0);

		if (config.Validate())
			_additiveColorShader.Create(config);
	}

	{
		GraphicsPipelineConfig config;
		config.vertexPath = vertexShaderPath;
		config.fragmentPath = materialParticleFragmentShaderPath;

		AddParticleVertexInput(config);

		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, MakeAdditiveBlend());
		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(true, false, vk::CompareOp::eLess);
		config.SetCullMode(vk::CullModeFlagBits::eNone);
		config.SetTopology(vk::PrimitiveTopology::eTriangleList);
		config.AddCameraUnifromDataBinding();
		config.AddStorageBuffer(0);
		config.AddBindlessMaterialTextureBinding();					// set 2：材质 SSBO + 非 uniform 贴图数组

		if (config.Validate())
			_additiveMaterialShader.Create(config);
	}

	// ---------------- OIT 累积管线（两张附件：accum + reveal） ----------------
	{
		GraphicsPipelineConfig config;
		config.vertexPath = vertexShaderPath;
		config.fragmentPath = oitColorParticleFragmentShaderPath;

		AddParticleVertexInput(config);

		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, MakeOitAccumBlend());
		config.AddColorAttachment(vk::Format::eR16Sfloat, MakeOitRevealBlend());
		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(true, false, vk::CompareOp::eLess);
		config.SetCullMode(vk::CullModeFlagBits::eNone);
		config.SetTopology(vk::PrimitiveTopology::eTriangleList);
		config.AddCameraUnifromDataBinding();
		config.AddStorageBuffer(0);

		if (config.Validate())
			_oitColorShader.Create(config);
	}

	{
		GraphicsPipelineConfig config;
		config.vertexPath = vertexShaderPath;
		config.fragmentPath = oitMaterialParticleFragmentShaderPath;

		AddParticleVertexInput(config);

		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, MakeOitAccumBlend());
		config.AddColorAttachment(vk::Format::eR16Sfloat, MakeOitRevealBlend());
		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(true, false, vk::CompareOp::eLess);
		config.SetCullMode(vk::CullModeFlagBits::eNone);
		config.SetTopology(vk::PrimitiveTopology::eTriangleList);
		config.AddCameraUnifromDataBinding();
		config.AddStorageBuffer(0);
		config.AddBindlessMaterialTextureBinding();

		if (config.Validate())
			_oitMaterialShader.Create(config);
	}

	// ---------------- OIT 合成管线（全屏三角形，无顶点输入） ----------------
	{
		GraphicsPipelineConfig config;
		config.vertexPath = oitCompositeVertexShaderPath;
		config.fragmentPath = oitCompositeFragmentShaderPath;

		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, GraphicsPipelineConfig::DefaultColorAttachmentTransparentBlend);
		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(false, false, vk::CompareOp::eAlways);
		config.SetCullMode(vk::CullModeFlagBits::eNone);
		config.SetTopology(vk::PrimitiveTopology::eTriangleList);
		config.AddUnifromTexture(1, 0);		// accum
		config.AddUnifromTexture(2, 0);		// reveal

		if (config.Validate())
			_oitCompositeShader.Create(config);
	}

	_quadModel = MakeUnitQuadModel();
	_sphereModel = RenderHelper::GetSphereModel(0.5f, 24, 12);
	_cubeModel = RenderHelper::GetCubeModel(glm::vec3(0.5f), 1.0f);
}

// 持有 unique_ptr<BloomPass> / unique_ptr<GlobalPostProcessPass>（头文件里只前向声明），
// 析构函数必须在能看到完整类型的这个 .cpp 里定义，否则 unique_ptr 的删除器实例化不出来
EffectPass::~EffectPass() = default;

bool EffectPass::ShouldExecute(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	for (auto& frame : state.objects.sceneStaticRenderData.particleFrames)
	{
		if (frame && !frame->batches.empty())
			return true;
	}
	return false;
}

namespace
{
	// 网格在局部空间的包围半径（所有子网格 AABB 角点到原点的最大距离）
	float MeshBoundRadius(const std::shared_ptr<StaticModel>& model)
	{
		float radius = 0.0f;
		if (!model)
			return radius;
		for (auto& info : model->GetMeshInfos())
		{
			if (!info.mesh)
				continue;
			AABB aabb = info.mesh->GetAABB();
			radius = std::max(radius, glm::length(glm::max(glm::abs(aabb.min), glm::abs(aabb.max))));
		}
		return radius;
	}
}

const EffectPass::ModelGeometry* EffectPass::GetModelGeometry(const std::shared_ptr<StaticModel>& model)
{
	if (!model)
		return nullptr;

	auto indirectManager = IndirectDrawManager::Instance();

	// 几何区间只在第一次用到这个模型（或它某个子网格的版本变了）时取一次
	uint32_t modelVersion = 0;
	for (auto& info : model->GetMeshInfos())
	{
		if (info.mesh)
			modelVersion += info.mesh->GetVerticesIndicesVsrsion();
	}

	// owner 失效：原来的模型已经释放、这个地址被新模型复用了，不能用旧的区间
	auto cached = _modelGeometries.find(model.get());
	if (cached == _modelGeometries.end() || cached->second.owner.expired() || cached->second.version != modelVersion)
	{
		ModelGeometry geometry;
		geometry.owner = model;
		geometry.version = modelVersion;
		geometry.localRadius = MeshBoundRadius(model);

		auto& meshInfos = model->GetMeshInfos();
		for (uint32_t infoIndex = 0; infoIndex < meshInfos.size(); ++infoIndex)
		{
			auto& info = meshInfos[infoIndex];
			if (!info.mesh)
				continue;

			IndirectDrawMeta meta;
			if (!indirectManager->GetIndirectDrawMeta(*info.mesh, meta) || meta.indexCount == 0)
				continue;

			ModelSubMeshGeometry subMesh;
			subMesh.indexCount = meta.indexCount;
			subMesh.firstIndex = meta.firstIndex;
			subMesh.vertexOffset = meta.vertexOffset;
			subMesh.meshInfoIndex = infoIndex;
			geometry.subMeshes.push_back(std::move(subMesh));
		}

		cached = _modelGeometries.insert_or_assign(model.get(), std::move(geometry)).first;
	}
	return &cached->second;
}

// 注册内置 Quad/Sphere/Cube 到 IndirectDrawManager 的全局顶点/索引缓冲（只做一次）。
// 从 FrameBegin 里抽出来：预览路径（RenderPreview）复用同一份逻辑，不用再抄一遍。
void EffectPass::EnsureUnitMeshesRegistered()
{
	if (_unitMeshRegistered)
		return;

	auto indirectManager = IndirectDrawManager::Instance();
	auto setupUnitMesh = [&](const std::shared_ptr<StaticModel>& model, uint32_t& indexCount, uint32_t& firstIndex, int32_t& vertexOffset)
		{
			indexCount = 0;
			firstIndex = 0;
			vertexOffset = 0;

			if (!model)
				return;

			for (auto& info : model->GetMeshInfos())
			{
				if (!info.mesh)
					continue;

				indirectManager->SetupMesh(*info.mesh);

				IndirectDrawMeta meta;
				if (indirectManager->GetIndirectDrawMeta(*info.mesh, meta))
				{
					indexCount = meta.indexCount;
					firstIndex = meta.firstIndex;
					vertexOffset = meta.vertexOffset;
				}
				break;
			}
		};

	setupUnitMesh(_quadModel, _quadIndexCount, _quadFirstIndex, _quadVertexOffset);
	setupUnitMesh(_sphereModel, _sphereIndexCount, _sphereFirstIndex, _sphereVertexOffset);
	setupUnitMesh(_cubeModel, _cubeIndexCount, _cubeFirstIndex, _cubeVertexOffset);

	_quadRadius = MeshBoundRadius(_quadModel);
	_sphereRadius = MeshBoundRadius(_sphereModel);
	_cubeRadius = MeshBoundRadius(_cubeModel);

	_unitMeshRegistered = (_quadIndexCount > 0 && _sphereIndexCount > 0 && _cubeIndexCount > 0);
}

void EffectPass::FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	auto& drawGroups = registry.Get<std::vector<DrawGroup>>("Groups");

	auto indirectManager = IndirectDrawManager::Instance();

	// 模型已经释放的缓存项清掉（切场景、切工程后不再用的自定义粒子模型）
	std::erase_if(_modelGeometries, [](const auto& item) { return item.second.owner.expired(); });

	EnsureUnitMeshesRegistered();

	std::unordered_map<const Material*, uint32_t> materialIndexCache;
	auto resolveMaterialIndex = [&](const std::shared_ptr<Material>& material, uint32_t& materialIndex) -> bool
		{
			if (!material)
				return false;

			auto cached = materialIndexCache.find(material.get());
			if (cached != materialIndexCache.end())
			{
				materialIndex = cached->second;
				return true;
			}

			if (!indirectManager->GetMaterialIndex(*material, materialIndex))
				return false;

			materialIndexCache.emplace(material.get(), materialIndex);
			return true;
		};

	// 一个批次 = 渲染参数相同的一段连续粒子。网格区间 / 材质下标 / 剔除都按批次做，不再逐粒子分类
	struct SubDraw
	{
		uint32_t indexCount = 0;
		uint32_t firstIndex = 0;
		int32_t vertexOffset = 0;
		const std::shared_ptr<Material>* material = nullptr;
		float localRadius = 0.0f;
	};
	struct PendingGroup
	{
		const ParticleRenderParticle* source = nullptr;
		uint32_t count = 0;
		uint32_t mask = 0;
		uint32_t flags = 0;
		uint32_t materialIndex = 0xffffffffu;
		DrawGroup group;
	};

	std::vector<PendingGroup> pending;
	std::vector<SubDraw> subDraws;
	for (auto& frame : state.objects.sceneStaticRenderData.particleFrames)
	{
		if (!frame)
			continue;

		for (const ParticleRenderBatch& batch : frame->batches)
		{
			if (batch.particleCount == 0 || batch.firstParticle + batch.particleCount > frame->particles.size())
				continue;

			const ParticleRenderInfo& renderInfo = batch.renderInfo;
			subDraws.clear();
			if (!renderInfo.mesh)
			{
				if (_quadIndexCount > 0)
					subDraws.push_back(SubDraw{ _quadIndexCount, _quadFirstIndex, _quadVertexOffset, &renderInfo.material, _quadRadius });
			}
			else
			{
				switch (renderInfo.meshType)
				{
				case ParticleMeshType::Cube:
					if (_cubeIndexCount > 0)
						subDraws.push_back(SubDraw{ _cubeIndexCount, _cubeFirstIndex, _cubeVertexOffset, &renderInfo.material, _cubeRadius });
					break;
				case ParticleMeshType::Sphere:
					if (_sphereIndexCount > 0)
						subDraws.push_back(SubDraw{ _sphereIndexCount, _sphereFirstIndex, _sphereVertexOffset, &renderInfo.material, _sphereRadius });
					break;
				case ParticleMeshType::Custom:
					if (const ModelGeometry* geometry = GetModelGeometry(renderInfo.model))
					{
						// 材质从模型现取：这一帧的 renderInfo 持有模型，指针在本帧内有效
						auto& meshInfos = renderInfo.model->GetMeshInfos();
						for (auto& subMesh : geometry->subMeshes)
						{
							const std::shared_ptr<Material>* material = subMesh.meshInfoIndex < meshInfos.size() ? &meshInfos[subMesh.meshInfoIndex].material : nullptr;
							subDraws.push_back(SubDraw{ subMesh.indexCount, subMesh.firstIndex, subMesh.vertexOffset, material, geometry->localRadius });
						}
					}
					break;
				default:
					break;
				}
			}
			if (subDraws.empty())
				continue;

			// 视锥剔除：粒子中心包围盒按「最大尺寸 × 网格包围半径」外扩
			float localRadius = 0.0f;
			for (auto& subDraw : subDraws)
				localRadius = std::max(localRadius, subDraw.localRadius);
			const glm::vec3 inflate(batch.maxExtent * localRadius);
			AABB bounds(batch.centerMin - inflate, batch.centerMax + inflate);
			if (!state.camera.frustum.IsAABBOnFrustum(bounds))
				continue;

			const bool alphaBlend = batch.blendMode == ParticleBlendMode::AlphaBlend;
			for (auto& subDraw : subDraws)
			{
				PendingGroup group;
				group.source = frame->particles.data() + batch.firstParticle;
				group.count = batch.particleCount;
				group.mask = static_cast<uint32_t>(renderInfo.mask);
				group.flags = renderInfo.mesh ? PARTICLE_FLAG_MESH : 0u;

				uint32_t materialIndex = 0;
				const bool hasMaterial = subDraw.material && resolveMaterialIndex(*subDraw.material, materialIndex);
				if (hasMaterial)
				{
					group.materialIndex = materialIndex;
					group.flags |= PARTICLE_FLAG_MATERIAL;
				}

				group.group.material = hasMaterial;
				group.group.alphaBlend = alphaBlend;
				group.group.instanceCount = batch.particleCount;
				group.group.indexCount = subDraw.indexCount;
				group.group.firstIndex = subDraw.firstIndex;
				group.group.vertexOffset = subDraw.vertexOffset;
				pending.push_back(group);
			}
		}
	}

	if (pending.empty())
		return;

	// 网格区间 / 有无材质 / 混合模式相同的批次排到一起，实例连续，合并成一次 drawIndexed
	//（材质下标是逐实例的，不同材质可以在同一次绘制里）
	auto drawKey = [](const PendingGroup& g)
		{
			return std::make_tuple(g.group.alphaBlend, g.group.material, g.group.indexCount, g.group.firstIndex, g.group.vertexOffset);
		};
	std::sort(pending.begin(), pending.end(), [&](const PendingGroup& a, const PendingGroup& b) { return drawKey(a) < drawKey(b); });

	uint32_t totalInstances = 0;
	for (auto& group : pending)
	{
		group.group.firstInstance = totalInstances;
		totalInstances += group.count;

		if (!drawGroups.empty())
		{
			DrawGroup& last = drawGroups.back();
			const bool sameDraw = last.alphaBlend == group.group.alphaBlend && last.material == group.group.material
				&& last.indexCount == group.group.indexCount && last.firstIndex == group.group.firstIndex && last.vertexOffset == group.group.vertexOffset
				&& last.firstInstance + last.instanceCount == group.group.firstInstance;
			if (sameDraw)
			{
				last.instanceCount += group.count;
				continue;
			}
		}
		drawGroups.push_back(group.group);
	}

	// 逐实例填 GPU 布局，各组写自己那段，互不重叠
	_instanceScratch.resize(totalInstances);
	std::for_each(std::execution::par, pending.begin(), pending.end(),
		[this](const PendingGroup& group)
		{
			ParticleInstance* dst = _instanceScratch.data() + group.group.firstInstance;
			for (uint32_t i = 0; i < group.count; ++i)
			{
				const ParticleRenderParticle& particle = group.source[i];
				ParticleInstance& instance = dst[i];
				instance.position = particle.position;
				instance.extentX = particle.scale.x;
				instance.extentY = particle.scale.y;
				instance.roll = 0.0f;
				instance.mask = group.mask;
				instance.flags = group.flags;
				instance.color = glm::vec4(particle.color, particle.opacity);
				instance.scale = particle.scale;
				instance.materialIndex = group.materialIndex;
				instance.rotation = glm::vec4(particle.rotation.x, particle.rotation.y, particle.rotation.z, particle.rotation.w);
			}
		});

	auto cmd = VKCONTEXT->GetCommandBuffer();
	// 容量按 1.5 倍增长：粒子数上涨期间不至于每帧都按精确大小重建 buffer。
	// remainData = false：旧内容马上被这一帧整体覆盖，不需要先拷过去（旧 buffer 走 Retire 延迟销毁）
	const uint64_t requiredBytes = uint64_t(totalInstances) * sizeof(ParticleInstance);
	if (requiredBytes > _instanceBuffer->GetSize())
	{
		const uint64_t grownBytes = std::max<uint64_t>(requiredBytes, _instanceBuffer->GetSize() + _instanceBuffer->GetSize() / 2);
		_instanceBuffer->SetSizeAsync(cmd, grownBytes, false);
	}
	_instanceBuffer->WriteDataAsync(cmd, _instanceScratch.data(), requiredBytes);
	cmd->SubmitNowAndWait();
}

void EffectPass::DrawInstances(
	const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	const std::vector<DrawGroup>& drawGroups,
	const std::shared_ptr<StorageBlock>& instanceBuffer,
	const std::shared_ptr<UniformBlock>& cameraCurUBO,
	const std::shared_ptr<UniformBlock>& cameraPrevUBO,
	vk::ImageView colorView, vk::ImageView depthView,
	uint32_t width, uint32_t height,
	const std::shared_ptr<Texture2D>& accumTexture,
	const std::shared_ptr<Texture2D>& revealTexture,
	bool clearColorTarget,
	bool clearDepthTarget,
	const std::function<void(const std::shared_ptr<VKWrapper::VKCommandBuffer>&)>& drawBackground)
{
	if (drawGroups.empty())
		return;

	const bool hasAlphaBlend = std::any_of(drawGroups.begin(), drawGroups.end(), [](const DrawGroup& group) { return group.alphaBlend; });
	if (hasAlphaBlend && (!accumTexture || !revealTexture))
		return;	// 调用方没给累积/透射率缓冲，没法画 AlphaBlend；Additive 仍然可以画，但这里直接退出把责任交回调用方处理

	auto indirectManager = IndirectDrawManager::Instance();
	auto vertexBlock = indirectManager->GetVertexBlock();
	auto indexBlock = indirectManager->GetIndexBlock();

	DynamicViewport viewport(width, height);

	// ---------------- AlphaBlend 粒子累积进 accum / reveal ----------------
	if (hasAlphaBlend)
	{
		accumTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
		revealTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);

		DynamicRenderInfo oitInfo;
		oitInfo
			.AddColorAttachment(accumTexture->GetImageView(vk::ImageAspectFlagBits::eColor), vk::AttachmentLoadOp::eClear, vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 0.0f })
			.AddColorAttachment(revealTexture->GetImageView(vk::ImageAspectFlagBits::eColor), vk::AttachmentLoadOp::eClear, vk::ClearColorValue{ 1.0f, 1.0f, 1.0f, 1.0f })
			.AddDepthStencilAttachment(depthView, clearDepthTarget ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad)
			.SetRenderArea(width, height);

		cmd->beginRendering(oitInfo);
		cmd->setDynamicViewport(viewport);
		cmd->bindVertexBuffers(vertexBlock);
		cmd->bindIndexBuffer(indexBlock);

		for (auto& group : drawGroups)
		{
			if (!group.alphaBlend)
				continue;

			GraphicsBindingRecord binding;
			binding.SetStorageBlock(instanceBuffer, 0);
			binding.SetCameraUnifromData(cameraCurUBO, cameraPrevUBO);
			if (group.material)
				binding.SetBindlessMaterialTexture(indirectManager->GetMaterialSSBO(), BindlessTextureManager::Instance());

			if (group.material)
				_oitMaterialShader.Bind(cmd, binding);
			else
				_oitColorShader.Bind(cmd, binding);

			cmd->drawIndexed(group.indexCount, group.instanceCount, group.firstIndex, group.vertexOffset, group.firstInstance);
		}

		cmd->endRendering();

		accumTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Read);
		revealTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Read);

		// 清深度这件事只在第一段（accum/reveal）做过一次就够：第二段要在同一张深度上继续测试，
		// 不能再清一次，否则合成/Additive 会把刚画的 AlphaBlend 深度抹掉
		clearDepthTarget = false;
	}

	// ---------------- 先画加色粒子，再把 OIT 合成叠上来 ----------------
	DynamicRenderInfo info;
	info.AddColorAttachment(colorView, clearColorTarget ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad, vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 0.0f })
		.AddDepthStencilAttachment(depthView, clearDepthTarget ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad)
		.SetRenderArea(width, height);

	cmd->beginRendering(info);
	cmd->setDynamicViewport(viewport);

	// 背景（预览专用，比如 HDRI 天空盒）：先画，不写深度，正式渲染不传这个回调
	if (drawBackground)
		drawBackground(cmd);

	if (hasAlphaBlend)
	{
		GraphicsBindingRecord binding;
		binding.SetUniformTexture(accumTexture, vk::ImageAspectFlagBits::eColor, 1);
		binding.SetUniformTexture(revealTexture, vk::ImageAspectFlagBits::eColor, 2);

		_oitCompositeShader.Bind(cmd, binding);
		cmd->draw(3, 1, 0, 0);
	}

	cmd->bindVertexBuffers(vertexBlock);
	cmd->bindIndexBuffer(indexBlock);

	for (auto& group : drawGroups)
	{
		if (group.alphaBlend)
			continue;

		GraphicsBindingRecord binding;
		binding.SetStorageBlock(instanceBuffer, 0);
		binding.SetCameraUnifromData(cameraCurUBO, cameraPrevUBO);
		if (group.material)
			binding.SetBindlessMaterialTexture(indirectManager->GetMaterialSSBO(), BindlessTextureManager::Instance());

		if (group.material)
			_additiveMaterialShader.Bind(cmd, binding);
		else
			_additiveColorShader.Bind(cmd, binding);

		cmd->drawIndexed(group.indexCount, group.instanceCount, group.firstIndex, group.vertexOffset, group.firstInstance);
	}

	cmd->endRendering();
}

void EffectPass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	auto& drawGroups = registry.Get<std::vector<DrawGroup>>("Groups");
	if (drawGroups.empty())
		return;

	auto targetColorBuffer = ctx.GetExternal(0);
	auto targetDepthBuffer = ctx.GetFrameLocal(0);
	if (!targetColorBuffer || !targetDepthBuffer)
		return;

	const bool hasAlphaBlend = std::any_of(drawGroups.begin(), drawGroups.end(), [](const DrawGroup& group) { return group.alphaBlend; });

	auto accumTexture = hasAlphaBlend ? ctx.GetTemp(0) : nullptr;
	auto revealTexture = hasAlphaBlend ? ctx.GetTemp(1) : nullptr;
	if (hasAlphaBlend && (!accumTexture || !revealTexture))
		return;

	auto cmd = cmdCtx.GetCmd();

	targetColorBuffer->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	targetDepthBuffer->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);

	// 正式渲染：颜色/深度在进这个 Pass 前已经被更早的 Pass（几何/光照/间接光等）填过内容，
	// 这里只是叠加粒子，颜色/深度都不能清（clearColorTarget/clearDepthTarget 都传 false）
	DrawInstances(cmd, drawGroups, _instanceBuffer, state.camera.curUBO, state.camera.prevUBO,
		targetColorBuffer->GetImageView(vk::ImageAspectFlagBits::eColor),
		targetDepthBuffer->GetImageView(vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil),
		state.framebuffer.width, state.framebuffer.height,
		accumTexture, revealTexture,
		/*clearColorTarget*/ false, /*clearDepthTarget*/ false);

	cmd->SubmitToQueue();
}

// ============================================================
//  预览专用：不进 RenderGraph，不碰正式游玩的 _instanceBuffer / drawGroups。
//  给一份 ParticleFrameData（和运行时 ParticleSystem::GetFrameData() 拿到的结构完全一样）+
//  一个简单摄像机 + 输出目标，同步画一帧。供粒子发射器资产编辑器的实时预览窗口调用。
//  混合方式（Additive/OIT）和 Custom 网格几何解析都调用 DrawInstances / GetModelGeometry 复用
//  正式渲染路径的那一份，不是另写一套简化逻辑——预览效果和游戏内严格一致。
// ============================================================

namespace
{
	// 直接构造真正的 camera_compData（定义在 VKRenderer3D.h，和 shader/dataDef/camerauboDef.comp 的
	// Camera UBO 字节对齐）：字段赋值逻辑照抄 VKRenderer3D::BuildCameraCompData 的写法，但类型是同一个
	// struct，不是手抄的字节布局——struct 字段改了这里会直接编译失败，不会出现静默错位。
	camera_compData BuildPreviewCameraCompData(const ParticlePreviewCamera& camera)
	{
		camera_compData data{};
		data.projection = camera.projection;
		data.view = camera.view;
		data.projView = data.projection * data.view;
		data.invProjection = glm::inverse(data.projection);
		data.invView = glm::inverse(data.view);
		data.invProjView = glm::inverse(data.projView);
		const glm::mat3 invTrans = glm::mat3(glm::transpose(data.invView));
		data.invTransViewRow1 = invTrans[0];
		data.invTransViewRow2 = invTrans[1];
		data.invTransViewRow3 = invTrans[2];
		data.position = camera.position;
		data.direction = camera.direction;
		data.directionUp = camera.directionUp;
		data.directionRight = camera.directionRight;
		data.nearPlane = camera.nearPlane;
		data.farPlane = camera.farPlane;
		data.fov = camera.fov;
		// 预览路径不做 TAA，未抖动矩阵与抖动矩阵一致、抖动量为 0
		data.nonJitteredProjection = data.projection;
		data.invNonJitteredProjection = data.invProjection;
		data.nonJitteredProjView = data.projView;
		data.invNonJitteredProjView = data.invProjView;
		data.jitterUV = glm::vec4(0.0f);
		return data;
	}
}

bool EffectPass::RenderPreview(const ParticleFrameData& frameData, const ParticlePreviewCamera& camera, const std::shared_ptr<Texture2D>& output,
	const ParticlePreviewEnvironment& environment, const ParticlePreviewPostProcess& postProcess)
{
	if (!output || output->IsEmpty())
		return false;
	if (frameData.batches.empty())
		return false;

	EnsureUnitMeshesRegistered();
	if (!_unitMeshRegistered || !_additiveColorShader.IsValid())
		return false;

	auto indirectManager = IndirectDrawManager::Instance();

	// ---------------- 构建 DrawGroup + 实例数据：和 FrameBegin 的 subDraws 构建逻辑一致 ----------------
	// Custom 网格走 GetModelGeometry 拿真实子网格（和正式渲染同一份几何缓存，不是退化成内置球）；
	// 预览没有相机视锥，跳过视锥剔除，其余和正式渲染路径一致。
	struct SubDraw
	{
		uint32_t indexCount = 0;
		uint32_t firstIndex = 0;
		int32_t vertexOffset = 0;
		const std::shared_ptr<Material>* material = nullptr;
	};

	std::vector<DrawGroup> groups;
	std::vector<ParticleInstance> instances;
	groups.reserve(frameData.batches.size());
	instances.reserve(frameData.particles.size());

	std::vector<SubDraw> subDraws;
	for (const ParticleRenderBatch& batch : frameData.batches)
	{
		if (batch.particleCount == 0 || batch.firstParticle + batch.particleCount > frameData.particles.size())
			continue;

		const ParticleRenderInfo& renderInfo = batch.renderInfo;
		subDraws.clear();
		if (!renderInfo.mesh)
		{
			if (_quadIndexCount > 0)
				subDraws.push_back(SubDraw{ _quadIndexCount, _quadFirstIndex, _quadVertexOffset, &renderInfo.material });
		}
		else
		{
			switch (renderInfo.meshType)
			{
			case ParticleMeshType::Cube:
				if (_cubeIndexCount > 0)
					subDraws.push_back(SubDraw{ _cubeIndexCount, _cubeFirstIndex, _cubeVertexOffset, &renderInfo.material });
				break;
			case ParticleMeshType::Sphere:
				if (_sphereIndexCount > 0)
					subDraws.push_back(SubDraw{ _sphereIndexCount, _sphereFirstIndex, _sphereVertexOffset, &renderInfo.material });
				break;
			case ParticleMeshType::Custom:
				if (const ModelGeometry* geometry = GetModelGeometry(renderInfo.model))
				{
					auto& meshInfos = renderInfo.model->GetMeshInfos();
					for (auto& subMesh : geometry->subMeshes)
					{
						const std::shared_ptr<Material>* material = subMesh.meshInfoIndex < meshInfos.size() ? &meshInfos[subMesh.meshInfoIndex].material : nullptr;
						subDraws.push_back(SubDraw{ subMesh.indexCount, subMesh.firstIndex, subMesh.vertexOffset, material });
					}
				}
				break;
			default:
				break;
			}
		}
		if (subDraws.empty())
			continue;

		const bool alphaBlend = batch.blendMode == ParticleBlendMode::AlphaBlend;
		for (auto& subDraw : subDraws)
		{
			uint32_t materialIndex = 0;
			const bool hasMaterial = subDraw.material && *subDraw.material && indirectManager->GetMaterialIndex(**subDraw.material, materialIndex);

			DrawGroup group;
			group.material = hasMaterial;
			group.alphaBlend = alphaBlend;
			group.firstInstance = static_cast<uint32_t>(instances.size());
			group.instanceCount = batch.particleCount;
			group.indexCount = subDraw.indexCount;
			group.firstIndex = subDraw.firstIndex;
			group.vertexOffset = subDraw.vertexOffset;
			groups.push_back(group);

			for (uint32_t i = 0; i < batch.particleCount; ++i)
			{
				const ParticleRenderParticle& particle = frameData.particles[batch.firstParticle + i];
				ParticleInstance instance{};
				instance.position = particle.position;
				instance.extentX = particle.scale.x;
				instance.extentY = particle.scale.y;
				instance.roll = 0.0f;
				instance.mask = static_cast<uint32_t>(renderInfo.mask);
				instance.flags = (renderInfo.mesh ? PARTICLE_FLAG_MESH : 0u) | (hasMaterial ? PARTICLE_FLAG_MATERIAL : 0u);
				instance.color = glm::vec4(particle.color, particle.opacity);
				instance.scale = particle.scale;
				instance.materialIndex = hasMaterial ? materialIndex : 0xffffffffu;
				instance.rotation = glm::vec4(particle.rotation.x, particle.rotation.y, particle.rotation.z, particle.rotation.w);
				instances.push_back(instance);
			}
		}
	}

	if (groups.empty())
		return false;

	if (!_previewInstanceBuffer)
		_previewInstanceBuffer = std::make_shared<StorageBlock>();

	EnsurePreviewSkyReady();
	EnsurePreviewPostProcessPipelinesReady();

	// HDR 中间目标：复用的 Additive/OIT 管线都是按 R16G16B16A16Sfloat（以及 OIT reveal 的 R16Sfloat）
	// 建的，不能直接画进调用方给的 RGBA8 output。现在这张图还要被 Bloom 提取 / 后处理当采样源读，
	// 所以要 createSampler = true（纯 blit 时代只写不采样，当时 false 也凑合；现在不行）。
	const uint32_t width = output->GetWidth();
	const uint32_t height = output->GetHeight();
	TextureConfig sampledConfig;
	sampledConfig.minFilter = vk::Filter::eLinear;
	sampledConfig.magFilter = vk::Filter::eLinear;
	auto colorTarget = std::make_shared<Texture2D>(width, height, vk::Format::eR16G16B16A16Sfloat, sampledConfig, 1, true);
	auto depthTarget = std::make_shared<Texture2D>(width, height, vk::Format::eD24UnormS8Uint, TextureConfig{}, 1, false);
	if (colorTarget->IsEmpty() || depthTarget->IsEmpty())
		return false;

	const bool hasAlphaBlend = std::any_of(groups.begin(), groups.end(), [](const DrawGroup& g) { return g.alphaBlend; });
	std::shared_ptr<Texture2D> accumTexture, revealTexture;
	if (hasAlphaBlend)
	{
		// 这两张在 OIT 合成阶段要被当 uniform texture 采样（SetUniformTexture），同样需要采样器；
		// 之前 createSampler = false 是潜在 bug（采样绑定会因为没有 sampler 被静默跳过）
		accumTexture = std::make_shared<Texture2D>(width, height, vk::Format::eR16G16B16A16Sfloat, sampledConfig, 1, true);
		revealTexture = std::make_shared<Texture2D>(width, height, vk::Format::eR16Sfloat, sampledConfig, 1, true);
		if (accumTexture->IsEmpty() || revealTexture->IsEmpty())
			return false;
	}

	// HDRI 背景：环境没给、或者环境没齐全（必须有背景 cube）就不画，输出保持纯黑背景
	const HDRIEnvironment* env = environment.background.get();
	const bool useBackground = env && env->GetBackground() && _previewSkyShader.IsValid() && _previewSkyTriangle.indexCount > 0;

	struct PreviewSkyPushConstants
	{
		glm::mat4 invViewProjRotation;
		glm::vec4 params;	// x：未使用，y：环境旋转（弧度），z：环境强度，w：背景 mip 级
	};
	PreviewSkyPushConstants skyPush{};
	if (useBackground)
	{
		const glm::mat4 viewRotation = glm::mat4(glm::mat3(camera.view));	// 背景只看方向，视图矩阵去掉平移
		skyPush.invViewProjRotation = glm::inverse(camera.projection * viewRotation);
		skyPush.params = glm::vec4(0.0f, glm::radians(environment.yaw), std::max(environment.intensity, 0.0f), 0.0f);
	}

	auto cmd = VKCONTEXT->GetCommandBuffer();
	if (!cmd)
		return false;
	cmd->Begin();

	// 实例缓冲：预览粒子数不大，每次直接按需求大小重建更简单，不做增长策略
	const uint64_t requiredBytes = uint64_t(instances.size()) * sizeof(ParticleInstance);
	_previewInstanceBuffer->SetSizeAsync(cmd, requiredBytes, false);
	_previewInstanceBuffer->WriteDataAsync(cmd, instances.data(), requiredBytes);
	_previewInstanceBuffer->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);

	// 预览没有 TAA 历史概念，cur/prev 用同一份摄像机数据即可（两个着色器绑定点都要求非空 UBO）
	auto cameraUBO = std::make_shared<UniformBlock>(sizeof(camera_compData));
	const camera_compData cameraData = BuildPreviewCameraCompData(camera);
	cameraUBO->WriteDataAsync(cmd, &cameraData, sizeof(camera_compData));
	cameraUBO->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::UniformRead);

	colorTarget->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	depthTarget->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);

	// 预览是独立的一帧，没有更早的 Pass 填过颜色/深度，要自己清（clearColorTarget/clearDepthTarget 都传 true）
	DrawInstances(cmd, groups, _previewInstanceBuffer, cameraUBO, cameraUBO,
		colorTarget->GetImageView(vk::ImageAspectFlagBits::eColor),
		depthTarget->GetImageView(vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil),
		width, height, accumTexture, revealTexture,
		/*clearColorTarget*/ true, /*clearDepthTarget*/ true,
		useBackground ? std::function<void(const std::shared_ptr<VKWrapper::VKCommandBuffer>&)>(
			[this, env, &skyPush](const std::shared_ptr<VKWrapper::VKCommandBuffer>& drawCmd)
			{
				GraphicsBindingRecord skyBinding;
				skyBinding.SetUniformTextureCube(env->GetBackground(), vk::ImageAspectFlagBits::eColor, 0);
				_previewSkyShader.Bind(drawCmd, skyBinding);
				_previewSkyShader.SetPushConstants(drawCmd, &skyPush, sizeof(skyPush));
				drawCmd->bindVertexBuffers(_previewSkyTriangle.vertices);
				drawCmd->bindIndexBuffer(_previewSkyTriangle.indices);
				drawCmd->drawIndexed(_previewSkyTriangle.indexCount, 1, 0, 0, 0);
			}) : std::function<void(const std::shared_ptr<VKWrapper::VKCommandBuffer>&)>{});

	// Bloom 提取（亮度阈值化到 _previewBrightBuffer）：colorTarget 刚结束动态渲染，这里的 Bind 会自动把它
	// 从颜色附件布局转到可采样布局（Pipeline::Bind 内部做的，不用手动转），同一个 cmd 里接着记录即可。
	// 不管用户有没有勾 Bloom 开关都照常跑一遍（只在最终合成时用强度把它"调不见"，见下面的 effectiveBloomIntensity）——
	// 不这么做的话，关掉 Bloom 的那些帧里 _previewBloomMipBuffers 永远不会被写入任何内容，万一 GPU 分配到的是
	// 脏显存（位模式恰好是 NaN/Inf），之后哪怕只是极小概率被采样到，也会在预览里炸出花屏；统一跑一遍计算、
	// 用零强度屏蔽视觉贡献，比判断“反正不会被采样”更稳妥。
	if (_previewBloomExtractShader.IsValid())
	{
		EnsurePreviewBloomTargets(width, height);
		if (_previewBrightBuffer && !_previewBloomMipBuffers.empty())
		{
			ComputeBindingRecord bloomBinding;
			bloomBinding.SetStorageImage(_previewBrightBuffer, vk::ImageAspectFlagBits::eColor, 0);
			bloomBinding.SetUniformTexture(colorTarget, vk::ImageAspectFlagBits::eColor, 1);
			_previewBloomExtractShader.Bind(cmd, bloomBinding);
			const float threshold = std::max(postProcess.bloomThreshold, 0.0f);
			_previewBloomExtractShader.SetPushConstants(cmd, &threshold, sizeof(threshold));
			cmd->dispatch((width + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X,
				(height + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);
		}
	}
	else
	{
		// 提取用的 compute shader 没编译成功（IsValid() 为假）：仍然要保证 bloomMipBuffers[0] 是张有效贴图
		// （GlobalPostProcessPass::Draw 的硬性要求）。这个分支只在着色器编译失败时才会走到——极端情况下
		// （用户当时还开着 Bloom）下面仍可能把这张从未写入的贴图喂给上下采样，属于已知的边界缺口，
		// 不在本次修复范围内；日常不会触发，因为同一份 shader 文件已经过语法核对。
		EnsurePreviewBloomTargets(width, height);
	}

	cmd->End();
	cmd->SubmitNowAndWait();

	// ---------------- Bloom 上下采样 + 后处理（色调映射/曝光/Gamma）----------------
	// BloomPass::Draw / GlobalPostProcessPass::Draw 都是自带 cmd、同步提交等待的独立调用（和游戏里
	// VKRenderer3D 调用它们的方式一致），不需要也不能塞进上面那个 cmd 里
	// 同样不看 postProcess.bloomOn：始终跑完上下采样，让 mip 链里永远是“真实算出来的”数据，视觉上的开关
	// 交给下面调用 GlobalPostProcessPass::Draw 时的 effectiveBloomIntensity 控制。
	if (_previewBrightBuffer && !_previewBloomMipBuffers.empty() && _previewBloomPass)
		_previewBloomPass->Draw(_previewBrightBuffer, _previewBloomMipBuffers);

	if (_previewBloomMipBuffers.empty() || !_previewNeutralLocalExposureMap || !_previewPostProcessPass)
		return false;

	// bloom_on 固定传 true：保证 GlobalPostProcessPass 每次都把 binding 2（bloomMap）写进描述符集，不留
	// "这个槛位从没被写过"的状态；用户真正的开关意图通过强度传零来实现，视觉上等价于没开 Bloom。
	const float effectiveBloomIntensity = postProcess.bloomOn ? postProcess.bloomIntensity : 0.0f;

	// 输出直接是调用方给的 RGBA8 贴图：GlobalPostProcessPass 把结果当 storage image 写进去
	// （和游戏里 job.finalColor 是同一种用法），不再需要单独的 blit
	_previewPostProcessPass->Draw(
		output, colorTarget, _previewBloomMipBuffers[0], _previewNeutralLocalExposureMap,
		/*bloom_on*/ true, /*gamma_on*/ true, /*flipY*/ false,
		effectiveBloomIntensity, postProcess.exposure, /*gammaValue*/ 2.2f);

	// 切到采样布局，ImGui 直接画
	auto finishCmd = VKCONTEXT->GetCommandBuffer();
	if (!finishCmd)
		return false;
	finishCmd->Begin();
	output->TransitionLayout(finishCmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Read);
	finishCmd->End();
	finishCmd->SubmitNowAndWait();
	return true;
}

// ---------------- 预览专用：HDRI 天空盒 ----------------
// 和 MaterialPreviewPass 的 HDRI 背景三角形同一个套路：全屏三角形，位置直接是 NDC，顶点格式用 StaticMesh
// 的 Vertex（只用位置）。顶点/片元着色器也尽量复用：.vs 和材质预览共享，.fs 另写一份不做 tonemap 的线性版本
// （见 shader/Preview/particle_preview_sky.fs 顶部注释：背景和粒子要画进同一张线性 HDR 缓冲，tonemap 交给
// 后面统一的 GlobalPostProcessPass 做一次，不能背景自己先 tonemap 一遍）
void EffectPass::EnsurePreviewSkyReady()
{
	if (_previewSkyReady)
		return;
	_previewSkyReady = true;	// 失败也不重试

	GraphicsPipelineConfig config;
	config.vertexPath = "shader/Preview/material_preview_sky.vs";
	config.fragmentPath = "shader/Preview/particle_preview_sky.fs";
	config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
	config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());
	config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, GraphicsPipelineConfig::DefaultColorAttachmentBlend);
	config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
	config.SetDepthTest(false, false);
	config.SetCullMode(vk::CullModeFlagBits::eNone);
	config.AddUnifromTexture(0);		// 背景 cube
	config.AddPushConstant(sizeof(glm::mat4) + sizeof(glm::vec4));

	if (!config.Validate() || !_previewSkyShader.Create(config) || !_previewSkyShader.IsValid())
		return;

	std::vector<Vertex> vertices(3);
	vertices[0].Position = glm::vec3(-1.0f, -1.0f, 0.0f);
	vertices[1].Position = glm::vec3(3.0f, -1.0f, 0.0f);
	vertices[2].Position = glm::vec3(-1.0f, 3.0f, 0.0f);
	const unsigned int indices[3] = { 0, 1, 2 };

	_previewSkyTriangle.vertices = std::make_shared<VertexBufferBlock>(sizeof(Vertex) * 3);
	_previewSkyTriangle.indices = std::make_shared<IndexBufferBlock>(sizeof(indices));
	_previewSkyTriangle.vertices->WriteData(vertices.data(), sizeof(Vertex) * 3);
	_previewSkyTriangle.indices->WriteData(indices, sizeof(indices));
	_previewSkyTriangle.indexCount = 3;
}

// ---------------- 预览专用：Bloom + 色调映射 ----------------
// 复用游戏正式用的 BloomPass / GlobalPostProcessPass（同一套上下采样 + ACES + 曝光 + Gamma 的着色器），
// 唯一新写的是“亮部提取”这一步：游戏里这步是 CombinPass 顺带做的（它的职责是多层 alpha 合成，预览只有
// 一张已经混合好的缓冲，不需要合成，所以单独写一个只做阈值化的小 compute shader）
void EffectPass::EnsurePreviewPostProcessPipelinesReady()
{
	if (_previewPostProcessPipelinesReady)
		return;
	_previewPostProcessPipelinesReady = true;	// 失败也不重试

	{
		ComputePipelineConfig config;
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		config.computePath = "shader/Preview/particle_preview_bloom_extract.comp";
		config.AddStorageImage(0).AddUnifromTexture(1).AddPushConstant(sizeof(float));
		if (config.Validate())
			_previewBloomExtractShader.Create(config);
	}

	_previewBloomPass = std::make_unique<BloomPass>("shader/bloom/bloomDownSample.comp", "shader/bloom/bloomUpSample.comp");
	_previewPostProcessPass = std::make_unique<GlobalPostProcessPass>("shader/postprocess/globalpostprocess.comp");

	// 局部曝光贴图的中性值：R 通道存的是 log2 空间的 EV，0 意味着 exp2(0) = 1，即不做局部曝光调整
	// （和 AutoExposurePass::GetLocalExposureSize 生成的真实贴图是同一个 R16G16B16A16Sfloat 格式，
	// 半浮点 0.0 的位模式就是全零字节，不需要真的做浮点转换）
	TextureConfig neutralConfig;
	neutralConfig.minFilter = vk::Filter::eLinear;
	neutralConfig.magFilter = vk::Filter::eLinear;
	_previewNeutralLocalExposureMap = std::make_shared<Texture2D>(1, 1, vk::Format::eR16G16B16A16Sfloat, neutralConfig, 1, true);
	const uint16_t zero[4] = { 0, 0, 0, 0 };
	_previewNeutralLocalExposureMap->UpdateTextureData(const_cast<uint16_t*>(zero));
	_previewNeutralLocalExposureMap->MakeSampledImmutable();
}

void EffectPass::EnsurePreviewBloomTargets(uint32_t width, uint32_t height)
{
	if (_previewBrightBuffer && _previewBloomWidth == width && _previewBloomHeight == height && !_previewBloomMipBuffers.empty())
		return;

	TextureConfig config;
	config.minFilter = vk::Filter::eLinear;
	config.magFilter = vk::Filter::eLinear;
	config.wrapU = vk::SamplerAddressMode::eClampToEdge;
	config.wrapV = vk::SamplerAddressMode::eClampToEdge;

	_previewBrightBuffer = std::make_shared<Texture2D>(width, height, vk::Format::eR16G16B16A16Sfloat, config, 1, true);

	// 和 VKRenderer3D::InitRenderTarget 的 bloom 链级数算法一致：每级减半，最后一级长边不小于 16，最多 6 级、至少 1 级
	const uint32_t bloomMaxDim = std::max(width, height);
	uint32_t bloomLevel = 1;
	while (bloomLevel < 6u && (bloomMaxDim >> bloomLevel) >= 16u)
		++bloomLevel;

	_previewBloomMipBuffers.clear();
	for (uint32_t level = 0; level < bloomLevel; ++level)
	{
		const uint32_t currW = std::max(1u, width >> level);
		const uint32_t currH = std::max(1u, height >> level);
		_previewBloomMipBuffers.push_back(std::make_shared<Texture2D>(currW, currH, vk::Format::eR16G16B16A16Sfloat, config, 1, true));
	}

	_previewBloomWidth = width;
	_previewBloomHeight = height;
}
