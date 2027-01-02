#include "vkstdafx.h"
#include "VulkanRenderEngine/Base/Texture2DArray.h"
#include <stdexcept>
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"
#include "ThreadPool.h"
#include "VulkanRenderEngine/General/ltc_matrix.hpp"

#ifdef far
#undef far
#endif

#ifdef near
#undef near
#endif

std::shared_ptr<StaticModel> RenderHelper::GetFloorModel(const glm::vec2& scale, float textureScale, const AssetGUID& guid)
{
	float planeVertices[] = {
		// positions        
		 0.5f, 0.0f,  0.5f,
		-0.5f, 0.0f, -0.5f,
		-0.5f, 0.0f,  0.5f,

		 0.5f, 0.0f,  0.5f,
		 0.5f, 0.0f, -0.5f,
		-0.5f, 0.0f, -0.5f,
	};
	float planeTextureCoords[] = {
		1.0f, 0.0f,
		0.0f, 1.0f,
		0.0f, 0.0f,

		1.0f, 0.0f,
		1.0f, 1.0f,
		0.0f, 1.0f,
	};
	float planeNormal[] =
	{
		0.0f, 1.0f, 0.0f,
		0.0f, 1.0f, 0.0f,
		0.0f, 1.0f, 0.0f,
		0.0f, 1.0f, 0.0f,
		0.0f, 1.0f, 0.0f,
		0.0f, 1.0f, 0.0f
	};

	std::vector<Vertex> v;
	for (int i = 0; i < sizeof(planeVertices) / (3 * sizeof(float)); i++)
	{
		Vertex temp;
		temp.Position = glm::vec3(planeVertices[3 * i], planeVertices[3 * i + 1], planeVertices[3 * i + 2]);
		temp.TexCoords = glm::vec2(planeTextureCoords[2 * i], planeTextureCoords[2 * i + 1]) * textureScale;
		temp.Normal = glm::vec3(planeNormal[3 * i], planeNormal[3 * i + 1], planeNormal[3 * i + 2]);
		v.push_back(temp);
	}
	std::vector<unsigned int> indices = { 0,1,2,3,4,5 };

	std::shared_ptr<Material> material = std::make_shared<Material>();
	auto floor_mesh = std::make_shared<StaticMesh>(v, indices);
	floor_mesh->CalculateTangentData();
	glm::vec3 floor_scale = glm::vec3(scale.x, 1, scale.y);
	floor_mesh->MakeScale(glm::vec3(floor_scale));

	auto floor_Model = std::make_shared<StaticModel>();
	floor_Model->AddMesh(floor_mesh, material);

	floor_Model->SetAssetGUID(guid);

	return floor_Model;
}

