#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include "Project/AssetDescription.h"

using Json = nlohmann::json;
namespace fs = std::filesystem;


NLOHMANN_JSON_SERIALIZE_ENUM(AlphaMode, {
	{AlphaMode::Opaque, "Opaque"},
	{AlphaMode::Mask, "Mask"},
	{AlphaMode::Blend, "Blend"}
	})

	NLOHMANN_JSON_SERIALIZE_ENUM(TextureType, {
	{TextureType::Albedo, "Albedo"},
	{TextureType::Metallic, "Metallic"},
	{TextureType::Roughness, "Roughness"},
	{TextureType::Normal, "Normal"},
	{TextureType::AO, "AO"},
	{TextureType::Emissive, "Emissive"},
	{TextureType::MetallicRoughness, "MetallicRoughness"},
	{TextureType::Height, "Height"},
	{TextureType::Opacity, "Opacity"},
		})

		namespace nlohmann {
	template<>
	struct adl_serializer<glm::vec3> {
		static void to_json(Json& j, const glm::vec3& v) {
			j = Json{ v.x, v.y, v.z };
		}

		static void from_json(const Json& j, glm::vec3& v) {
			j.at(0).get_to(v.x);
			j.at(1).get_to(v.y);
			j.at(2).get_to(v.z);
		}
	};

	template<>
	struct adl_serializer<glm::vec2> {
		static void to_json(Json& j, const glm::vec2& v) {
			j = Json{ v.x, v.y };
		}

		static void from_json(const Json& j, glm::vec2& v) {
			j.at(0).get_to(v.x);
			j.at(1).get_to(v.y);
		}
	};
}

void to_json(Json& j, const MaterialProperties& p) {
	j = Json{
		{"albedo", p.albedo},
		{"metallic", p.metallic},
		{"roughness", p.roughness},
		{"ambientOcclusion", p.ambientOcclusion},
		{"opacity", p.opacity},
		{"IOR", p.IOR},
		{"alphamode", p.alphamode},
		{"maskthreshold", p.maskthreshold},
		{"twosided", p.twosided},
		{"emissionColor", p.emissionColor},
		{"emissionStrength", p.emissionStrength},
		{"uvScale", p.uvScale},
		{"uvOffset", p.uvOffset}
	};
}

void from_json(const Json& j, MaterialProperties& p) {
	// 基础属性
	j.at("albedo").get_to(p.albedo);
	j.at("metallic").get_to(p.metallic);
	j.at("roughness").get_to(p.roughness);
	j.at("ambientOcclusion").get_to(p.ambientOcclusion);
	j.at("opacity").get_to(p.opacity);
	j.at("IOR").get_to(p.IOR);
	j.at("alphamode").get_to(p.alphamode);
	j.at("maskthreshold").get_to(p.maskthreshold);
	j.at("twosided").get_to(p.twosided);
	if (j.contains("emissionColor")) j.at("emissionColor").get_to(p.emissionColor);
	if (j.contains("emissionStrength")) j.at("emissionStrength").get_to(p.emissionStrength);
	if (j.contains("uvScale")) j.at("uvScale").get_to(p.uvScale);
	if (j.contains("uvOffset")) j.at("uvOffset").get_to(p.uvOffset);
}

static bool LoadJsonFile(const std::string& filePath, Json& j)
{
	if (!fs::exists(filePath)) return false;

	std::ifstream file(filePath);
	if (!file.is_open()) return false;

	try
	{
		file >> j;
	}
	catch (const std::exception&)
	{
		return false;
	}
	return true;
}

static bool SaveJsonFile(const std::string& filePath, const Json& j, int indent = -1)
{
	std::ofstream file(filePath);
	if (!file.is_open()) return false;

	try
	{
		file << j.dump(indent);
	}
	catch (const std::exception&)
	{
		return false;
	}
	return true;
}

static bool LoadSourceFile(const std::string& filePath, std::string& content)
{
	try
	{
		if (!fs::exists(filePath)) return false;

		std::ifstream file;
		file.exceptions(std::ifstream::badbit);

		file.open(filePath);
		if (!file)
			return false;

		std::stringstream stream;
		stream << file.rdbuf();
		file.close();

		content = stream.str();
	}
	catch (std::ifstream::failure e) {
		return false;
	}

	return true;
}

static bool SaveSourceFile(const std::string& filePath, const std::string& content)
{
	try
	{
		std::ofstream file;
		file.exceptions(std::ifstream::badbit);

		file.open(filePath);
		if (!file)
			return false;

		file << content;
	}
	catch (const std::exception&)
	{
		return false;
	}
	return true;
}

