#include "Project/AssetDescription.h"
#include "Project/AssetStroage.h"
#include "Project/AssetAnalysisHelper.h"
#include "SceneCodec/EffectCodec.h"
#include "SceneCodec/AnimationGraphCodec.h"
#include "Helper/AudioTool.h"
#include <nlohmann/json.hpp>
#include <format>
#include <filesystem>
#include <unordered_map>
#include "VulkanRenderEngine/Base/AnimationClip.h"

struct AssetLoadSessionState
{
	std::weak_ptr<AssetStroage> storage;
	uint64_t generation = 0;
	std::atomic<size_t> animationParses{ 0 };

	struct AnimationSource
	{
		std::once_flag once;
		std::vector<std::shared_ptr<AnimationClip>> clips;
	};
	std::mutex mutex;
	std::unordered_map<std::string, std::shared_ptr<AnimationSource>> animations;

	std::shared_ptr<AnimationClip> LoadClip(const std::string& path, size_t index)
	{
		namespace fs = std::filesystem;
		std::error_code ec;
		auto file = fs::canonical(path, ec);
		if (ec) return nullptr;
		auto revision = fs::last_write_time(file, ec);
		if (ec) return nullptr;
		auto bytes = fs::file_size(file, ec);
		if (ec) return nullptr;
		auto key = std::format("{}:{}:{}", revision.time_since_epoch().count(), bytes, file.generic_string());
		std::shared_ptr<AnimationSource> source;
		{
			std::lock_guard lock(mutex);
			auto& entry = animations[key];
			if (!entry) entry = std::make_shared<AnimationSource>();
			source = entry;
		}
		// Parse on the first requesting worker, never enqueue a child job
		// behind workers waiting for it. Other files can parse concurrently.
		std::call_once(source->once, [&] {
			++animationParses;
			source->clips = AnimationClipLoader::LoadAnimationFile(path);
		});
		return index < source->clips.size() ? source->clips[index] : nullptr;
	}
};

static thread_local std::shared_ptr<AssetLoadSessionState> activeSession;

ScopedAssetLoadSession::ScopedAssetLoadSession(AssetLoadSession session)
	: _previous(std::exchange(activeSession, std::move(session._state)))
{}

ScopedAssetLoadSession::~ScopedAssetLoadSession()
{
	activeSession = std::move(_previous);
}

AssetLoadSession AssetStroage::BeginLoadSession()
{
	auto state = std::make_shared<AssetLoadSessionState>();
	state->storage = weak_from_this();
	state->generation = _generation.load();
	return AssetLoadSession(std::move(state));
}

size_t AssetLoadSession::GetAnimationParseCount() const
{
	return _state ? _state->animationParses.load() : 0;
}

std::shared_ptr<AssetObject> AssetLoadSession::LoadAsset(const AssetGUID& guid) const
{
	auto storage = _state ? _state->storage.lock() : nullptr;
	if (!storage) return nullptr;
	auto task = storage->Submit(guid, AssetLoadPriority::High, true, _state);
	return task ? task->WaitResult() : nullptr;
}

AssetLoadSession::AssetRequest AssetLoadSession::RequestAsset(const AssetGUID& guid, AssetLoadPriority priority) const
{
	auto storage = _state ? _state->storage.lock() : nullptr;
	if (!storage) return AssetLoadTask<std::shared_ptr<AssetObject>>::Completed(nullptr);
	return storage->Submit(guid, priority, false, _state);
}

std::vector<AssetLoadSession::AssetRequest> AssetLoadSession::RequestAssets(const std::vector<AssetGUID>& guids, AssetLoadPriority priority) const
{
	std::vector<AssetRequest> requests;
	requests.reserve(guids.size());
	for (const auto& guid : guids)
		requests.push_back(RequestAsset(guid, priority));
	return requests;
}