std::shared_ptr<StaticModel> RenderHelper::GetCubeModel(const glm::vec3& scale, float textureScale, const AssetGUID& guid)
{
	static std::vector<glm::vec3> cube_vertices = {
				glm::vec3(-1,-1,-1),
				glm::vec3(1,1,-1),
				glm::vec3(1,-1,-1),
				glm::vec3(-1,1,-1),
				glm::vec3(-1,-1,1),
				glm::vec3(1,-1,1),
				glm::vec3(1,1,1),
				glm::vec3(-1,1,1)
	};
	static std::vector<unsigned int> cube_indices = {
		0,1,2,
		1,0,3,
		4,5,6,
		6,7,4,
		7,3,0,
		0,4,7,
		6,2,1,
		2,6,5,
		0,2,5,
		5,4,0,
		3,6,1,
		6,3,7
	};
	static std::vector<glm::vec2> cubeTextureCoords = {
		glm::vec2(0.0f, 0.0f),
		glm::vec2(1.0f, 1.0f),
		glm::vec2(1.0f, 0.0f),
		glm::vec2(1.0f, 1.0f),
		glm::vec2(0.0f, 0.0f),
		glm::vec2(0.0f, 1.0f),

		//glm::vec2(1, 1),
		//glm::vec2(0, 0),
		//glm::vec2(0, 1),
		//glm::vec2(0, 0),
		//glm::vec2(1, 1),
		//glm::vec2(1, 0),
	};
	static std::vector<glm::vec3> cubeNormal =
	{
		glm::vec3(0.0f, 0.0f, -1.0f),
		glm::vec3(0.0f, 0.0f, 1.0f),
		glm::vec3(-1.0f, 0.0f, 0.0f),
		glm::vec3(1.0f, 0.0f, 0.0f),
		glm::vec3(0.0f, -1.0f, 0.0f),
		glm::vec3(0.0f, 1.0f, 0.0f)
	};

	std::vector<Vertex> vertex;
	std::vector<unsigned int> indices;
	for (int face = 0; face < 6; face++)
	{
		glm::vec3 textureCoordMask = glm::vec3(1) - glm::abs(cubeNormal[face]);
		for (int i = 0; i < 6; i++)
		{
			Vertex temp;
			int index = cube_indices[6 * face + i];
			temp.Position = cube_vertices[index];

			glm::vec2 texcoord;
			glm::vec3 tempMask = textureCoordMask * cube_vertices[index];
			if (tempMask.x == 0) texcoord = glm::vec2(tempMask.z, tempMask.y);
			else if (tempMask.y == 0) texcoord = glm::vec2(tempMask.x, tempMask.z);
			else if (tempMask.z == 0) texcoord = glm::vec2(tempMask.x, tempMask.y);
			texcoord = texcoord * 0.5f + glm::vec2(0.5);
			temp.TexCoords = texcoord * textureScale;
			temp.Normal = cubeNormal[face];
			vertex.push_back(temp);
			indices.push_back(indices.size());
		}
	}


	std::shared_ptr<Material> material = std::make_shared<Material>();
	auto cube_mesh = std::make_shared<StaticMesh>(vertex, indices);
	cube_mesh->CalculateTangentData();
	cube_mesh->MakeScale(scale);

	auto cube_Model = std::make_shared<StaticModel>();
	cube_Model->AddMesh(cube_mesh, material);

	cube_Model->SetAssetGUID(guid);

	return cube_Model;
}