bool StaticMeshAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	if (content.contains("StaticMeshes"))
	{
		for (const auto& a : content["StaticMeshes"])
		{
			auto path = a.value("path", "");
			if (path.empty()) continue;
			_paths.push_back(std::move(path));
		}
	}

	return true;
}

bool StaticMeshAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;
	for (const auto& path : _paths)
	{
		Json a;
		a["path"] = path;
		content["StaticMeshes"].push_back(a);
	}

	return SaveJsonFile(filePath, content);
}

std::vector<AssetPath>& StaticMeshAssetDescription::GetPath() { return _paths; }

void StaticMeshAssetDescription::SetPath(const std::vector<AssetPath>& paths)
{
	_paths = paths;
}

bool TextureAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	if (content.contains("TextureSetting"))
	{
		auto& a = content["TextureSetting"];
		_path = a.value("path", "");
		_config.minFilter = a.value("minFilter", _config.minFilter);
		_config.magFilter = a.value("magFilter", _config.magFilter);
		_config.wrapU = a.value("wrapU", _config.wrapU);
		_config.wrapV = a.value("wrapV", _config.wrapV);
		_config.anisotropy = a.value("anisotropy", _config.anisotropy);
		_config.gammaCorrection = a.value("gammaCorrection", _config.gammaCorrection);
	}

	return true;
}

bool TextureAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;

	{
		Json a;
		a["path"] = _path;
		a["minFilter"] = _config.minFilter;
		a["magFilter"] = _config.magFilter;
		a["wrapU"] = _config.wrapU;
		a["wrapV"] = _config.wrapV;
		a["anisotropy"] = _config.anisotropy;
		a["gammaCorrection"] = _config.gammaCorrection;
		content["TextureSetting"] = a;
	}

	return SaveJsonFile(filePath, content);
}

AssetPath TextureAssetDescription::GetPath() const { return _path; }

TextureConfig TextureAssetDescription::GetConfig() const { return _config; }

void TextureAssetDescription::SetPath(const AssetPath& assetPath) { _path = assetPath; }

void TextureAssetDescription::SetConfig(const TextureConfig& config) { _config = config; }

namespace
{
	Json EncodeVec(const float* v, int count)
	{
		Json array = Json::array();
		for (int i = 0; i < count; ++i)
			array.push_back(v[i]);
		return array;
	}

	void DecodeVec(const Json& j, const char* key, float* v, int count)
	{
		if (!j.contains(key) || !j[key].is_array() || j[key].size() != static_cast<size_t>(count))
			return;
		for (int i = 0; i < count; ++i)
		{
			if (j[key][i].is_number())
				v[i] = j[key][i].get<float>();
		}
	}

	Json EncodeTextureConfig(const TextureConfig& config)
	{
		// 2D 图像（Sprite / 动图）只用得到过滤方式和 sRGB（环绕、各向异性固定）
		Json a;
		a["minFilter"] = config.minFilter;
		a["magFilter"] = config.magFilter;
		a["gammaCorrection"] = config.gammaCorrection;
		return a;
	}

	void DecodeTextureConfig(const Json& a, TextureConfig& config)
	{
		config.minFilter = a.value("minFilter", config.minFilter);
		config.magFilter = a.value("magFilter", config.magFilter);
		config.gammaCorrection = a.value("gammaCorrection", config.gammaCorrection);
	}
}

bool SpriteAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	_path.clear();
	_regions.clear();

	if (content.contains("SpriteSetting") && content["SpriteSetting"].is_object())
	{
		const auto& a = content["SpriteSetting"];
		_path = a.value("path", "");
		DecodeTextureConfig(a, _config);
		if (a.contains("regions") && a["regions"].is_array())
		{
			for (const auto& r : a["regions"])
			{
				if (!r.is_object())
					continue;
				Render2D::SpriteRegion region;
				region.name = r.value("name", std::string());
				DecodeVec(r, "rect", &region.rect.x, 4);
				DecodeVec(r, "pivot", &region.pivot.x, 2);
				DecodeVec(r, "border", &region.border.x, 4);
				_regions.push_back(std::move(region));
			}
		}
	}
	return true;
}

bool SpriteAssetDescription::SaveToFile(const std::string& filePath)
{
	Json regions = Json::array();
	for (const auto& region : _regions)
	{
		regions.push_back(Json{
			{ "name", region.name },
			{ "rect", EncodeVec(&region.rect.x, 4) },
			{ "pivot", EncodeVec(&region.pivot.x, 2) },
			{ "border", EncodeVec(&region.border.x, 4) }
			});
	}

	Json a = EncodeTextureConfig(_config);
	a["path"] = _path;
	a["regions"] = std::move(regions);

	Json content;
	content["SpriteSetting"] = std::move(a);
	return SaveJsonFile(filePath, content, 1);
}

