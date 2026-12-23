#pragma once

#include "EngineExport.h"
#include "ModelBase.h"
#include "StaticMeshLOD.h"
#include "Material.h"

struct StaticMeshInfo
{
	std::shared_ptr<StaticMesh> mesh;			// 本体，第 0 级；剔除 AABB / 光追 BVH 都用它
	std::shared_ptr<StaticMeshLOD> meshLod;		// 低模集合；空表示没有 LOD
	std::shared_ptr<Material> material;
};

class HY_ENGINE_API StaticModel :public ModelBase
{

public:
	StaticModel(const std::string& path);
	StaticModel();

	// meshLod 为空即"没有 LOD"，不会自动生成 —— 生成放在资产加载阶段（BuildStaticMeshLOD），
	// 运行期拼模型不该顺手做一次 O(n log n) 的简化。
	void AddMesh(std::shared_ptr<StaticMesh>& mesh, std::shared_ptr<Material> material = nullptr, std::shared_ptr<StaticMeshLOD> meshLod = nullptr);
	std::vector<StaticMeshInfo>& GetMeshInfos();

	AABB GetAABB();

	void MakeScale(const glm::vec3& scale);
	void MakeTranslate(const glm::vec3& trans);
	void MakeRotate(float angle, const glm::vec3& axis);
	void MakeTransform(const glm::mat4& mat);

public:
	struct CloneConfig
	{
		bool cloneMesh = true;
		bool cloneMaterial = true;

		CloneConfig() {}
		CloneConfig(bool cloneMesh, bool cloneMaterial)
			:cloneMesh(cloneMesh), cloneMaterial(cloneMaterial) {}
	};
	std::shared_ptr<StaticModel> Clone(const CloneConfig& config = {});
	std::shared_ptr<StaticModel> Clone(bool clonemesh, bool clonematerial);

private:
	void LoadModel(std::string const& path);
	void ProcessNode(aiNode* node, const aiScene* scene);

	StaticMeshInfo ProcessMesh(aiMesh* mesh, const aiScene* scene);

private:
	std::vector<StaticMeshInfo> _meshes;
};