std::shared_ptr<StaticModel> RenderHelper::GetSphereModel(float radius, int sectors, int stacks, const AssetGUID& guid)
{
	std::vector<Vertex> vertices;
	std::vector<unsigned int> indices;

	auto getSphereVertex = [](float radius, float theta, float phi)->glm::vec3 {
		float sinTheta = sin(theta);
		float cosTheta = cos(theta);

		float sinPhi = sin(phi);
		float cosPhi = cos(phi);

		// 计算顶点位置
		float x = radius * sinTheta * cosPhi;
		float y = radius * cosTheta;
		float z = radius * sinTheta * sinPhi;

		return glm::vec3(x, y, z);
		};

	const float PI = 3.14159265359f;
	for (int i = 0; i < stacks; ++i) {
		float theta1 = i * PI / stacks;
		float theta2 = (i + 1) * PI / stacks;

		for (int j = 0; j < sectors; ++j) {
			float phi1 = j * 2 * PI / sectors;
			float phi2 = (j + 1) * 2 * PI / sectors;

			// 四个顶点的位置
			glm::vec3 v1 = getSphereVertex(radius, theta1, phi1);
			glm::vec3 v2 = getSphereVertex(radius, theta1, phi2);
			glm::vec3 v3 = getSphereVertex(radius, theta2, phi1);
			glm::vec3 v4 = getSphereVertex(radius, theta2, phi2);

			// 四个顶点的法线（归一化位置）
			glm::vec3 n1 = glm::normalize(v1);
			glm::vec3 n2 = glm::normalize(v2);
			glm::vec3 n3 = glm::normalize(v3);
			glm::vec3 n4 = glm::normalize(v4);

			// 四个顶点的 UV
			glm::vec2 uv1 = glm::vec2((float)j / sectors, (float)i / stacks);
			glm::vec2 uv2 = glm::vec2((float)(j + 1) / sectors, (float)i / stacks);
			glm::vec2 uv3 = glm::vec2((float)j / sectors, (float)(i + 1) / stacks);
			glm::vec2 uv4 = glm::vec2((float)(j + 1) / sectors, (float)(i + 1) / stacks);

			// ========== 三角形1: v1, v2, v3 ==========
			Vertex vert1, vert2, vert3;

			vert1.Position = v1;
			vert1.Normal = n1;
			vert1.TexCoords = uv1;

			vert2.Position = v2;
			vert2.Normal = n2;
			vert2.TexCoords = uv2;

			vert3.Position = v3;
			vert3.Normal = n3;
			vert3.TexCoords = uv3;

			// 添加三个顶点
			unsigned int baseIndex = vertices.size();
			vertices.push_back(vert1);
			vertices.push_back(vert2);
			vertices.push_back(vert3);

			// 索引：连续三个顶点组成一个三角形
			indices.push_back(baseIndex + 0);
			indices.push_back(baseIndex + 1);
			indices.push_back(baseIndex + 2);

			// ========== 三角形2: v2, v4, v3 ==========
			Vertex vert4, vert5, vert6;

			vert4.Position = v2;
			vert4.Normal = n2;
			vert4.TexCoords = uv2;

			vert5.Position = v4;
			vert5.Normal = n4;
			vert5.TexCoords = uv4;

			vert6.Position = v3;
			vert6.Normal = n3;
			vert6.TexCoords = uv3;

			// 添加三个顶点
			baseIndex = vertices.size();
			vertices.push_back(vert4);
			vertices.push_back(vert5);
			vertices.push_back(vert6);

			indices.push_back(baseIndex + 0);
			indices.push_back(baseIndex + 1);
			indices.push_back(baseIndex + 2);
		}
	}

	std::shared_ptr<Material> material = std::make_shared<Material>();
	auto sphere_mesh = std::make_shared<StaticMesh>(vertices, indices);
	sphere_mesh->CalculateTangentData();

	auto sphere_Model = std::make_shared<StaticModel>();
	sphere_Model->AddMesh(sphere_mesh, material);

	sphere_Model->SetAssetGUID(guid);

	return sphere_Model;
}