bool AnimatedImageAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	if (content.contains("AnimatedImageSetting") && content["AnimatedImageSetting"].is_object())
	{
		const auto& a = content["AnimatedImageSetting"];
		_path = a.value("path", "");
		DecodeTextureConfig(a, _config);
	}
	return true;
}

bool AnimatedImageAssetDescription::SaveToFile(const std::string& filePath)
{
	Json a = EncodeTextureConfig(_config);
	a["path"] = _path;

	Json content;
	content["AnimatedImageSetting"] = std::move(a);
	return SaveJsonFile(filePath, content);
}

bool AudioAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	if (content.contains("AudioSetting"))
	{
		auto& a = content["AudioSetting"];
		_path = a.value("path", "");
	}

	return true;
}

bool AudioAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;

	{
		Json a;
		a["path"] = _path;
		content["AudioSetting"] = a;
	}

	return SaveJsonFile(filePath, content);
}

AssetPath AudioAssetDescription::GetPath() const { return _path; }

void AudioAssetDescription::SetPath(const AssetPath& assetPath) { _path = assetPath; }

bool MaterialAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;
	_prop = content["prop"].get<MaterialProperties>();
	_dependencyTexture = content["dependency"].get<std::map<TextureType, AssetGUID>>();
	return true;
}

bool MaterialAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;
	content["prop"] = _prop;
	content["dependency"] = _dependencyTexture;
	return SaveJsonFile(filePath, content);
}

MaterialProperties MaterialAssetDescription::GetProperties() const { return _prop; }

std::map<TextureType, AssetGUID> MaterialAssetDescription::GetTexture() const { return _dependencyTexture; }

void MaterialAssetDescription::SetProperties(const MaterialProperties& prop) { _prop = prop; }

void MaterialAssetDescription::SetTexture(TextureType type, const AssetGUID& guid) { _dependencyTexture[type] = guid; }

void MaterialAssetDescription::SetTexture(const std::map<TextureType, AssetGUID>& map) { _dependencyTexture = map; }

bool ParticleEmitterAssetDescription::LoadFromFile(const std::string& filePath)
{
	return LoadJsonFile(filePath, _json);
}

bool ParticleEmitterAssetDescription::SaveToFile(const std::string& filePath)
{
	return SaveJsonFile(filePath, _json);
}

nlohmann::json ParticleEmitterAssetDescription::GetJsonData() const { return _json; }

void ParticleEmitterAssetDescription::SetJsonData(const Json& j) { _json = j; }

bool AnimationGraphAssetDescription::LoadFromFile(const std::string& filePath)
{
	return LoadJsonFile(filePath, _json);
}

bool AnimationGraphAssetDescription::SaveToFile(const std::string& filePath)
{
	return SaveJsonFile(filePath, _json);
}

nlohmann::json AnimationGraphAssetDescription::GetJsonData() const { return _json; }

void AnimationGraphAssetDescription::SetJsonData(const Json& j) { _json = j; }

bool StaticModelAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;
	_dependencyStaticMesh = content["meshes"].get<std::vector<AssetGUID>>();
	_dependencyMaterial = content["materials"].get<std::unordered_map<uint32_t, AssetGUID>>();
	return true;
}

bool StaticModelAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;
	content["meshes"] = _dependencyStaticMesh;
	content["materials"] = _dependencyMaterial;
	return SaveJsonFile(filePath, content);
}

std::vector<AssetGUID> StaticModelAssetDescription::GetStaticMesh() const { return _dependencyStaticMesh; }

std::unordered_map<uint32_t, AssetGUID> StaticModelAssetDescription::GetMaterial() const { return _dependencyMaterial; }

void StaticModelAssetDescription::AddStaticMesh(const AssetGUID& guid) { _dependencyStaticMesh.push_back(guid); }

void StaticModelAssetDescription::SetMaterial(uint32_t index, const AssetGUID& guid) { _dependencyMaterial[index] = guid; }

void StaticModelAssetDescription::SetMaterial(const std::unordered_map<uint32_t, AssetGUID>& materials) { _dependencyMaterial = materials; }

bool SceneAssetDescription::LoadFromFile(const std::string& filePath)
{
	return LoadJsonFile(filePath, _json);
}

bool SceneAssetDescription::SaveToFile(const std::string& filePath)
{
	return SaveJsonFile(filePath, _json);
}

nlohmann::json SceneAssetDescription::GetJsonData() const
{
	return _json;
}

