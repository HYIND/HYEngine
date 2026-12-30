#pragma once

#include "EngineExport.h"
#include "AssetMeta.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "VulkanRenderEngine/Base/Sprite2D.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>
#include <vector>
#include <functional>
#include <unordered_map>
#include <utility>

class HY_ENGINE_API AssetDescription
{
public:
	virtual ~AssetDescription() = default;
	virtual bool LoadFromFile(const std::string& filePath) = 0;
	virtual bool SaveToFile(const std::string& filePath) = 0;
};

class HY_ENGINE_API StaticMeshAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	std::vector<AssetPath>& GetPath();

	void SetPath(const std::vector<AssetPath>& paths);

private:
	std::vector<AssetPath> _paths;
};

class HY_ENGINE_API TextureAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	AssetPath GetPath() const;
	TextureConfig GetConfig() const;

	void SetPath(const AssetPath& assetPath);
	void SetConfig(const TextureConfig& config);

private:
	AssetPath _path;
	TextureConfig _config;
};

// Sprite：原始图片文件 + 导入配置 + 区域列表，和 AnimatedImage 一样一个原始文件对应一个元文件，不依赖 Texture 资产。
// 导入配置只有采样过滤和 sRGB：环绕固定 ClampToEdge、不生成 mip、不开各向异性（区域挨着区域，这些都会采到相邻区域）
class HY_ENGINE_API SpriteAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	AssetPath GetPath() const { return _path; }
	TextureConfig GetConfig() const { return _config; }
	const std::vector<Render2D::SpriteRegion>& GetRegions() const { return _regions; }

	void SetPath(const AssetPath& assetPath) { _path = assetPath; }
	void SetConfig(const TextureConfig& config) { _config = config; }
	void SetRegions(const std::vector<Render2D::SpriteRegion>& regions) { _regions = regions; }

private:
	AssetPath _path;
	TextureConfig _config;
	std::vector<Render2D::SpriteRegion> _regions;
};

// AnimatedImage：原始动图文件 + 导入配置。
// 导入配置只管"图像数据怎么上 GPU"：采样过滤和是否 sRGB；
// 怎么播（循环几次、多快、从哪帧开始）是 AnimatedImagePlayer 组件 / UI 节点的事，不放在资产里
class HY_ENGINE_API AnimatedImageAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	AssetPath GetPath() const { return _path; }
	TextureConfig GetConfig() const { return _config; }

	void SetPath(const AssetPath& assetPath) { _path = assetPath; }
	void SetConfig(const TextureConfig& config) { _config = config; }

private:
	AssetPath _path;
	TextureConfig _config;
};

class HY_ENGINE_API AudioAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	AssetPath GetPath() const;

	void SetPath(const AssetPath& assetPath);

private:
	AssetPath _path;
};

class HY_ENGINE_API MaterialAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	MaterialProperties GetProperties() const;
	std::map<TextureType, AssetGUID> GetTexture() const;

	void SetProperties(const MaterialProperties& prop);
	void SetTexture(TextureType type, const AssetGUID& guid);
	void SetTexture(const std::map<TextureType, AssetGUID>& map);

private:
	MaterialProperties _prop;
	std::map<TextureType, AssetGUID> _dependencyTexture;
};

// 粒子发射器：纯虚拟资产，没有物理源文件，不需要强类型字段——EmitterParams 的编解码已经在
// NParticleEmitterParamsCodec 里实现（借用组件编解码器），这里只是原样存一份 JSON，和
// SceneAssetDescription 是同一个套路。
class HY_ENGINE_API ParticleEmitterAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	nlohmann::json GetJsonData() const;
	void SetJsonData(const nlohmann::json&);

private:
	nlohmann::json _json = nlohmann::json::object();
};

class HY_ENGINE_API AnimationGraphAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	nlohmann::json GetJsonData() const;
	void SetJsonData(const nlohmann::json&);

private:
	nlohmann::json _json = nlohmann::json::object();
};

class HY_ENGINE_API StaticModelAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	std::vector<AssetGUID> GetStaticMesh() const;;
	std::unordered_map<uint32_t, AssetGUID> GetMaterial() const;

	void AddStaticMesh(const AssetGUID& guid);
	void SetMaterial(uint32_t index, const AssetGUID& guid);
	void SetMaterial(const std::unordered_map<uint32_t, AssetGUID>& materials);

private:
	std::vector<AssetGUID> _dependencyStaticMesh;
	std::unordered_map<uint32_t, AssetGUID> _dependencyMaterial;
};

class HY_ENGINE_API SceneAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	nlohmann::json GetJsonData() const;
	void SetJsonData(const nlohmann::json&);

private:
	nlohmann::json _json = nlohmann::json::object();
};

class HY_ENGINE_API ScriptAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	std::string GetSource() const;
	void SetSource(const std::string&);

private:
	std::string _source;
};

class HY_ENGINE_API SkinnedMeshAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	std::vector<AssetPath>& GetPath();

	void SetPath(const std::vector<AssetPath>& paths);

private:
	std::vector<AssetPath> _paths;
};

class HY_ENGINE_API SkinnedModelAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	std::vector<AssetGUID> GetStaticMesh() const;;
	std::unordered_map<uint32_t, AssetGUID> GetMaterial() const;

	void AddStaticMesh(const AssetGUID& guid);
	void SetMaterial(uint32_t index, const AssetGUID& guid);
	void SetMaterial(const std::unordered_map<uint32_t, AssetGUID>& materials);

private:
	std::vector<AssetGUID> _dependencyStaticMesh;
	std::unordered_map<uint32_t, AssetGUID> _dependencyMaterial;
};

class HY_ENGINE_API SkeletonAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	AssetPath GetPath() const;

	void SetPath(const AssetPath& assetPath);

private:
	AssetPath _path;
};

// HDR 环境导入配置：cubeSize 是每面边长的覆盖值，0 表示自动（按源图宽度 / 4 推导）。
// .hdr 是线性数据，没有 sRGB / 环绕 / 过滤这类 2D 贴图配置。
struct HdrEnvironmentConfig
{
	uint32_t cubeSize = 0;
};

class HY_ENGINE_API HdrEnvironmentAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	AssetPath GetPath() const { return _path; }
	HdrEnvironmentConfig GetConfig() const { return _config; }

	void SetPath(const AssetPath& assetPath) { _path = assetPath; }
	void SetConfig(const HdrEnvironmentConfig& config) { _config = config; }

private:
	AssetPath _path;
	HdrEnvironmentConfig _config;
};

class HY_ENGINE_API AnimationClipAssetDescription : public AssetDescription
{
public:
	virtual bool LoadFromFile(const std::string& filePath) override;
	virtual bool SaveToFile(const std::string& filePath) override;

	AssetPath GetPath() const;
	int GetIndex() const;

	void SetPath(const AssetPath& assetPath);
	void SetIndex(int index);

private:
	AssetPath _path;
	int _index = -1;
};