std::shared_ptr<StaticModel> RenderHelper::RenderHelper::GetCylinderModel(float radius, float height, int segments, const AssetGUID& guid)
{
	std::vector<Vertex> vertices;
	std::vector<unsigned int> indices;

	float halfHeight = height * 0.5f;

	// ===== 侧面：每个四边形拆成2个三角形，共6个独立顶点 =====
	for (int i = 0; i < segments; i++) {
		float theta1 = (float)i / segments * 2.0f * glm::pi<float>();
		float theta2 = (float)(i + 1) / segments * 2.0f * glm::pi<float>();

		float cos1 = cos(theta1);
		float sin1 = sin(theta1);
		float cos2 = cos(theta2);
		float sin2 = sin(theta2);

		// ===== 三角形1：v0-v1-v2 (完全独立) =====
		Vertex v0, v1, v2;

		// v0: 底部左侧
		v0.Position = glm::vec3(radius * cos1, -halfHeight, radius * sin1);
		v0.Normal = glm::vec3(cos1, 0.0f, sin1);
		v0.TexCoords = glm::vec2((float)i / segments, 0.0f);
		v0.Tangent = glm::vec3(-sin1, 0.0f, cos1);
		v0.Bitangent = glm::vec3(0.0f, 1.0f, 0.0f);

		// v1: 顶部左侧
		v1.Position = glm::vec3(radius * cos1, halfHeight, radius * sin1);
		v1.Normal = glm::vec3(cos1, 0.0f, sin1);
		v1.TexCoords = glm::vec2((float)i / segments, 1.0f);
		v1.Tangent = glm::vec3(-sin1, 0.0f, cos1);
		v1.Bitangent = glm::vec3(0.0f, 1.0f, 0.0f);

		// v2: 底部右侧
		v2.Position = glm::vec3(radius * cos2, -halfHeight, radius * sin2);
		v2.Normal = glm::vec3(cos2, 0.0f, sin2);
		v2.TexCoords = glm::vec2((float)(i + 1) / segments, 0.0f);
		v2.Tangent = glm::vec3(-sin2, 0.0f, cos2);
		v2.Bitangent = glm::vec3(0.0f, 1.0f, 0.0f);

		vertices.push_back(v0);
		vertices.push_back(v1);
		vertices.push_back(v2);

		// ===== 三角形2：v3-v4-v5 (完全独立，与v0,v1,v2不共享) =====
		Vertex v3, v4, v5;

		// v3: 顶部左侧 (位置同v1，但独立顶点)
		v3.Position = glm::vec3(radius * cos1, halfHeight, radius * sin1);
		v3.Normal = glm::vec3(cos1, 0.0f, sin1);
		v3.TexCoords = glm::vec2((float)i / segments, 1.0f);
		v3.Tangent = glm::vec3(-sin1, 0.0f, cos1);
		v3.Bitangent = glm::vec3(0.0f, 1.0f, 0.0f);

		// v4: 顶部右侧
		v4.Position = glm::vec3(radius * cos2, halfHeight, radius * sin2);
		v4.Normal = glm::vec3(cos2, 0.0f, sin2);
		v4.TexCoords = glm::vec2((float)(i + 1) / segments, 1.0f);
		v4.Tangent = glm::vec3(-sin2, 0.0f, cos2);
		v4.Bitangent = glm::vec3(0.0f, 1.0f, 0.0f);

		// v5: 底部右侧 (位置同v2，但独立顶点)
		v5.Position = glm::vec3(radius * cos2, -halfHeight, radius * sin2);
		v5.Normal = glm::vec3(cos2, 0.0f, sin2);
		v5.TexCoords = glm::vec2((float)(i + 1) / segments, 0.0f);
		v5.Tangent = glm::vec3(-sin2, 0.0f, cos2);
		v5.Bitangent = glm::vec3(0.0f, 1.0f, 0.0f);

		vertices.push_back(v3);
		vertices.push_back(v4);
		vertices.push_back(v5);
	}

	// ===== 顶部和底部的三角形（同样完全独立）=====
	// 底部中心
	Vertex bottomCenter;
	bottomCenter.Position = glm::vec3(0.0f, -halfHeight, 0.0f);
	bottomCenter.Normal = glm::vec3(0.0f, -1.0f, 0.0f);
	bottomCenter.TexCoords = glm::vec2(0.5f, 0.5f);
	bottomCenter.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
	bottomCenter.Bitangent = glm::vec3(0.0f, 0.0f, 1.0f);

	// 顶部中心
	Vertex topCenter;
	topCenter.Position = glm::vec3(0.0f, halfHeight, 0.0f);
	topCenter.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
	topCenter.TexCoords = glm::vec2(0.5f, 0.5f);
	topCenter.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
	topCenter.Bitangent = glm::vec3(0.0f, 0.0f, 1.0f);

	for (int i = 0; i < segments; i++) {
		float theta1 = (float)i / segments * 2.0f * glm::pi<float>();
		float theta2 = (float)(i + 1) / segments * 2.0f * glm::pi<float>();

		float cos1 = cos(theta1);
		float sin1 = sin(theta1);
		float cos2 = cos(theta2);
		float sin2 = sin(theta2);

		// ===== 底部三角形：完全独立 =====
		Vertex b0, b1, b2;

		b0 = bottomCenter;  // 复制中心点（独立顶点）

		b1.Position = glm::vec3(radius * cos1, -halfHeight, radius * sin1);
		b1.Normal = glm::vec3(0.0f, -1.0f, 0.0f);
		b1.TexCoords = glm::vec2(0.5f + 0.5f * cos1, 0.5f + 0.5f * sin1);
		b1.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
		b1.Bitangent = glm::vec3(0.0f, 0.0f, 1.0f);

		b2.Position = glm::vec3(radius * cos2, -halfHeight, radius * sin2);
		b2.Normal = glm::vec3(0.0f, -1.0f, 0.0f);
		b2.TexCoords = glm::vec2(0.5f + 0.5f * cos2, 0.5f + 0.5f * sin2);
		b2.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
		b2.Bitangent = glm::vec3(0.0f, 0.0f, 1.0f);

		vertices.push_back(b0);
		vertices.push_back(b1);
		vertices.push_back(b2);

		// ===== 顶部三角形：完全独立 =====
		Vertex t0, t1, t2;

		t0 = topCenter;  // 复制中心点（独立顶点）

		t1.Position = glm::vec3(radius * cos1, halfHeight, radius * sin1);
		t1.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
		t1.TexCoords = glm::vec2(0.5f + 0.5f * cos1, 0.5f + 0.5f * sin1);
		t1.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
		t1.Bitangent = glm::vec3(0.0f, 0.0f, 1.0f);

		t2.Position = glm::vec3(radius * cos2, halfHeight, radius * sin2);
		t2.Normal = glm::vec3(0.0f, 1.0f, 0.0f);
		t2.TexCoords = glm::vec2(0.5f + 0.5f * cos2, 0.5f + 0.5f * sin2);
		t2.Tangent = glm::vec3(1.0f, 0.0f, 0.0f);
		t2.Bitangent = glm::vec3(0.0f, 0.0f, 1.0f);

		vertices.push_back(t0);
		vertices.push_back(t2);
		vertices.push_back(t1);
	}

	for (int i = 0; i < vertices.size(); i++)
		indices.push_back(i);

	std::shared_ptr<Material> material = std::make_shared<Material>();
	auto mesh = std::make_shared<StaticMesh>(vertices, indices);
	mesh->CalculateTangentData();

	auto model = std::make_shared<StaticModel>();
	model->AddMesh(mesh, material);

	model->SetAssetGUID(guid);

	return model;
}