void SceneAssetDescription::SetJsonData(const Json& j)
{
	_json = j;
}

bool ScriptAssetDescription::LoadFromFile(const std::string& filePath)
{
	return LoadSourceFile(filePath, _source);
}

bool ScriptAssetDescription::SaveToFile(const std::string& filePath)
{
	return SaveSourceFile(filePath, _source);
}

std::string ScriptAssetDescription::GetSource() const
{
	return _source;
}

void ScriptAssetDescription::SetSource(const std::string& s)
{
	_source = s;
}

bool SkinnedMeshAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	if (content.contains("SkinnedMeshs"))
	{
		for (const auto& a : content["SkinnedMeshs"])
		{
			auto path = a.value("path", "");
			if (path.empty()) continue;
			_paths.push_back(std::move(path));
		}
	}

	return true;
}

bool SkinnedMeshAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;
	for (const auto& path : _paths)
	{
		Json a;
		a["path"] = path;
		content["SkinnedMeshs"].push_back(a);
	}

	return SaveJsonFile(filePath, content);
}

std::vector<AssetPath>& SkinnedMeshAssetDescription::GetPath() { return _paths; }

void SkinnedMeshAssetDescription::SetPath(const std::vector<AssetPath>& paths)
{
	_paths = paths;
}

bool SkinnedModelAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;
	_dependencyStaticMesh = content["meshes"].get<std::vector<AssetGUID>>();
	_dependencyMaterial = content["materials"].get<std::unordered_map<uint32_t, AssetGUID>>();
	return true;
}

bool SkinnedModelAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;
	content["meshes"] = _dependencyStaticMesh;
	content["materials"] = _dependencyMaterial;
	return SaveJsonFile(filePath, content);
}

std::vector<AssetGUID> SkinnedModelAssetDescription::GetStaticMesh() const { return _dependencyStaticMesh; }

std::unordered_map<uint32_t, AssetGUID> SkinnedModelAssetDescription::GetMaterial() const { return _dependencyMaterial; }

void SkinnedModelAssetDescription::AddStaticMesh(const AssetGUID& guid) { _dependencyStaticMesh.push_back(guid); }

void SkinnedModelAssetDescription::SetMaterial(uint32_t index, const AssetGUID& guid) { _dependencyMaterial[index] = guid; }

void SkinnedModelAssetDescription::SetMaterial(const std::unordered_map<uint32_t, AssetGUID>& materials) { _dependencyMaterial = materials; }

bool SkeletonAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	if (content.contains("SkeletonSetting"))
	{
		auto& a = content["SkeletonSetting"];
		_path = a.value("path", "");
	}

	return true;
}

bool SkeletonAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;

	{
		Json a;
		a["path"] = _path;
		content["SkeletonSetting"] = a;
	}

	return SaveJsonFile(filePath, content);
}

AssetPath SkeletonAssetDescription::GetPath() const { return _path; }

void SkeletonAssetDescription::SetPath(const AssetPath& assetPath) { _path = assetPath; }

bool HdrEnvironmentAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	if (content.contains("HdrEnvironmentSetting") && content["HdrEnvironmentSetting"].is_object())
	{
		const auto& a = content["HdrEnvironmentSetting"];
		_path = a.value("path", "");
		_config.cubeSize = a.value("cubeSize", 0u);
	}
	return true;
}

bool HdrEnvironmentAssetDescription::SaveToFile(const std::string& filePath)
{
	Json a;
	a["path"] = _path;
	a["cubeSize"] = _config.cubeSize;

	Json content;
	content["HdrEnvironmentSetting"] = std::move(a);
	return SaveJsonFile(filePath, content, 1);
}

bool AnimationClipAssetDescription::LoadFromFile(const std::string& filePath)
{
	Json content;
	if (!LoadJsonFile(filePath, content))
		return false;

	if (content.contains("AnimationClipSetting"))
	{
		auto& a = content["AnimationClipSetting"];
		_path = a.value("path", "");
		_index = a.value("index", -1);
	}

	return true;
}

bool AnimationClipAssetDescription::SaveToFile(const std::string& filePath)
{
	Json content;

	{
		Json a;
		a["path"] = _path;
		a["index"] = _index;
		content["AnimationClipSetting"] = a;
	}

	return SaveJsonFile(filePath, content);
}

AssetPath AnimationClipAssetDescription::GetPath() const { return _path; }

int AnimationClipAssetDescription::GetIndex() const { return _index; }

void AnimationClipAssetDescription::SetPath(const AssetPath& assetPath) { _path = assetPath; }

void AnimationClipAssetDescription::SetIndex(int index) { _index = index; }
