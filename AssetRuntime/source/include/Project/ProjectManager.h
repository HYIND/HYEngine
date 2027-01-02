#pragma once

#include "EngineExport.h"
#include "AssetDescription.h"
#include "AssetDatabase.h"
#include "AssetStroage.h"
#include "Script/ScriptSystemVM.h"

struct ProjectModule
{
	std::string id;
	std::string debug;
	std::string release;
	bool enabled = true;
	bool operator==(const ProjectModule&) const = default;
};

class HY_ENGINE_API ProjectManager
{
public:
	// 工程状态归引擎所有（EngineRuntime 持有唯一实例），宿主通过引擎拿指针，
	// 不再用全局单例，免得编辑器/游戏/服务器各自持有一份“当前工程”。
	ProjectManager();
	~ProjectManager() = default;
	ProjectManager(const ProjectManager&) = delete;
	ProjectManager& operator=(const ProjectManager&) = delete;

	// 项目操作
	bool CreateProject(const std::string& filePath, const std::string& name);
	bool OpenProject(const std::string& filePath, std::string* error = nullptr);
	const std::vector<ProjectModule>& GetModules() const { return m_modules; }
	bool SaveModules(const std::vector<ProjectModule>& modules, std::string& error);
	bool SaveProject();
	bool CloseProject();
	bool IsProjectOpen() const;
	bool SetDefaultSceneGUID(const AssetGUID& guid);
	const AssetGUID& GetDefaultSceneGUID() const;

	// 获取
	std::shared_ptr<AssetDatabase> GetDatabase();
	std::string GetProjectFolderFullPath() const;
	std::string GetProjectFileFullPath() const;
	std::string GetProjectName() const;
	std::string GetProjectAssetFullPath(const AssetPath& assetPath) const;

	// 便捷资产操作。导入一律往 out 里追加这次产出的资产，产出几个都行。
	bool ImportStaticMeshAsset(const std::string& filePath, const std::string& assetPath, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	// 网格体/模型导入会产出多个资产（例如有骨骼时同时产出静态与蒙皮），所以收集到 vector 里。
	bool ImportMeshAsset(const std::string& filePath, const std::string& assetPath, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	bool ImportModelAsset(const std::string& filePath, const std::string& assetPath, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	bool ImportTextureAsset(const std::string& filePath, const std::string& assetPath, const TextureConfig& config, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	bool ImportAudioAsset(const std::string& filePath, const std::string& assetPath, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	// 动图：原文件拷进工程 + 导入配置；图集在加载时生成，不落盘
	bool ImportAnimatedImageAsset(const std::string& filePath, const std::string& assetPath, const TextureConfig& config, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	// Sprite：原图拷进工程 + 导入配置，区域之后在 Sprite 编辑器里编辑（没有区域时整张图就是一帧）
	bool ImportSpriteAsset(const std::string& filePath, const std::string& assetPath, const TextureConfig& config, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	// HDR 环境：把 .hdr 等距柱状图拷进工程 + 导入配置（cubeSize = 0 表示按源图自动推导）
	bool ImportHdrEnvironmentAsset(const std::string& filePath, const std::string& assetPath, const HdrEnvironmentConfig& config, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	// 同一张原图已经导入过的 type 资产（贴图 / 精灵）：元文件和原图在同一目录、名字是"前缀_编号_原图文件名.meta"，
	// 并且元文件里记的原图路径就是 sourcePath。转资产前用来提示重复
	std::vector<AssetMeta> FindImageAssetsFromSource(AssetType type, const AssetPath& sourcePath);
	bool ImportScriptAsset(const std::string& filePath, const std::string& assetPath, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	bool ImportUIDocumentAsset(const std::string& filePath, const std::string& assetPath, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);
	bool ImportUIStyleAsset(const std::string& filePath, const std::string& assetPath, std::vector<AssetMeta>* out = nullptr, bool autoSave = true);

	// .ui / .uistyle 这类"原样拷进工程"的文本资产共用这条导入逻辑。
	bool ImportTextAsset(const std::string& filePath, const std::string& assetPath, AssetType type, const std::string& expectedExtension, std::vector<AssetMeta>* out, bool autoSave);
	bool ImportMaterialAsset(const std::string& destPathStr, const MaterialProperties& prop, const std::map<TextureType, AssetGUID>& dependencyTexture, std::vector<AssetMeta>* out, bool autoSave = true, bool withMetaPrefix = true);
	// Virtual asset containing an EffectDefinition.
	bool ImportEffectAsset(const std::string& destPathStr, const EffectDefinition& params, std::vector<AssetMeta>* out, bool autoSave = true, bool withMetaPrefix = true);
	bool ImportAnimationGraphAsset(const std::string& destPathStr, const AnimationGraph& graph, std::vector<AssetMeta>* out, bool autoSave = true, bool withMetaPrefix = true);

	bool DeleteAsset(const AssetGUID& guid);
	bool RenameAsset(const AssetGUID& guid, const AssetPath& newAssetPath);

	std::vector<AssetMeta> GetAssetMetasInFolder(const AssetPath& folder);
	void DeleteAssetsInFolder(const fs::path& folderPath);

public:
	bool CreateSceneAsset(const std::string& fullPath, const SceneCodec& scene, AssetMeta* out = nullptr);

public:
	AssetLoadSession BeginLoadSession() { return m_storage->BeginLoadSession(); }
	std::shared_ptr<AssetObject> LoadAsset(AssetGUID guid);
	// 后台加载（不阻塞），同一个资产同时只会加载一次；见 AssetStroage::RequestAsset
	AssetStroage::AssetRequest RequestAsset(const AssetGUID& guid, AssetLoadPriority priority = AssetLoadPriority::Normal);
	bool SaveAsset(AssetGUID guid);
	// 统一后台加载器（缩略图等不进资产表的加载也走它）
	AssetLoader& GetAssetLoader() { return m_storage->GetLoader(); }

public:
	std::vector<std::shared_ptr<ScriptSourceData>> CheckScriptAssetChanges();
	std::vector<std::shared_ptr<UI::ParseResult>> CheckUIDocumentChanges();

private:
	std::string GenerateGUID();
	std::string GenerateAssetMetaPath(const AssetPath& path, AssetType type, bool withPrefix = true);
	AssetMeta CreateAssetMeta(AssetType type, const AssetPath& path, bool withPrefix = true);
	bool CreateSkinnedMeshAsset(const AssetPath& modelPath, std::vector<AssetMeta>* out = nullptr);
	bool CopyToProject(const std::string& filePathStr, const AssetPath& assetPath);
	void EnsureDirectories();
	void DeleteAssetsInFolderPrivate(const fs::path& folderPath);

private:
	std::shared_ptr<AssetDatabase> m_database;
	std::vector<ProjectModule> m_modules;
	std::shared_ptr<AssetStroage> m_storage;

	std::string m_projectPath;
	std::string m_projectName;
	AssetGUID m_defaultSceneGUID;
	bool m_isOpen = false;
};