static std::shared_ptr<Texture2D> MakeBlueNoise() {
	static TextureConfig config{
		.minFilter = vk::Filter::eNearest,
		.magFilter = vk::Filter::eNearest,
		.wrapU = vk::SamplerAddressMode::eRepeat,
		.wrapV = vk::SamplerAddressMode::eRepeat,
		.anisotropy = false,
		.gammaCorrection = false,
		.wrapW = vk::SamplerAddressMode::eRepeat
	};
	auto tex = std::make_shared<Texture2D>("noise\\bluenoise64_r8.png");
	tex->MakeSampledImmutable();
	return tex;
}

std::shared_ptr<Texture2D> RenderHelper::GetBlueNoise() {
	static auto tex = MakeBlueNoise();
	return tex;
}

std::shared_ptr<Texture2DArray> RenderHelper::GetSTBNVec2()
{
	static const auto noise = [] {
		TextureConfig config{
			.minFilter = vk::Filter::eNearest,
			.magFilter = vk::Filter::eNearest,
			.anisotropy = false,
			.gammaCorrection = false
		};
		auto tex = Texture2DArray::FromDDS("noise/stbn_vec2_128x128x64_rg8.dds", config);
		if (!tex || tex->GetWidth() != 128 || tex->GetHeight() != 128
			|| tex->GetLayerCount() != 64 || tex->GetFormat() != vk::Format::eR8G8Unorm)
		{
			// Keep the descriptor valid. The shader detects a single layer and uses PCG.
			std::cerr << "Invalid or missing STBN vec2 DDS, falling back to PCG.\n";
			tex = std::make_shared<Texture2DArray>(1, 1, vk::Format::eR8G8Unorm, config);
		}
		if (tex->IsEmpty() || !tex->MakeSampledImmutable())
			throw std::runtime_error("Failed to initialize STBN texture array");
		return tex;
	}();
	return noise;
}

