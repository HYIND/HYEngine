#include "Systems/TransformSystem.h"
#include "ECSCore/World.h"
#include "ECSCore/Types.h"
#include "CommonComponent.h"

void TransformSystem::postUpdate(float deltaTime)
{
	(void)deltaTime;
	RefreshSceneTree();
}

void TransformSystem::RefreshSceneTree()
{
	World& world = getWorld();
	// 粗粒度按需重建：场景结构（实体/组件/Parent）变了才重算拓扑序，否则直接沿用缓存
	if (_builtStructureVersion != world.GetStructureVersion())
		RebuildOrder();
	EvaluateWorldTransforms();
	// 重建时清掉失效 Parent、求值时首次补 WorldTransform 都会改结构版本，统一记在最后，
	// 下一帧不会因为自己引起的变化再多重建一次。
	_builtStructureVersion = world.GetStructureVersion();
}

void TransformSystem::RebuildOrder()
{
	World& world = getWorld();
	const std::vector<Entity> entities = world.getEntitiesWith<Transform>();
	const int32_t count = static_cast<int32_t>(entities.size());

	// 临时结构按“实体列表下标”建图，BFS 拿到拓扑序后再整体换到拓扑序下标空间
	std::vector<int32_t> buildParent(count, -1);
	std::vector<int32_t> buildFirstChild(count, -1);
	std::vector<int32_t> buildNextSibling(count, -1);

	std::vector<int32_t> buildOfEntity(MAX_ENTITIES, -1);
	for (int32_t i = 0; i < count; ++i)
	{
		const EntityID id = entities[i].getId();
		if (id < buildOfEntity.size())
			buildOfEntity[id] = i;
	}

	// 解析父指针：父实体不存在 / 已销毁 / 没有 Transform 时退化成根，顺手清掉失效的 Parent
	for (int32_t i = 0; i < count; ++i)
	{
		auto* parentComp = entities[i].tryGetComponent<Parent>();
		if (!parentComp)
			continue;
		const Entity parent = parentComp->parent;
		int32_t parentBuild = -1;
		if (parent && parent != entities[i] && parent.getId() < buildOfEntity.size())
			parentBuild = buildOfEntity[parent.getId()];
		if (parentBuild >= 0)
			buildParent[i] = parentBuild;
		else
			entities[i].removeComponent<Parent>();
	}

	// 按实体列表下标建子链表（BFS 只用来求序）
	for (int32_t i = 0; i < count; ++i)
	{
		const int32_t p = buildParent[i];
		if (p < 0)
			continue;
		buildNextSibling[i] = buildFirstChild[p];
		buildFirstChild[p] = i;
	}

	std::vector<int32_t> order;			// 拓扑序 -> 实体列表下标
	std::vector<int32_t> slotOfBuild(count, -1);	// 实体列表下标 -> 拓扑序
	order.reserve(count);
	auto append = [&](int32_t buildIndex)
	{
		slotOfBuild[buildIndex] = static_cast<int32_t>(order.size());
		order.push_back(buildIndex);
	};

	// 从所有根开始 BFS：父节点一定比子节点先进 order
	for (int32_t i = 0; i < count; ++i)
	{
		if (buildParent[i] < 0)
			append(i);
	}
	for (size_t head = 0; head < order.size(); ++head)
	{
		for (int32_t child = buildFirstChild[order[head]]; child >= 0; child = buildNextSibling[child])
			append(child);
	}
	// 环数据防御：走不到的节点当根处理
	for (int32_t i = 0; i < count; ++i)
	{
		if (slotOfBuild[i] < 0)
			append(i);
	}

	// 落成对外的拓扑序节点数组：父下标必然已经写过
	_nodes.clear();
	_nodes.resize(count);
	for (int32_t slot = 0; slot < count; ++slot)
	{
		const int32_t buildIndex = order[slot];
		SceneTreeNode& node = _nodes[slot];
		node = SceneTreeNode{};
		node.entity = entities[buildIndex];
		const int32_t p = buildParent[buildIndex];
		node.parent = p >= 0 ? slotOfBuild[p] : -1;
	}
	// 子链表换到拓扑序下标空间（slot 递增处理，父一定先于子）
	for (int32_t slot = 0; slot < count; ++slot)
	{
		const int32_t p = _nodes[slot].parent;
		if (p < 0)
			continue;
		_nodes[slot].nextSibling = _nodes[p].firstChild;
		_nodes[p].firstChild = slot;
	}

	_worldMatrices.resize(count);
}

void TransformSystem::EvaluateWorldTransforms()
{
	_worldMatrices.resize(_nodes.size());
	for (size_t slot = 0; slot < _nodes.size(); ++slot)
	{
		const SceneTreeNode& node = _nodes[slot];
		const glm::mat4 local = node.entity.getComponent<Transform>().GetMatrix();
		const glm::mat4 world = node.parent >= 0 ? _worldMatrices[node.parent] * local : local;
		_worldMatrices[slot] = world;

		auto* worldTransform = node.entity.tryGetComponent<WorldTransform>();
		if (!worldTransform)
			worldTransform = &node.entity.addComponent<WorldTransform>();
		worldTransform->matrix = world;
	}
}
