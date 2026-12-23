#pragma once

#include "EngineExport.h"
#include <glm/glm.hpp>
#include <memory>

struct alignas(16) AABB
{
	alignas(16) glm::vec3 min;
	alignas(16) glm::vec3 max;

	AABB();
	AABB(const AABB& other);
	AABB(const glm::vec3& min, const glm::vec3& max);

	HY_ENGINE_API void extend(const glm::vec3& point);
	HY_ENGINE_API void extend(const AABB& other);
	HY_ENGINE_API bool isValid() const;
	HY_ENGINE_API bool isInside(const glm::vec3& point) const;
	HY_ENGINE_API float DistancePointToAABB(const glm::vec3& point);
	HY_ENGINE_API float DistancePointToAABBSqrt(const glm::vec3& point);
	HY_ENGINE_API void MakeTransform(const glm::mat4& mat);
	HY_ENGINE_API glm::vec3 GetCenter() const;
};

struct BVHNode {
	AABB aabb;
	int leftChild;   // 子节点索引，-1 表示叶子
	int rightChild;  // 子节点索引，-1 表示叶子
	int idFirst = 0;
	int idCount = 0;
};

struct HY_ENGINE_API BVHData
{
	std::vector<BVHNode> nodes;
	std::vector<int> indices;

	BVHData();
	BVHData(BVHData& other);
};

class HY_ENGINE_API BVHBuilder
{
public:
	static std::shared_ptr<BVHData> Build(const std::vector<AABB>& aabbs, size_t leaf_Object_Limit, size_t max_Depth);

private:
	static int BuildNode(std::shared_ptr<BVHData>& data, const std::vector<AABB>& aabbs, int start, int end, size_t leaf_Object_Limit, size_t cur_Depth, size_t max_Depth);
	static int ChooseAxis(std::shared_ptr<BVHData>& data, const std::vector<AABB>& aabbs, int start, int end);
	static AABB ComputeAABB(std::shared_ptr<BVHData>& data, const std::vector<AABB>& aabbs, int start, int end);
};