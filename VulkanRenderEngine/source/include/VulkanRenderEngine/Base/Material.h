#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"
#include <string>
#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <atomic>
#include "CommonData/AssetGUIDDef.h"
#include "Texture2D.h"

enum class TextureType
{
	Albedo = 0,
	Metallic,
	Roughness,
	Normal,
	AO,
	Emissive,
	MetallicRoughness,
	Height,
	Opacity
};

// 使用透明纹理的方式
enum class AlphaMode : uint32_t
{
	Opaque = 0,		// 完全忽略透明纹理
	Mask,			// 遮罩模式，根据阈值决定是否显示（0或1）
	Blend
};

struct HY_ENGINE_API MaterialProperties
{
	// PBR属性
	glm::vec3 albedo = glm::vec3(1.0f);
	float metallic = 0.02f;					// 金属度 (0-1)
	float roughness = 0.6f;					// 粗糙度 (0-1)
	float ambientOcclusion = 1.0f;			// 环境光遮蔽


	// 透明属性
	float opacity = 1.0f;
	// 折射属性
	float IOR = 1.f;			// 折射率，决定折射角度，详情查IOR折射率表

	glm::vec3 emissionColor = glm::vec3(0.f);
	float emissionStrength = 1.0f;

	AlphaMode alphamode = AlphaMode::Opaque;	// 透明纹理使用模式
	float maskthreshold = 0.5f;					// Mask模式下的阈值

	bool twosided = false;		//绘制双面

	glm::vec2 uvScale = glm::vec2(1.0f, 1.0f);
	glm::vec2 uvOffset = glm::vec2(0.0f, 0.0f);
};

struct alignas(16) MaterialData
{
	glm::vec3 albedo = glm::vec3(1.0f);
	float metallic = 0.0f;
	float roughness = 0.5f;
	float ambientOcclusion = 1.0f;

	float opacity = 1.0f;
	float IOR = 1.f;

	glm::vec3 emissionColor = glm::vec3(0.f);
	float emissionStrength = 1.0f;

	glm::vec2 uvScale = glm::vec2(1.0f, 1.0f);
	glm::vec2 uvOffset = glm::vec2(0.0f, 0.0f);

	AlphaMode alphamode = AlphaMode::Opaque;
	float maskthreshold = 0.5f;

	int twosided = 0;

	uint32_t texture_albedo_count = 0;
	uint32_t texture_metallic_count = 0;
	uint32_t texture_roughness_count = 0;
	uint32_t texture_normal_count = 0;
	uint32_t texture_ao_count = 0;
	uint32_t texture_emissive_count = 0;
	uint32_t texture_metallicroughness_count = 0;
	uint32_t texture_height_count = 0;
	uint32_t texture_opacity_count = 0;

	uint32_t texture_albedo;
	uint32_t texture_metallic;
	uint32_t texture_roughness;
	uint32_t texture_ao;
	uint32_t texture_normal;
	uint32_t texture_emissive;
	uint32_t texture_metallicroughness;
	uint32_t texture_height;
	uint32_t texture_opacity;

};

struct alignas(16) ShadowMaterialData
{
	float opacity = 1.0f;
	AlphaMode alphamode = AlphaMode::Opaque;
	float maskthreshold = 0.5f;

	uint32_t texture_albedo_count = 0;
	uint32_t texture_opacity_count = 0;

	uint32_t texture_albedo;
	uint32_t texture_opacity;

	float padding = 0.0f;
	alignas(8) glm::vec2 uvScale = glm::vec2(1.0f, 1.0f);
	glm::vec2 uvOffset = glm::vec2(0.0f, 0.0f);
};

static_assert(offsetof(MaterialData, uvScale) == 48 && offsetof(MaterialData, uvOffset) == 56 && sizeof(MaterialData) == 160,
	"MaterialData layout must match shader/dataDef/materialDataDef.comp");
static_assert(offsetof(ShadowMaterialData, uvScale) == 32 && offsetof(ShadowMaterialData, uvOffset) == 40 && sizeof(ShadowMaterialData) == 48,
	"ShadowMaterialData layout must match shader/dataDef/ShadowMaterialDataDef.comp");


class HY_ENGINE_API Material
{
public:
	Material();
	explicit Material(const MaterialProperties& props);
	~Material();

	// 添加纹理
	void SetTexture(TextureType type, std::shared_ptr<Texture2D> texture);

	// 设置属性
	void SetProperty(const MaterialProperties& props);
	void SetAlbedo(const glm::vec3& albedo);
	void SetMetallic(float metallic);
	void SetRoughness(float roughness);
	void SetAmbientOcclusion(float ambientOcclusion);
	void SetOpacity(float opacity);
	void SetIOR(float IOR);
	void SetAlpahMode(AlphaMode mode);
	void SetMaskThreshold(float value);
	void SetTwoSided(bool value);
	void SetEmissionColor(const glm::vec3& color);
	void SetEmissionStrength(float value);
	void SetUVScale(const glm::vec2& scale);
	void SetUVOffset(const glm::vec2& offset);

	// 获取属性
	MaterialProperties GetProperties() const;
	glm::vec3 GetAlbedo() const;
	float GetMetallic() const;
	float GetRoughness() const;
	float GetAmbientOcclusion() const;
	float GetOpacity() const;
	float GetIOR() const;
	AlphaMode GetAlphaMode() const;
	float GetMaskThreshold() const;
	bool GetTwoSided() const;
	glm::vec3 GetEmissionColor() const;
	float GetEmissionStrength() const;
	glm::vec2 GetUVScale() const;
	glm::vec2 GetUVOffset() const;

	uint32_t GetVersion() const;
	const std::string& GetUUID() const;
	void SetAssetGUID(const AssetGUID& guid);
	const AssetGUID& GetAssetGUID() const;

	std::map<TextureType, std::shared_ptr<Texture2D>> GetTextures() const;
	MaterialData GetMaterialCompData();
	void GetMaterialCompData(MaterialData& comp_data);

	ShadowMaterialData GetShadowMaterialCompData();
	void GetShadowMaterialCompData(ShadowMaterialData& comp_data);

	// 克隆
	std::shared_ptr<Material> Clone() const;

	void SetNeedUpdateIndirectDraw(bool value);
	bool GetNeedUpdateIndirectDraw() const;

private:
	void SetChange();

private:
	std::string _uuid;
	AssetGUID _assetGUID;

	mutable std::mutex _mutex;
	MaterialProperties _properties;
	std::map<TextureType, std::shared_ptr<Texture2D>> _textures;

	std::atomic<bool> needUpdateIndirectDraw{ true };
	std::atomic<uint32_t> _version{ 0 };
};