class AssetStroageHelper
{
public:
	static std::shared_ptr<AssetObject> LoadAsset(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, const std::shared_ptr<AssetLoadSessionState>& session);

private:
	static std::shared_ptr<TextureAsset> LoadTexture(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<StaticMeshAsset> LoadStaticMesh(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<AudioAsset> LoadAudio(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<StaticModelAsset> LoadStaticModel(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<MaterialAsset> LoadMaterial(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<SceneAsset> LoadScene(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<ScriptAsset> LoadScript(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<UIDocumentAsset> LoadUIDocument(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<UIStyleAsset> LoadUIStyle(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<SkinnedMeshAsset> LoadSkinnedMesh(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<SkinnedModelAsset> LoadSkinnedModel(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<SkeletonAsset> LoadSkeletonAsset(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<AnimationClipAsset> LoadAnimationClip(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, const std::shared_ptr<AssetLoadSessionState>& session);
	static std::shared_ptr<SpriteAsset> LoadSprite(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<AnimatedImageAsset> LoadAnimatedImage(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<HdrEnvironmentAsset> LoadHdrEnvironment(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<EffectAsset> LoadEffect(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static std::shared_ptr<AnimationGraphAsset> LoadAnimationGraph(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);

public:
	static bool SaveAsset(std::shared_ptr<AssetObject> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);

public:
	static bool RefreshScriptIfChanged(const AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, ScriptAsset& asset, std::shared_ptr<ScriptSourceData>* outData = nullptr);
	static bool RefreshUIStyleIfChanged(const AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, UIStyleAsset& asset);
	static bool RefreshUIDocumentIfChanged(const AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, UIDocumentAsset& asset, bool force, std::shared_ptr<UI::ParseResult>* outData = nullptr);

private:
	static bool SaveScene(std::shared_ptr<SceneAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static bool SaveMaterial(std::shared_ptr<MaterialAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static bool SaveScript(std::shared_ptr<ScriptAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static bool SaveSprite(std::shared_ptr<SpriteAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static bool SaveAnimatedImage(std::shared_ptr<AnimatedImageAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static bool SaveHdrEnvironment(std::shared_ptr<HdrEnvironmentAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static bool SaveEffect(std::shared_ptr<EffectAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
	static bool SaveAnimationGraph(std::shared_ptr<AnimationGraphAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider);
};

bool AssetStroageHelper::RefreshScriptIfChanged(const AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, ScriptAsset& asset, std::shared_ptr<ScriptSourceData>* outData)
{
	if (!pathProvider || meta.type != AssetType::Script)
		return false;

	const std::string fullPath = pathProvider->GetFullPath(meta.path);
	std::error_code ec;
	auto writeTime = std::filesystem::last_write_time(fullPath, ec);
	if (ec)
		return false;	// 文件被删除或被占用：保留旧数据

	if (writeTime == asset._lastWriteTime)
		return false;

	ScriptAssetDescription desc;
	if (!desc.LoadFromFile(fullPath))
		return false;	// 读取失败不更新时间，下一轮重试

	auto oldData = asset.AsScript();
	asset._lastWriteTime = writeTime;
	if (!oldData || oldData->source != desc.GetSource())
	{
		auto data = std::make_shared<ScriptSourceData>();
		data->scriptGuid = meta.guid;
		data->source = std::move(desc.GetSource());
		asset._data = data;
	}

	if (outData)
		*outData = asset._data;

	return true;
}

bool AssetStroageHelper::RefreshUIStyleIfChanged(const AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, UIStyleAsset& asset)
{
	if (!pathProvider || meta.type != AssetType::UiStyle)
		return false;

	const std::string fullPath = pathProvider->GetFullPath(meta.path);
	std::error_code ec;
	auto writeTime = std::filesystem::last_write_time(fullPath, ec);
	if (ec)
		return false;	// 文件被删除或被占用：保留旧数据

	if (writeTime == asset._lastWriteTime)
		return false;

	UI::ResolveContext context;
	context.projectRoot = pathProvider->GetFullPath(AssetPath());
	context.exists = [](const std::string& path) { return std::filesystem::exists(path); };

	auto style = std::make_shared<UI::UiStyle>();
	std::string error;
	if (!UI::ParseStyleFile(fullPath, context, *style, error))
		return false;	// 读取失败不更新时间，下一轮重试

	asset._lastWriteTime = writeTime;
	asset._style = std::move(style);
	return true;
}

bool AssetStroageHelper::RefreshUIDocumentIfChanged(const AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, UIDocumentAsset& asset, bool force, std::shared_ptr<UI::ParseResult>* outData)
{
	if (!pathProvider || meta.type != AssetType::UiDocument)
		return false;

	const std::string fullPath = pathProvider->GetFullPath(meta.path);
	std::error_code ec;
	auto writeTime = std::filesystem::last_write_time(fullPath, ec);
	if (ec)
		return false;

	const bool fileChanged = (writeTime != asset._lastWriteTime);
	if (!fileChanged && !force)
		return false;

	UI::ResolveContext context;
	context.projectRoot = pathProvider->GetFullPath(AssetPath());
	context.exists = [](const std::string& path) { return std::filesystem::exists(path); };

	auto parsed = std::make_shared<UI::ParseResult>(UI::ParseDocumentFile(fullPath, context));
	if (!parsed->ok)
		return false;	// 解析失败：保留旧结果，等下一次文件变化

	asset._lastWriteTime = writeTime;
	asset._document = parsed;
	if (outData)
		*outData = std::move(parsed);
	return true;
}

void AssetStroage::SetMetadataProvider(std::shared_ptr<IMetadataProvider> provider)
{
	_metaProvider = provider;
}

void AssetStroage::SetPathProvider(std::shared_ptr<IAssetFullPathProvider> provider)
{
	_pathProvider = provider;
}

AssetStroage::AssetStroage()
	: _loader(std::make_unique<AssetLoader>())
{}

AssetStroage::~AssetStroage()
{
	// 先停加载器：还在排队的取消、正在执行的做完，之后才拆资产表
	_loader.reset();
}

std::shared_ptr<AssetObject> AssetStroage::FindLoaded(const AssetGUID& guid)
{
	std::shared_ptr<AssetObject> result;
	if (!m_GuidToAsset.Find(guid, result))
		return nullptr;

	if (result && result->GetType() == AssetType::Script)
	{
		auto metaProvider = _metaProvider;
		auto pathProvider = _pathProvider;
		if (metaProvider && pathProvider)
		{
			if (auto meta = metaProvider->GetAssetMetaByGuid(guid))
				AssetStroageHelper::RefreshScriptIfChanged(*meta, pathProvider, static_cast<ScriptAsset&>(*result));
		}
	}
	return result;
}

std::shared_ptr<AssetObject> AssetStroage::LoadNow(const AssetGUID& guid, uint64_t generation, const std::shared_ptr<AssetLoadSessionState>& session)
{
	if (generation != _generation.load(std::memory_order_acquire))
		return nullptr;

	// 去重表在请求完成时才移除，这中间可能已经有人加载完了
	std::shared_ptr<AssetObject> result;
	if (m_GuidToAsset.Find(guid, result))
		return result;

	auto metaProvider = _metaProvider;
	auto pathProvider = _pathProvider;
	if (!metaProvider || !pathProvider)
		return nullptr;

	auto meta = metaProvider->GetAssetMetaByGuid(guid);
	if (!meta)
		return nullptr;

	auto asset = AssetStroageHelper::LoadAsset(*meta, pathProvider, session);
	if (!asset)
		return nullptr;

	asset->_assetGUID = meta->guid;
	auto guard = m_GuidToAsset.MakeLockGuard();
	if (generation != _generation.load(std::memory_order_acquire))
		return nullptr;
	if (m_GuidToAsset.Find(guid, result))
		return result;

	asset->_storage = shared_from_this();
	m_GuidToAsset[guid] = asset;
	return asset;
}

AssetStroage::AssetRequest AssetStroage::Submit(const AssetGUID& guid, AssetLoadPriority priority, bool runInlineIfNew, std::shared_ptr<AssetLoadSessionState> session)
{
	if (!session && activeSession && activeSession->storage.lock().get() == this)
		session = activeSession;
	const uint64_t generation = _generation.load(std::memory_order_acquire);
	if (guid.empty() || (session && session->generation != generation))
		return AssetLoadTask<std::shared_ptr<AssetObject>>::Completed(nullptr);
	if (auto loaded = FindLoaded(guid))
		return AssetLoadTask<std::shared_ptr<AssetObject>>::Completed(std::move(loaded));

	// key 带上 generation：切换工程后，旧工程还在途的同 GUID 请求不会被复用
	std::weak_ptr<AssetStroage> weak = weak_from_this();
	return _loader->Request<std::shared_ptr<AssetObject>>(std::format("asset:{}:{}", generation, guid), priority, AssetLoadLane::Asset,
		[weak, guid, generation, session]() -> std::shared_ptr<AssetObject>
		{
			auto storage = weak.lock();
			return storage ? storage->LoadNow(guid, generation, session) : nullptr;
		}, runInlineIfNew);
}

std::shared_ptr<AssetObject> AssetStroage::LoadAsset(const AssetGUID& guid)
{
	if (!activeSession)
		if (auto loaded = FindLoaded(guid))
			return loaded;

	auto request = Submit(guid, AssetLoadPriority::High, true);
	return request ? request->WaitResult() : nullptr;
}

AssetStroage::AssetRequest AssetStroage::RequestAsset(const AssetGUID& guid, AssetLoadPriority priority)
{
	return Submit(guid, priority, false);
}

std::vector<AssetStroage::AssetRequest> AssetStroage::RequestAssets(const std::vector<AssetGUID>& guids, AssetLoadPriority priority)
{
	if (!activeSession || activeSession->storage.lock().get() != this)
		return BeginLoadSession().RequestAssets(guids, priority);
	std::vector<AssetRequest> requests;
	requests.reserve(guids.size());
	for (const auto& guid : guids)
		requests.push_back(Submit(guid, priority, false));
	return requests;
}

bool AssetStroage::SaveAsset(const AssetGUID& guid, std::shared_ptr<AssetObject> newAsset)
{
	auto metaProvider = _metaProvider;
	auto pathProvider = _pathProvider;

	if (!metaProvider || !pathProvider)
		return false;

	auto meta = metaProvider->GetAssetMetaByGuid(guid);
	if (!meta)
		return false;

	if (!newAsset)
	{
		std::shared_ptr<AssetObject> asset;
		if (!m_GuidToAsset.Find(guid, asset))
			return false;
		return AssetStroageHelper::SaveAsset(asset, *meta, pathProvider);
	}
	else
	{
		bool result = AssetStroageHelper::SaveAsset(newAsset, *meta, pathProvider);
		if (!result)
			return false;

		if (newAsset->_assetGUID != meta->guid)
			newAsset->_assetGUID = meta->guid;

		auto storage = newAsset->_storage.lock();
		if (!storage || storage != shared_from_this())
			newAsset->_storage = shared_from_this();

		m_GuidToAsset[guid] = newAsset;
		return true;
	}
}

std::vector<std::shared_ptr<ScriptSourceData>> AssetStroage::CheckScriptChanges()
{
	std::vector<std::shared_ptr<ScriptSourceData>> changed;
	for (auto& asset : m_GuidToAsset.GetValues())
	{
		if (!asset || asset->GetType() != AssetType::Script)
			continue;
		auto metaProvider = _metaProvider;
		auto pathProvider = _pathProvider;
		if (metaProvider && pathProvider)
		{
			if (auto meta = metaProvider->GetAssetMetaByGuid(asset->GetAssetGUID()))
			{
				std::shared_ptr<ScriptSourceData> data;
				if (AssetStroageHelper::RefreshScriptIfChanged(*meta, pathProvider, static_cast<ScriptAsset&>(*asset), &data))
					changed.push_back(std::move(data));
			}
		}
	}
	return changed;
}

std::vector<std::shared_ptr<UI::ParseResult>> AssetStroage::CheckUIDocumentChanges()
{
	std::vector<std::shared_ptr<UI::ParseResult>> changed;
	auto metaProvider = _metaProvider;
	auto pathProvider = _pathProvider;
	if (!metaProvider || !pathProvider)
		return changed;

	// 样式文件变化会影响引用它的文档，所以先扫样式，再据此强制重解析文档。
	bool styleChanged = false;
	for (auto& asset : m_GuidToAsset.GetValues())
	{
		if (!asset || asset->GetType() != AssetType::UiStyle)
			continue;
		if (auto meta = metaProvider->GetAssetMetaByGuid(asset->GetAssetGUID()))
		{
			if (AssetStroageHelper::RefreshUIStyleIfChanged(*meta, pathProvider, static_cast<UIStyleAsset&>(*asset)))
				styleChanged = true;
		}
	}

	for (auto& asset : m_GuidToAsset.GetValues())
	{
		if (!asset || asset->GetType() != AssetType::UiDocument)
			continue;
		if (auto meta = metaProvider->GetAssetMetaByGuid(asset->GetAssetGUID()))
		{
			std::shared_ptr<UI::ParseResult> data;
			if (AssetStroageHelper::RefreshUIDocumentIfChanged(*meta, pathProvider, static_cast<UIDocumentAsset&>(*asset), styleChanged, &data))
				changed.push_back(std::move(data));
		}
	}

	return changed;
}

void AssetStroage::ClearLoadedAsset() {
	_generation.fetch_add(1, std::memory_order_acq_rel);
	if (_loader)
		_loader->CancelQueued();
	m_GuidToAsset.Clear();
}

std::shared_ptr<AssetObject> AssetStroageHelper::LoadAsset(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, const std::shared_ptr<AssetLoadSessionState>& session)
{
	if (!pathProvider)
		return nullptr;

	std::string fullPath = pathProvider->GetFullPath(meta.path);
	if (fullPath.empty())
		return nullptr;

	switch (meta.type)
	{
	case AssetType::StaticMesh:
		return LoadStaticMesh(meta, pathProvider);
	case AssetType::Texture:
		return LoadTexture(meta, pathProvider);
	case AssetType::Material:
		return LoadMaterial(meta, pathProvider);
	case AssetType::StaticModel:
		return LoadStaticModel(meta, pathProvider);
	case AssetType::Scene:
		return LoadScene(meta, pathProvider);
	case AssetType::Audio:
		return LoadAudio(meta, pathProvider);
	case AssetType::Script:
		return LoadScript(meta, pathProvider);
	case AssetType::UiDocument:
		return LoadUIDocument(meta, pathProvider);
	case AssetType::UiStyle:
		return LoadUIStyle(meta, pathProvider);
	case AssetType::SkinnedMesh:
		return LoadSkinnedMesh(meta, pathProvider);
	case AssetType::SkinnedModel:
		return LoadSkinnedModel(meta, pathProvider);
	case AssetType::Skeleton:
		return LoadSkeletonAsset(meta, pathProvider);
	case AssetType::AnimationClip:
		return LoadAnimationClip(meta, pathProvider, session);
	case AssetType::Sprite:
		return LoadSprite(meta, pathProvider);
	case AssetType::AnimatedImage:
		return LoadAnimatedImage(meta, pathProvider);
	case AssetType::HdrEnvironment:
		return LoadHdrEnvironment(meta, pathProvider);
	case AssetType::Effect:
		return LoadEffect(meta, pathProvider);
	case AssetType::AnimationGraph:
		return LoadAnimationGraph(meta, pathProvider);
	default:
		return nullptr;
	}
	return nullptr;
}

std::shared_ptr<TextureAsset> AssetStroageHelper::LoadTexture(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<TextureAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	TextureAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	auto config = desc.GetConfig();
	asset->_texture = std::make_shared<Texture2D>(pathProvider->GetFullPath(desc.GetPath()), config, true);
	asset->_texture->SetAssetGUID(meta.guid);
	// 资产贴图加载完就固定成只读布局：材质、2D、UI、编辑器会在不同线程、不同帧同时采样它
	if (!asset->_texture->IsEmpty())
		asset->_texture->MakeSampledImmutable();

	return asset;
}

std::shared_ptr<SpriteAsset> AssetStroageHelper::LoadSprite(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<SpriteAsset>();

	SpriteAssetDescription desc;
	if (desc.LoadFromFile(pathProvider->GetFullPath(meta.path)))
	{
		asset->_path = desc.GetPath();
		asset->_config = desc.GetConfig();
		asset->_regions = desc.GetRegions();
	}

	std::shared_ptr<Texture2D> texture;
	if (asset->_path.empty())
	{
		std::cerr << std::format("[ Asset ] Sprite 没有图片路径（{}）；旧版引用 Texture 的 Sprite 需要重新导入\n", meta.path);
	}
	else
	{
		std::string error;
		texture = Render2D::LoadImageTexture(pathProvider->GetFullPath(asset->_path), asset->_config, &error);
		if (texture)
			texture->SetAssetGUID(meta.guid);
		else
			std::cerr << std::format("[ Asset ] Sprite 图片加载失败（{}）：{}\n", meta.path, error);
	}

	asset->_sprite = std::make_shared<Render2D::Sprite>(std::move(texture), asset->_regions);
	asset->_sprite->SetAssetGUID(meta.guid);
	return asset;
}

std::shared_ptr<AnimatedImageAsset> AssetStroageHelper::LoadAnimatedImage(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<AnimatedImageAsset>();

	if (!asset->_description.LoadFromFile(pathProvider->GetFullPath(meta.path)))
		return asset;

	std::string error;
	asset->_image = Render2D::AnimatedImage::LoadFromFile(pathProvider->GetFullPath(asset->_description.GetPath()), asset->_description.GetConfig(), &error);
	if (!asset->_image)
	{
		std::cerr << std::format("[ Asset ] 动图加载失败（{}）：{}\n", meta.path, error);
		return asset;
	}

	asset->_image->SetAssetGUID(meta.guid);
	return asset;
}

std::shared_ptr<StaticMeshAsset> AssetStroageHelper::LoadStaticMesh(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<StaticMeshAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	StaticMeshAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	for (auto& path : desc.GetPath())
		asset->_meshes.append_range(AssetAnalysisHelper::LoadStaticMesh(pathProvider->GetFullPath(path)));

	return asset;
}

std::shared_ptr<AudioAsset> AssetStroageHelper::LoadAudio(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!pathProvider)
		return nullptr;

	AudioAssetDescription desc;
	if (!desc.LoadFromFile(pathProvider->GetFullPath(meta.path)) || desc.GetPath().empty())
		return nullptr;

	auto audio = std::make_shared<AudioInfo>();
	if (!audio->LoadAudioFromFile(pathProvider->GetFullPath(desc.GetPath())) || !audio->Valid())
		return nullptr;

	auto asset = std::make_shared<AudioAsset>();
	asset->_audio = std::move(audio);
	asset->_path = desc.GetPath();
	return asset;
}

std::shared_ptr<StaticModelAsset> AssetStroageHelper::LoadStaticModel(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<StaticModelAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	StaticModelAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	asset->_dependencyStaticMesh = desc.GetStaticMesh();
	asset->_dependencyMaterial = desc.GetMaterial();

	return asset;
}

std::shared_ptr<SkinnedMeshAsset> AssetStroageHelper::LoadSkinnedMesh(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<SkinnedMeshAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	SkinnedMeshAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	for (auto& path : desc.GetPath())
		asset->_meshes.append_range(AssetAnalysisHelper::LoadSkinnedMesh(pathProvider->GetFullPath(path)));

	return asset;
}

std::shared_ptr<SkinnedModelAsset> AssetStroageHelper::LoadSkinnedModel(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<SkinnedModelAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	SkinnedModelAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	asset->_dependencySkinnedMesh = desc.GetStaticMesh();
	asset->_dependencyMaterial = desc.GetMaterial();

	return asset;
}

std::shared_ptr<SkeletonAsset> AssetStroageHelper::LoadSkeletonAsset(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<SkeletonAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	SkeletonAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	asset->_skeleton = AssetAnalysisHelper::LoadSkeleton(pathProvider->GetFullPath(desc.GetPath()));

	return asset;
}

std::shared_ptr<AnimationClipAsset> AssetStroageHelper::LoadAnimationClip(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider, const std::shared_ptr<AssetLoadSessionState>& session)
{
	auto asset = std::make_shared<AnimationClipAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	AnimationClipAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath) || desc.GetIndex() < 0)
		return nullptr;

	const auto path = pathProvider->GetFullPath(desc.GetPath());
	asset->_animationClip = session ? session->LoadClip(path, desc.GetIndex())
		: AssetAnalysisHelper::LoadAnimationClip(path, desc.GetIndex());
	return asset->_animationClip ? asset : nullptr;
}

std::shared_ptr<MaterialAsset> AssetStroageHelper::LoadMaterial(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<MaterialAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	MaterialAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	asset->_properties = desc.GetProperties();
	asset->_dependencyTexture = desc.GetTexture();

	return asset;
}

std::shared_ptr<HdrEnvironmentAsset> AssetStroageHelper::LoadHdrEnvironment(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<HdrEnvironmentAsset>();
	if (!pathProvider)
		return asset;

	HdrEnvironmentAssetDescription desc;
	if (!desc.LoadFromFile(pathProvider->GetFullPath(meta.path)))
		return asset;

	asset->_description = desc;
	if (!desc.GetPath().empty())
		asset->_sourceFullPath = pathProvider->GetFullPath(desc.GetPath());
	return asset;
}

std::shared_ptr<EffectAsset> AssetStroageHelper::LoadEffect(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!pathProvider)
		return nullptr;

	EffectAssetDescription desc;
	if (!desc.LoadFromFile(pathProvider->GetFullPath(meta.path)))
		return nullptr;

	auto asset = std::make_shared<EffectAsset>();
	if (!NEffectCodec::Decode(desc.GetJsonData(), asset->_params))
		return nullptr;

	return asset;
}

std::shared_ptr<AnimationGraphAsset> AssetStroageHelper::LoadAnimationGraph(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	auto asset = std::make_shared<AnimationGraphAsset>();
	if (!pathProvider)
		return asset;

	AnimationGraphAssetDescription desc;
	if (!desc.LoadFromFile(pathProvider->GetFullPath(meta.path)))
		return asset;

	AnimationGraph graph;
	if (NAnimationGraphCodec::Decode(desc.GetJsonData(), graph))
		asset->_graph = std::make_shared<AnimationGraph>(std::move(graph));

	return asset;
}

std::shared_ptr<SceneAsset> AssetStroageHelper::LoadScene(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!pathProvider)
		return nullptr;

	auto asset = std::make_shared<SceneAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	SceneAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	auto scene = std::make_shared<SceneCodec>();
	if (!scene->LoadFromJson(desc.GetJsonData()))
		return asset;

	asset->_scene = std::move(scene);
	return asset;
}

std::shared_ptr<ScriptAsset> AssetStroageHelper::LoadScript(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!pathProvider)
		return nullptr;

	auto asset = std::make_shared<ScriptAsset>();

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	ScriptAssetDescription desc;
	if (!desc.LoadFromFile(fullMetaPath))
		return asset;

	auto data = std::make_shared<ScriptSourceData>();
	data->scriptGuid = meta.guid;
	data->source = desc.GetSource();
	asset->SetData(data);

	std::error_code ec;
	auto writeTime = std::filesystem::last_write_time(fullMetaPath, ec);
	if (!ec)
		asset->_lastWriteTime = writeTime;

	return asset;
}

bool AssetStroageHelper::SaveAsset(std::shared_ptr<AssetObject> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!asset)
		return false;

	if (!pathProvider)
		return false;

	std::string fullPath = pathProvider->GetFullPath(meta.path);
	if (fullPath.empty())
		return false;

	if (meta.type != asset->_type)
		return false;

	switch (meta.type)
	{
	case AssetType::StaticMesh:
		return false;
	case AssetType::Texture:
		return false;
	case AssetType::Material:
		return SaveMaterial(std::static_pointer_cast<MaterialAsset>(asset), meta, pathProvider);
	case AssetType::StaticModel:
		return false;
	case AssetType::Scene:
		return SaveScene(std::static_pointer_cast<SceneAsset>(asset), meta, pathProvider);
	case AssetType::Audio:
		{
			auto audioAsset = std::static_pointer_cast<AudioAsset>(asset);
			AudioAssetDescription desc;
			desc.SetPath(audioAsset->_path);
			return desc.SaveToFile(fullPath);
		}
	case AssetType::Script:
		return SaveScript(std::static_pointer_cast<ScriptAsset>(asset), meta, pathProvider);
	case AssetType::Sprite:
		return SaveSprite(std::static_pointer_cast<SpriteAsset>(asset), meta, pathProvider);
	case AssetType::AnimatedImage:
		return SaveAnimatedImage(std::static_pointer_cast<AnimatedImageAsset>(asset), meta, pathProvider);
	case AssetType::HdrEnvironment:
		return SaveHdrEnvironment(std::static_pointer_cast<HdrEnvironmentAsset>(asset), meta, pathProvider);
	case AssetType::Effect:
		return SaveEffect(std::static_pointer_cast<EffectAsset>(asset), meta, pathProvider);
	case AssetType::AnimationGraph:
		return SaveAnimationGraph(std::static_pointer_cast<AnimationGraphAsset>(asset), meta, pathProvider);
	default:
		return false;
	}
	return false;
}

bool AssetStroageHelper::SaveSprite(std::shared_ptr<SpriteAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!asset || !pathProvider)
		return false;
	const std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	if (fullMetaPath.empty())
		return false;

	SpriteAssetDescription desc;
	desc.SetPath(asset->GetPath());
	desc.SetConfig(asset->GetConfig());
	desc.SetRegions(asset->GetRegions());
	return desc.SaveToFile(fullMetaPath);
}

bool AssetStroageHelper::SaveAnimatedImage(std::shared_ptr<AnimatedImageAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!asset || !pathProvider)
		return false;
	const std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	if (fullMetaPath.empty())
		return false;
	auto desc = asset->GetDescription();
	return desc.SaveToFile(fullMetaPath);
}

bool AssetStroageHelper::SaveMaterial(std::shared_ptr<MaterialAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!asset || !pathProvider)
		return false;

	const std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	if (fullMetaPath.empty())
		return false;

	MaterialAssetDescription description;
	description.SetProperties(asset->GetProperties());
	description.SetTexture(asset->GetTextureDependencies());
	return description.SaveToFile(fullMetaPath);
}

bool AssetStroageHelper::SaveHdrEnvironment(std::shared_ptr<HdrEnvironmentAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!asset || !pathProvider)
		return false;
	const std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	if (fullMetaPath.empty())
		return false;

	HdrEnvironmentAssetDescription desc = asset->GetDescription();
	return desc.SaveToFile(fullMetaPath);
}

bool AssetStroageHelper::SaveEffect(std::shared_ptr<EffectAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!asset || !pathProvider)
		return false;

	const std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	if (fullMetaPath.empty())
		return false;

	EffectAssetDescription description;
	description.SetJsonData(NEffectCodec::Encode(asset->GetDefinition()));
	return description.SaveToFile(fullMetaPath);
}

bool AssetStroageHelper::SaveAnimationGraph(std::shared_ptr<AnimationGraphAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!asset || !pathProvider)
		return false;

	const std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	if (fullMetaPath.empty())
		return false;

	AnimationGraphAssetDescription description;
	description.SetJsonData(NAnimationGraphCodec::Encode(asset->GetGraph()));
	return description.SaveToFile(fullMetaPath);
}

bool AssetStroageHelper::SaveScene(std::shared_ptr<SceneAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!pathProvider)
		return false;

	auto scene = asset->AsScene();
	if (!scene)
		return false;

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	SceneAssetDescription desc;
	desc.SetJsonData(scene->SaveToJson());
	return desc.SaveToFile(fullMetaPath);
}

bool AssetStroageHelper::SaveScript(std::shared_ptr<ScriptAsset> asset, AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!pathProvider)
		return false;

	auto script = asset->AsScript();
	if (!script)
		return false;

	std::string fullMetaPath = pathProvider->GetFullPath(meta.path);
	ScriptAssetDescription desc;
	desc.SetSource(script->source);
	bool result = desc.SaveToFile(fullMetaPath);

	if (result)
	{
		std::error_code ec;
		auto writeTime = std::filesystem::last_write_time(fullMetaPath, ec);
		if (!ec)
			asset->_lastWriteTime = writeTime;
	}

	return result;
}

std::shared_ptr<UIDocumentAsset> AssetStroageHelper::LoadUIDocument(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!pathProvider)
		return nullptr;

	auto asset = std::make_shared<UIDocumentAsset>();

	UI::ResolveContext context;
	// 第一次以文档所在目录为基准，第二次以工程基路径为基准；两者都由解析器拼好，
	// 这里只负责判断"这个路径存不存在"。
	context.projectRoot = pathProvider->GetFullPath(AssetPath());
	context.exists = [](const std::string& path) { return std::filesystem::exists(path); };

	const std::string fullPath = pathProvider->GetFullPath(meta.path);
	auto parsed = std::make_shared<UI::ParseResult>(UI::ParseDocumentFile(fullPath, context));
	asset->_document = std::move(parsed);
	std::error_code timeEc;
	asset->_lastWriteTime = std::filesystem::last_write_time(fullPath, timeEc);
	return asset;
}

std::shared_ptr<UIStyleAsset> AssetStroageHelper::LoadUIStyle(AssetMeta& meta, std::shared_ptr<IAssetFullPathProvider> pathProvider)
{
	if (!pathProvider)
		return nullptr;

	auto asset = std::make_shared<UIStyleAsset>();

	UI::ResolveContext context;
	context.projectRoot = pathProvider->GetFullPath(AssetPath());
	context.exists = [](const std::string& path) { return std::filesystem::exists(path); };

	const std::string fullPath = pathProvider->GetFullPath(meta.path);
	auto style = std::make_shared<UI::UiStyle>();
	std::string error;
	if (UI::ParseStyleFile(fullPath, context, *style, error))
		asset->_style = std::move(style);
	std::error_code timeEc;
	asset->_lastWriteTime = std::filesystem::last_write_time(fullPath, timeEc);
	return asset;
}
