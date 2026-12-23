#pragma once

#include "EngineExport.h"
#include "ECSCore/System.h"
#include "ECSCore/Entity.h"
#include "ECSCore/SceneTreeNode.h"
#include "glm/glm.hpp"
#include <cstdint>
#include <vector>

class World;

// 场景树变换求值：
//   Transform 只存本地变换（相对 Parent），TransformSystem 维护一份拓扑序（父先于子），
//   再把每个实体的世界矩阵写进 WorldTransform 组件。
class HY_ENGINE_API TransformSystem : public System
{
public:
	// 内置系统在 World 系统调度里的优先级：在 CameraFollow 之后、Destroy/Animation/Render 之前
	static constexpr int Priority = -4000;

	virtual void postUpdate(float deltaTime) override;

	// 保证拓扑序与世界矩阵缓存都是最新的：结构版本变了先重建拓扑，然后全量求值世界矩阵。
	// 由 World::RefreshSceneTree() 转发调用（编辑器步进 / 改父后立即刷新也走这里）。
	void RefreshSceneTree();

	// 只读拓扑序节点数组（先调 RefreshSceneTree 保证最新）。
	// 内容在下次结构变化重建时整体变化，不要跨帧持有引用/下标。
	const std::vector<SceneTreeNode>& GetOrderedNodes() const { return _nodes; }

private:
	void RebuildOrder();
	void EvaluateWorldTransforms();

	std::vector<SceneTreeNode> _nodes;		// 拓扑序：父一定在子前面
	std::vector<glm::mat4> _worldMatrices;	// 与 _nodes 对齐的临时世界矩阵
	uint64_t _builtStructureVersion = ~0ull;	// 当前拓扑序对应的 World 结构版本
};

HY_DECLARE_ECS_TYPE(TransformSystem, "hy.engine.system.Transform");