static std::shared_ptr<Texture2D> MakeLTCTexture(const float* data) {
	TextureConfig config{
		.minFilter = vk::Filter::eLinear,
		.magFilter = vk::Filter::eLinear,
		.wrapU = vk::SamplerAddressMode::eClampToEdge,
		.wrapV = vk::SamplerAddressMode::eClampToEdge
	};
	auto tex = std::make_shared<Texture2D>(64, 64, vk::Format::eR32G32B32A32Sfloat, config);
	tex->UpdateTextureData((void*)data);
	tex->MakeSampledImmutable();
	return tex;
}

std::shared_ptr<Texture2D> RenderHelper::GetLTCMat() {
	static auto tex = MakeLTCTexture(LTC1);
	return tex;
}

std::shared_ptr<Texture2D> RenderHelper::GetLTCAmp() {
	static auto tex = MakeLTCTexture(LTC2);
	return tex;
}

// ---------------- 面光源纹理的高斯 mip 链 ----------------
// 为什么不用 Texture2D::GenerateTextureMipMaps:那条链是逐级 vkCmdBlitImage 的 2×2 线性降采样,
// 等效核是 box(频域带旁瓣,不是高斯的近似)。面光源贴图是「一整片发光表面」,低 mip 会被当成
// 这片光源的平均色来用,box 核在大范围平均上会出现方块感和亮度阶梯,高斯核没有旁瓣、
// 金字塔逐级累积出来的 sigma 又正好和尺度同步,才是这里该有的预滤波。
//
// 为什么中间图必须是 RGBA16F:引擎的 VmaImage::GetImageUsageFlagsForFormat 只给「线性(float)格式」
// 的 usage 里加 STORAGE,RGBA8 的 colorUsage 没有 eStorage —— 拿 RGBA8 当 storage image 绑会直接失败。
// 16F 存 8bit 数值是无损的(尾数足够表示 0~255),靠 NEAREST 的 1:1 blit 来回搬不会掉精度。
namespace
{
	struct AreaLightMipParams
	{
		float sigma = 1.0f;			// 以「源级 texel」为单位的 sigma
		uint32_t kernelRadius = 2;	// 以「源级 texel」为单位的核半径:radius=2 时 5×5 覆盖 4×4 源 texel
		uint32_t srcLevel = 0;
		uint32_t srgb = 0;			// 1 = 贴图按 sRGB 编码存放,卷积前后要解码/编码(在线性空间求平均)
	};

	std::shared_ptr<ComputePipeline> GetAreaLightGaussMipPipeline()
	{
		static std::shared_ptr<ComputePipeline> pipeline = []()
			{
				auto p = std::make_shared<ComputePipeline>();
				ComputePipelineConfig config;
				config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
				config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
				config.computePath = "shader/Filter/AreaLightGaussMip.comp";
				config.AddUnifromBuffer(0).AddStorageImage(1).AddUnifromTexture(2);
				if (config.Validate())
					p->Create(config);
				return p;
			}();
		return pipeline;
	}

