#pragma once

#include "EngineExport.h"
#include "AssetMeta.h"
#include "AssetDescription.h"
#include "Render/Components/ParticleEmitter.h"
#include "Render/Animation/AnimationGraph.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"
#include "VulkanRenderEngine/Base/AnimationClip.h"
#include "VulkanRenderEngine/Base/Sprite2D.h"
#include "SceneCodec/SceneCodec.h"
#include "Script/ScriptSourceData.h"
#include "UI/UiDocumentParser.h"
#include <filesystem>
#include <mutex>

class AssetStroage;
class AssetStroageHelper;

class AudioInfo;
class HDRIEnvironment;

struct StaticMeshAssetInfo
{
	std::shared_ptr<StaticMesh> mesh;
	std::shared_ptr<StaticMeshLOD> meshLod;
};

class HY_ENGINE_API AssetObject
{
public:
	AssetType GetType() const;
	const AssetGUID& GetAssetGUID() const;

public:
	virtual ~AssetObject() = default;

	virtual std::vector<StaticMeshAssetInfo> AsStaticMesh();
	virtual std::shared_ptr<Texture2D> AsTexture();
	virtual std::shared_ptr<Material> AsMaterial();
	virtual std::shared_ptr<StaticModel> AsStaticModel();
	virtual std::shared_ptr<SceneCodec> AsScene();
	virtual std::shared_ptr<AudioInfo> AsAudio();
	virtual std::shared_ptr<ScriptSourceData> AsScript();
	virtual std::shared_ptr<UI::ParseResult> AsUIDocument();
	virtual std::shared_ptr<UI::UiStyle> AsUIStyle();
	virtual std::vector<std::shared_ptr<SkinnedMesh>> AsSkinnedMesh();
	virtual std::shared_ptr<SkinnedModel> AsSkinnedModel();
	virtual std::shared_ptr<Skeleton> AsSkeleton();
	virtual std::shared_ptr<AnimationClip> AsAnimationClip();
	virtual std::shared_ptr<AnimationGraph> AsAnimationGraph();
	// 2D 图元：Sprite 资产返回自身；Texture 资产返回一个"整张贴图、无区域"的 Sprite，方便直接拿贴图当 Sprite 用
	virtual std::shared_ptr<Render2D::Sprite> AsSprite();
	virtual std::shared_ptr<Render2D::AnimatedImage> AsAnimatedImage();
	// HDR 环境：懒加载并缓存只含背景 cube 的环境（不生成 IBL，场景 IBL 自己按天空盒生成）
	virtual std::shared_ptr<HDRIEnvironment> AsEnvironment();

public:
	virtual bool NeedUpdate() { return false; }

protected:
	AssetType _type;
	AssetGUID _assetGUID;
	std::weak_ptr<AssetStroage> _storage;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API StaticMeshAsset : public AssetObject
{
public:
	StaticMeshAsset();
	virtual ~StaticMeshAsset() {
		_meshes.clear();
	}
	virtual std::vector<StaticMeshAssetInfo> AsStaticMesh() override;

private:
	std::vector<StaticMeshAssetInfo> _meshes;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API TextureAsset : public AssetObject
{
public:
	TextureAsset();
	virtual ~TextureAsset();
	virtual std::shared_ptr<Texture2D> AsTexture() override;
	virtual std::shared_ptr<Render2D::Sprite> AsSprite() override;

private:
	std::shared_ptr<Texture2D> _texture;
	std::shared_ptr<Render2D::Sprite> _sprite;
	std::mutex _spriteMutex;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API AudioAsset : public AssetObject
{
public:
	AudioAsset();
	virtual ~AudioAsset() = default;
	virtual std::shared_ptr<AudioInfo> AsAudio() override;

private:
	std::shared_ptr<AudioInfo> _audio;
	AssetPath _path;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API MaterialAsset : public AssetObject
{
public:
	MaterialAsset();
	virtual ~MaterialAsset() = default;
	// 第一次调用时建运行时材质：依赖的贴图全部提交给加载器并行加载（同一张贴图全局只加载一次）。
	// 多个线程同时第一次调用时只建一份，其余的等它
	virtual std::shared_ptr<Material> AsMaterial() override;
	MaterialProperties GetProperties() const;
	void SetProperties(const MaterialProperties& properties);
	const std::map<TextureType, AssetGUID>& GetTextureDependencies() const;
	void SetTextureDependency(TextureType type, const AssetGUID& guid, const std::shared_ptr<Texture2D>& texture);
	// 只提交依赖贴图的后台加载、不等（模型加载时先把所有材质的贴图一起提交，再逐个建材质）
	void PrefetchTextures();

private:
	mutable std::mutex _mutex;		// 保护下面三个字段
	std::mutex _buildMutex;			// 第一次建运行时材质时串行化，避免多个线程各建一份
	MaterialProperties _properties;
	std::map<TextureType, AssetGUID> _dependencyTexture;
	std::shared_ptr<Material> _material;
	friend AssetStroage;
	friend AssetStroageHelper;
};

// Sprite：自己从原始图片加载贴图（不经过 Texture 资产）
class HY_ENGINE_API SpriteAsset : public AssetObject
{
public:
	SpriteAsset();
	virtual ~SpriteAsset() = default;
	virtual std::shared_ptr<Render2D::Sprite> AsSprite() override;
	// 方便 UI / 编辑器预览：Sprite 自己的那张贴图
	virtual std::shared_ptr<Texture2D> AsTexture() override;

	AssetPath GetPath() const;
	TextureConfig GetConfig() const;
	std::vector<Render2D::SpriteRegion> GetRegions() const;
	// 编辑器修改后立即作用到运行时对象（已引用它的实体马上看到效果），存盘走 SaveAsset
	void SetRegions(const std::vector<Render2D::SpriteRegion>& regions);
	// 改导入配置（采样过滤 / sRGB）：按新配置重新加载图片，运行时对象直接换贴图
	bool SetConfig(const TextureConfig& config, const std::string& sourceFullPath);

private:
	mutable std::mutex _mutex;
	AssetPath _path;
	TextureConfig _config;
	std::vector<Render2D::SpriteRegion> _regions;
	std::shared_ptr<Render2D::Sprite> _sprite;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API AnimatedImageAsset : public AssetObject
{
public:
	AnimatedImageAsset();
	virtual ~AnimatedImageAsset() = default;
	virtual std::shared_ptr<Render2D::AnimatedImage> AsAnimatedImage() override;

	const AnimatedImageAssetDescription& GetDescription() const { return _description; }
	// 改导入配置（采样过滤 / sRGB）：存盘后重新解码生成图集；已引用旧图集的地方下一次解析时换成新的
	bool SetConfig(const TextureConfig& config, const std::string& sourceFullPath);

private:
	AnimatedImageAssetDescription _description;
	std::shared_ptr<Render2D::AnimatedImage> _image;
	mutable std::mutex _mutex;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API StaticModelAsset : public AssetObject
{
public:
	StaticModelAsset();
	virtual ~StaticModelAsset() = default;
	virtual std::shared_ptr<StaticModel> AsStaticModel() override;

private:
	std::vector<AssetGUID> _dependencyStaticMesh;
	std::unordered_map<uint32_t, AssetGUID> _dependencyMaterial;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API SceneAsset : public AssetObject
{
public:
	SceneAsset();
	virtual ~SceneAsset() = default;
	virtual std::shared_ptr<SceneCodec> AsScene() override;

	void SetScene(std::shared_ptr<SceneCodec>);

private:
	std::shared_ptr<SceneCodec> _scene;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API ScriptAsset : public AssetObject
{
public:
	ScriptAsset();
	virtual ~ScriptAsset() = default;
	virtual std::shared_ptr<ScriptSourceData> AsScript() override;

	void SetData(const std::shared_ptr<ScriptSourceData>& data);

private:
	std::shared_ptr<ScriptSourceData> _data;
	std::filesystem::file_time_type _lastWriteTime{};
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API UIDocumentAsset : public AssetObject
{
public:
	UIDocumentAsset();
	virtual ~UIDocumentAsset() = default;
	virtual std::shared_ptr<UI::ParseResult> AsUIDocument() override;

	const std::shared_ptr<UI::ParseResult>& GetDocument() const { return _document; }

private:
	std::shared_ptr<UI::ParseResult> _document;
	std::filesystem::file_time_type _lastWriteTime{};
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API UIStyleAsset : public AssetObject
{
public:
	UIStyleAsset();
	virtual ~UIStyleAsset() = default;
	virtual std::shared_ptr<UI::UiStyle> AsUIStyle() override;

	const std::shared_ptr<UI::UiStyle>& GetStyle() const { return _style; }

private:
	std::shared_ptr<UI::UiStyle> _style;
	std::filesystem::file_time_type _lastWriteTime{};
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API SkinnedMeshAsset : public AssetObject
{
public:
	SkinnedMeshAsset();
	virtual ~SkinnedMeshAsset() {
		_meshes.clear();
	}
	virtual std::vector<std::shared_ptr<SkinnedMesh>> AsSkinnedMesh() override;

private:
	std::vector<std::shared_ptr<SkinnedMesh>> _meshes;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API SkinnedModelAsset : public AssetObject
{
public:
	SkinnedModelAsset();
	virtual ~SkinnedModelAsset() = default;
	virtual std::shared_ptr<SkinnedModel> AsSkinnedModel() override;

private:
	std::vector<AssetGUID> _dependencySkinnedMesh;
	std::unordered_map<uint32_t, AssetGUID> _dependencyMaterial;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API SkeletonAsset : public AssetObject
{
public:
	SkeletonAsset();
	virtual ~SkeletonAsset();
	virtual std::shared_ptr<Skeleton> AsSkeleton() override;

private:
	std::shared_ptr<Skeleton> _skeleton;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API AnimationClipAsset : public AssetObject
{
public:
	AnimationClipAsset();
	virtual ~AnimationClipAsset();
	virtual std::shared_ptr<AnimationClip> AsAnimationClip() override;

private:
	std::shared_ptr<AnimationClip> _animationClip;
	friend AssetStroage;
	friend AssetStroageHelper;
};

// HDR 环境资产：只引用一份 .hdr + 导入配置（cube 尺寸覆盖），运行时懒加载并缓存背景 TextureCube。
// 场景天空盒通过 AsEnvironment()->GetBackground() 取 cube，多个 SkyBox 共用同一份。
class HY_ENGINE_API HdrEnvironmentAsset : public AssetObject
{
public:
	HdrEnvironmentAsset();
	virtual ~HdrEnvironmentAsset();
	virtual std::shared_ptr<HDRIEnvironment> AsEnvironment() override;

	HdrEnvironmentAssetDescription GetDescription() const;
	// 改导入配置（cube 覆盖尺寸）并立即重新生成背景 cube；sourceFullPath 为空时沿用加载时记下的源文件路径
	bool SetConfig(const HdrEnvironmentConfig& config, const std::string& sourceFullPath = {});
	// 丢弃已生成的背景 cube 缓存，下次 AsEnvironment() 会重新解码源 .hdr 生成
	void InvalidateEnvironment();

private:
	mutable std::mutex _mutex;
	std::mutex _buildMutex;
	HdrEnvironmentAssetDescription _description;
	std::string _sourceFullPath;
	std::shared_ptr<HDRIEnvironment> _environment;
	friend AssetStroage;
	friend AssetStroageHelper;
};

// 粒子发射器资产：纯虚拟资产（没有物理源文件），和 MaterialAsset 一样只持有一份数据
// （这里是 EmitterParams），编辑器/组件通过 GetEmitterParams/SetEmitterParams 读写它。
// 组件（ParticleEmitter）引用这份资产时，是把 EmitterParams "克隆"一份进组件自己的
// emitterParams 字段（类似实例化一次 prefab），不是每帧都读资产——这样 ParticleSystem
// 的运行时热路径完全不用变。资产改了之后，已经引用它的实体需要重新套用（拖拽/刷新按钮）
// 才能同步，这点和 RenderStaticModel 的贴图覆盖、材质球覆盖是同一套语义。
class HY_ENGINE_API ParticleEmitterAsset : public AssetObject
{
public:
	ParticleEmitterAsset();
	virtual ~ParticleEmitterAsset() = default;

	EmitterParams GetEmitterParams() const;
	void SetEmitterParams(const EmitterParams& params);

private:
	mutable std::mutex _mutex;
	EmitterParams _params;
	friend AssetStroage;
	friend AssetStroageHelper;
};

class HY_ENGINE_API AnimationGraphAsset : public AssetObject
{
public:
	AnimationGraphAsset();
	virtual ~AnimationGraphAsset() = default;

	virtual std::shared_ptr<AnimationGraph> AsAnimationGraph() override;
	AnimationGraph GetGraph() const;
	void SetGraph(const AnimationGraph& graph);

private:
	mutable std::mutex _mutex;
	std::shared_ptr<AnimationGraph> _graph;
	friend AssetStroage;
	friend AssetStroageHelper;
};
