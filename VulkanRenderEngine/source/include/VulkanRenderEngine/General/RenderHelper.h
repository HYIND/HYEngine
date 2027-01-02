#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/AtlasMap.h"
#include "VulkanRenderEngine/Base/Pipeline.h"
#include "VulkanRenderEngine/General/VKRenderContext.h"
#include "VulkanRenderEngine/General/RenderItem.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/VKWrapper/VKCommandBuffer.h"


class HY_ENGINE_API RenderHelper
{
public:
	static std::shared_ptr<StaticModel> GetFloorModel(const glm::vec2& scale = glm::vec2(1.0f), float textureScale = 1.0f, const AssetGUID& guid = "");
	static std::shared_ptr<StaticModel> GetSphereModel(float radius = 0.5f, int sectors = 36, int stacks = 18, const AssetGUID& guid = "");
	static std::shared_ptr<StaticModel> GetCubeModel(const glm::vec3& scale = glm::vec3(1.0f), float textureScale = 1.0f, const AssetGUID& guid = "");
	static std::shared_ptr<StaticModel> GetCylinderModel(float radius = 0.5f, float height = 1.f, int segments = 36, const AssetGUID& guid = "");

public:
	static std::shared_ptr<Texture2D> GetBlueNoise();
	static std::shared_ptr<Texture2DArray> GetSTBNVec2();
	static std::shared_ptr<Texture3D> GetPerlinNoise();

	// 面光源 LTC 查找表(64x64,真实拟合系数,见 ltc_matrix.hpp):懒加载单例,所有用光照的 Pass 共享同一份
	static std::shared_ptr<Texture2D> GetLTCMat();	// LTC1:逆变换矩阵 M^-1
	static std::shared_ptr<Texture2D> GetLTCAmp();	// LTC2:GGX 范数/菲涅尔/球形视锥裁剪
	static std::shared_ptr<Texture2D> BuildAreaLightTexture(const std::shared_ptr<Texture2D>& source);
};