	// 单级 1:1 搬运。Texture2D::BlitImageAsync / CopyTextureAsync 都只处理 level 0,这里要按级来。
	// 必须 NEAREST:两边格式的 texel block 大小不同(16F 是 8 字节、RGBA8 是 4 字节),规范不允许 linear。
	// 尺寸相同所以最近邻采样就是逐 texel 精确拷贝
	bool BlitMipLevel(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		const std::shared_ptr<Texture2D>& src, uint32_t srcLevel,
		const std::shared_ptr<Texture2D>& dst, uint32_t dstLevel,
		uint32_t width, uint32_t height)
	{
		if (!cmd || !src || !dst)
			return false;

		auto srcImage = src->GetImageSharedPtr();
		auto dstImage = dst->GetImageSharedPtr();
		if (!srcImage || !dstImage)
			return false;

		src->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Transfer, ImageLayout::BindUsage::Read, srcLevel);
		dst->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Transfer, ImageLayout::BindUsage::Write, dstLevel);

		std::array<vk::Offset3D, 2> offsets = {
			vk::Offset3D{ 0, 0, 0 },
			vk::Offset3D{ static_cast<int32_t>(width), static_cast<int32_t>(height), 1 }
		};

		vk::ImageBlit region = {};
		region.setSrcSubresource(vk::ImageSubresourceLayers()
			.setAspectMask(vk::ImageAspectFlagBits::eColor)
			.setMipLevel(srcLevel)
			.setBaseArrayLayer(0)
			.setLayerCount(1));
		region.setSrcOffsets(offsets);
		region.setDstSubresource(vk::ImageSubresourceLayers()
			.setAspectMask(vk::ImageAspectFlagBits::eColor)
			.setMipLevel(dstLevel)
			.setBaseArrayLayer(0)
			.setLayerCount(1));
		region.setDstOffsets(offsets);

		cmd->blitImage(
			srcImage->GetHandle(), vk::ImageLayout::eTransferSrcOptimal,
			dstImage->GetHandle(), vk::ImageLayout::eTransferDstOptimal,
			region, vk::Filter::eNearest);
		return true;
	}

	// 逐级构建:level L 只在 level L-1 上做一次 5×5 高斯 + 2:1 下采样,两张中间图交替持有各级。
	// 交替而不是原地:同一张 image 的相邻级不能同时被当 sampled 和 storage(规范按子资源限制),分图最稳。
	bool BuildAreaLightGaussMipChain(const std::shared_ptr<Texture2D>& dest)
	{
		if (!dest || dest->IsEmpty())
			return false;

		const uint32_t levelCount = dest->GetMaxLevel();
		if (levelCount <= 1)
			return true;

		auto pipeline = GetAreaLightGaussMipPipeline();
		if (!pipeline || !pipeline->IsValid())
			return false;

		// 只接 8bit RGBA 贴图(面光源贴图的实际形态)。其它格式(R8/RGB8/浮点)回落到原来的 box 链:
		// 中间图是 RGBA16F,和单通道/三通道格式之间 blit 的通道映射由实现决定,不值得在这种边缘格式上赌
		const vk::Format format = dest->GetFormat();
		if (format != vk::Format::eR8G8B8A8Unorm && format != vk::Format::eR8G8B8A8Srgb)
			return false;

		const uint32_t width = dest->GetWidth();
		const uint32_t height = dest->GetHeight();
		if (width == 0 || height == 0)
			return false;

		TextureConfig scratchConfig;
		scratchConfig.minFilter = vk::Filter::eLinear;
		scratchConfig.magFilter = vk::Filter::eLinear;
		scratchConfig.wrapU = vk::SamplerAddressMode::eClampToEdge;
		scratchConfig.wrapV = vk::SamplerAddressMode::eClampToEdge;

		auto scratchA = std::make_shared<Texture2D>(width, height, vk::Format::eR16G16B16A16Sfloat, scratchConfig, levelCount);
		auto scratchB = std::make_shared<Texture2D>(width, height, vk::Format::eR16G16B16A16Sfloat, scratchConfig, levelCount);
		if (!scratchA || scratchA->IsEmpty() || !scratchB || scratchB->IsEmpty())
			return false;

		auto cmd = VKCONTEXT->GetCommandBuffer();
		if (!cmd)
			return false;

		const bool srgb = dest->GetFormat() == vk::Format::eR8G8B8A8Srgb;

		// level 0 原样搬进中间图(blit 不做 sRGB 解码,数值原封不动;后面的解码/编码由 shader 负责)
		if (!BlitMipLevel(cmd, dest, 0, scratchA, 0, width, height))
			return false;

		AreaLightMipParams params;
		params.srgb = srgb ? 1u : 0u;

		// UBO 保活到 Submit 之后:它们只在 descriptor 里记录 buffer 句柄,GPU 执行时还得读
		std::vector<std::shared_ptr<UniformBlock>> paramBlocks;
		paramBlocks.reserve(levelCount);

		std::vector<std::shared_ptr<Texture2D>> owner(levelCount);
		owner[0] = scratchA;

		auto src = scratchA;
		auto dst = scratchB;

		for (uint32_t level = 1; level < levelCount; ++level)
		{
			const uint32_t srcLevel = level - 1;
			const uint32_t outWidth = std::max(1u, width >> level);
			const uint32_t outHeight = std::max(1u, height >> level);

			// 源绑的是整条 mip 链的采样视图(textureLod 显式指定级),描述符的 imageLayout 覆盖全部子资源,
			// 所以这里要把所有级都转到 SHADER_READ_ONLY,不能只转 srcLevel
			src->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Sample);
			dst->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write, level);

			params.srcLevel = srcLevel;

			auto paramBlock = std::make_shared<UniformBlock>(sizeof(params));
			paramBlock->WriteDataAsync(cmd, &params, sizeof(params));

			ComputeBindingRecord binding;
			binding.SetUniformBlock(paramBlock, 0);
			// 只绑目标级这一级:imageStore 只能写 view 的 base level
			binding.SetStorageImageLevel(dst, vk::ImageAspectFlagBits::eColor, level, 1, 1);
			binding.SetUniformTexture(src, vk::ImageAspectFlagBits::eColor, 2);

			pipeline->Bind(cmd, binding);

			cmd->dispatch(
				(outWidth + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X,
				(outHeight + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y,
				1);

			paramBlocks.push_back(paramBlock);
			owner[level] = dst;

			std::swap(src, dst);
		}

		// 逐级搬回目标纹理(dest 的 level 0 已有内容,只补 1..N)
		for (uint32_t level = 1; level < levelCount; ++level)
		{
			const uint32_t outWidth = std::max(1u, width >> level);
			const uint32_t outHeight = std::max(1u, height >> level);
			if (!BlitMipLevel(cmd, owner[level], level, dest, level, outWidth, outHeight))
				return false;
		}

		if (cmd->IsRecording())
			cmd->SubmitNowAndWait();

		return true;
	}
}

