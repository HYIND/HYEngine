#pragma once

#include "EngineExport.h"
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "glm/glm.hpp"

using SkeletonNodeIndex = uint32_t;

struct HY_ENGINE_API SkeletonNode
{
	static constexpr SkeletonNodeIndex InvalidIndex = std::numeric_limits<SkeletonNodeIndex>::max();

	SkeletonNodeIndex parentIndex = InvalidIndex;
	std::vector<SkeletonNodeIndex> childIndices;
	std::string name;
	std::string path;
	glm::mat4 bindLocalTransform{ 1.0f };
	glm::mat4 inverseBindTransform{ 1.0f };
};

struct HY_ENGINE_API Skeleton
{
	std::vector<SkeletonNode> nodes;
	std::unordered_map<std::string, SkeletonNodeIndex> pathToNode;
	std::unordered_map<std::string, std::vector<SkeletonNodeIndex>> nameToNodes;

	SkeletonNodeIndex AddNode(const std::string& name, const std::string& path, SkeletonNodeIndex parentIndex, const glm::mat4& bindLocalTransform);
	SkeletonNodeIndex FindNodeByPath(const std::string& path) const;
	SkeletonNodeIndex FindUniqueNodeByName(const std::string& name) const;

	std::shared_ptr<Skeleton> Clone() const;
};

struct aiNode;


struct SkeletonIndex
{
	Skeleton skeleton;
	std::unordered_map<const aiNode*, SkeletonNodeIndex> nodeIds;
};

HY_ENGINE_API SkeletonIndex BuildSkeletonIndex(aiNode* rootNode);

// 单独加载一份骨架资产。骨骼名可能重复，所以蒙皮的逆绑定矩阵按 aiNode 指针取。
HY_ENGINE_API std::shared_ptr<Skeleton> LoadSkeleton(const std::string& path);
