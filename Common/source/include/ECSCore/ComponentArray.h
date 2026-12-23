#pragma once

#include "EngineExport.h"
#include <array>
#include <unordered_map>
#include <cassert>
#include <stdexcept>
#include "Types.h"
#include "ComponentTypes.h"
#include "IComponent.h"

class HY_ENGINE_API IComponentArray {
public:
	virtual ~IComponentArray() = default;
	virtual void removeComponent(const Entity& entity) = 0;
	virtual bool hasComponent(const EntityID& entityId) const = 0;
	virtual void entityDestroyed(const Entity& entity) = 0;
	virtual IComponent* tryGetComponentAsIComponent(const EntityID& entityId) = 0;
	virtual bool duplicateComponent(Entity& newEntity, const Entity& srcEntity) = 0;
};


template<typename T>
class ComponentArray : public IComponentArray {

public:
	template<typename... Args>
	T& addComponent(const Entity& entity, Args&&... args)
	{
		EntityID entityId = entity.getId();

		//assert(entityToIndex.find(entityId) == entityToIndex.end() &&"Entity already has this component!");
		if (auto ptr = tryGetComponent(entityId))
			return *ptr;

		uint32_t newIndex = NextIndex();
		entityToIndex[entityId] = newIndex;
		indexToEntity[newIndex] = entityId;

		new (&componentData[newIndex]) T(std::forward<Args>(args)...);
		try {
			T* elementPtr = &componentData[newIndex];
			if (IComponent* com = dynamic_cast<IComponent*>(elementPtr))
				com->OnAdd(entity);
		}
		catch (const std::bad_cast& e) {
		}
		return componentData[newIndex];
	}

	bool addComponent(const Entity& entity, const T& component)
	{
		EntityID entityId = entity.getId();

		//assert(entityToIndex.find(entityId) == entityToIndex.end() && "Entity already has this component!");
		if (auto ptr = tryGetComponent(entityId))
			return false;

		uint32_t newIndex = NextIndex();
		entityToIndex[entityId] = newIndex;
		indexToEntity[newIndex] = entityId;

		new (&componentData[newIndex]) T(component);
		try {
			T* elementPtr = &componentData[newIndex];
			if (IComponent* com = dynamic_cast<IComponent*>(elementPtr))
				com->OnAdd(entity);
		}
		catch (const std::bad_cast& e) {
			return false;
		}
		return true;
	}

	void removeComponent(const Entity& entity)
	{
		EntityID entityId = entity.getId();
		if (!hasComponent(entityId))
			return;

		// 获取要删除元素的索引
		uint32_t indexOfRemoved = entityToIndex[entityId];
		uint32_t indexOfLast = size - 1;

		try {
			T* elementPtr = &componentData[indexOfRemoved];
			if (IComponent* com = dynamic_cast<IComponent*>(elementPtr))
				com->OnRemove(entity);
		}
		catch (const std::bad_cast& e) {
		}

		// 将最后一个元素移动到被删除的位置
		if (indexOfRemoved != indexOfLast)
		{
			uint32_t lastEntityId = indexToEntity[indexOfLast];

			// 移动数据
			componentData[indexOfRemoved] = std::move(componentData[indexOfLast]);

			// 更新映射
			entityToIndex[lastEntityId] = indexOfRemoved;
			indexToEntity[indexOfRemoved] = lastEntityId;
		}

		// 删除旧的映射
		entityToIndex.erase(entityId);
		indexToEntity.erase(indexOfLast);

		size--;
	}

	T& getComponent(const EntityID& entityId) {
		auto it = entityToIndex.find(entityId);
		if (it == entityToIndex.end())
			throw std::runtime_error("ECS: entity does not have this component type");
		return componentData[it->second];
	}

	//const T& getComponent(EntityID entityId) const {
	//	assert(hasComponent(entityId) && "Entity does not have this component!");
	//	auto it = entityToIndex.find(entityId);
	//	return componentData[it->second];
	//}

	T* tryGetComponent(const EntityID& entityId)
	{
		if (!hasComponent(entityId))
			return nullptr;
		return &componentData[entityToIndex[entityId]];
	}

	IComponent* tryGetComponentAsIComponent(const EntityID& entityId) override {
		if (!hasComponent(entityId))
			return nullptr;
		T* comp = &componentData[entityToIndex[entityId]];
		if constexpr (std::is_base_of_v<IComponent, T>) {
			return static_cast<IComponent*>(comp);
		}
		return nullptr;
	}

	bool duplicateComponent(Entity& newEntity, const Entity& srcEntity) override
	{
		EntityID entityId = srcEntity.getId();
		if (!hasComponent(entityId))
			return false;

		const T& srcComp = componentData[entityToIndex[entityId]];

		if constexpr (std::is_base_of_v<IComponent, T>)
		{
			if (!srcComp.ShouldDuplicate())
				return false;
		}

		return addComponent(newEntity, srcComp);
	}

	bool hasComponent(const EntityID& entityId) const {
		return !entityToIndex.empty() && entityToIndex.find(entityId) != entityToIndex.end();
	}

	void entityDestroyed(const Entity& entity) override {
		EntityID entityId = entity.getId();
		if (hasComponent(entityId)) {
			removeComponent(entity);
		}
	}

	T* getData() { return componentData.data(); }

	EntityID getSize() const { return size; }

	void clear() {
		entityToIndex.clear();
		indexToEntity.clear();
		size = 0;
	}

	class Iterator {
	private:
		ComponentArray<T>& array;
		uint32_t index;

	public:
		Iterator(ComponentArray<T>& arr, uint32_t idx) : array(arr), index(idx) {}

		T& operator*() { return array.componentData[index]; }
		Iterator& operator++() { index++; return *this; }
		bool operator!=(const Iterator& other) const { return &array != &other.array || index != other.index; }
	};

	Iterator begin() { return Iterator(*this, 0); }
	Iterator end() { return Iterator(*this, size); }

private:
	uint32_t NextIndex() {
		return size++;
	}

private:

	std::array<T, MAX_ENTITIES> componentData;				// 存储组件数据的连续数组
	std::unordered_map<EntityID, uint32_t> entityToIndex;	// 实体ID到数组索引的映射
	std::unordered_map<uint32_t, EntityID> indexToEntity;	// 数组索引到实体ID的映射

	uint32_t size = 0;// 当前大小
};