std::shared_ptr<Texture2D> RenderHelper::BuildAreaLightTexture(const std::shared_ptr<Texture2D>& source) {
	if (!source || source->IsEmpty())
		return nullptr;

	constexpr uint32_t kAreaLightTextureSize = 512;
	// log2(512) + 1 = 10 级;尺寸以后想改就用 std::log2,这里先按固定512写死,和上面的常量对应
	constexpr uint32_t kAreaLightTextureMaxLevel = 10;

	TextureConfig config = source->GetConfig();
	config.minFilter = vk::Filter::eLinear;
	config.magFilter = vk::Filter::eLinear;

	auto dest = std::make_shared<Texture2D>(kAreaLightTextureSize, kAreaLightTextureSize, source->GetFormat(), config, kAreaLightTextureMaxLevel);
	if (!dest || dest->IsEmpty())
		return nullptr;
	if (!Texture2D::BlitImage(source, dest, vk::Filter::eLinear))
		return nullptr;

	// 高斯金字塔;构建不了(中间图创建失败 / shader 没加载)就回落到原来那条 box 链,不改变既有行为
	if (!BuildAreaLightGaussMipChain(dest))
		dest->GenerateTextureMipMaps();

	dest->MakeSampledImmutable();
	return dest;
}


static std::shared_ptr<Texture3D> MakePerlinNoise() {
	static TextureConfig config{
		.minFilter = vk::Filter::eLinear,
		.magFilter = vk::Filter::eLinear,
		.wrapU = vk::SamplerAddressMode::eRepeat,
		.wrapV = vk::SamplerAddressMode::eRepeat,
		.anisotropy = false,
		.gammaCorrection = false,
		.wrapW = vk::SamplerAddressMode::eRepeat
	};
	auto tex = std::make_shared<Texture3D>("noise\\fractal_shape_128.dds", vk::Format::eR8Unorm, config);
	tex->MakeSampledImmutable();
	return tex;
}

std::shared_ptr<Texture3D> RenderHelper::GetPerlinNoise() {
	static auto tex = MakePerlinNoise();
	return tex;
}
