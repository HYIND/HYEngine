#pragma once

#include "ECSCore/Entity.h"
#include <cstdint>

// 场景树的一个节点（放在拓扑序数组里，父节点的下标一定小于子节点的下标）。
// 由 World 内置的 TransformSystem 维护，经 World::GetSceneTreeNodes() 只读访问。
struct SceneTreeNode
{
	Entity entity;
	int32_t parent = -1;		// 父节点在数组里的下标，-1 = 根
	int32_t firstChild = -1;	// 第一个子节点的下标，-1 = 无
	int32_t nextSibling = -1;	// 同父的下一个兄弟下标，-1 = 无
};
