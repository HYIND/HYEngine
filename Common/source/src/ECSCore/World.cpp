#include "ECSCore/World.h"

#include <algorithm>
#include <cmath>

#include "ECSCore/EntityManager.h"
#include "ECSCore/ComponentManager.h"
#include "ECSCore/SystemManager.h"

#include "ECSCore/EventSystem.h"
#include "Systems/TransformSystem.h"
#include "CommonComponent.h"

namespace
{
	thread_local World* commandWorld = nullptr;
}

World::World() {
	m_entityManager = new EntityManager();
	m_componentManager = new ComponentManager();
	m_systemManager = new SystemManager();

	m_systemManager->setWorld(*this);

	m_eventsystem = std::make_unique<EventSystem>();

	m_transformSystem = &registerSystem<TransformSystem>(TransformSystem::Priority);
}

World::~World() {
	if (m_systemManager)
		delete m_systemManager;
	if (m_componentManager)
		delete m_componentManager;
	if (m_entityManager)
		delete m_entityManager;
}

void World::MarkStructureChanged()
{
	++m_structureVersion;
}

// 创建Entity
Entity World::createEntity() {
	++m_structureVersion;
	return Entity(this, m_entityManager->createEntity());
}

// 批量创建
std::vector<Entity> World::createEntities(uint32_t count) {
	++m_structureVersion;
	std::vector<Entity> entities;
	auto ids = m_entityManager->createMultiple(count);
	for (auto id : ids)
		entities.emplace_back(this, id);
	return entities;
}

// ==== Entity 销毁 ====

void World::destroyEntity(const Entity& entity) {
	if (!IsValidWorldEntity(entity))
		return;

	if (entity)
	{
		++m_structureVersion;
		m_componentManager->entityDestroyed(entity); // 清理组件
		m_entityManager->destroyEntity(entity.getId()); // 销毁实体
	}
}

void World::destroyEntityLater(const Entity& entity) {
	if (!IsValidWorldEntity(entity))
		return;

	m_eventsystem->Emit<EntityDestroyedEvent>(entity);
	if (auto* destroysystem = getSystem<DestroySystem>())
	{
		if (!entity.hasComponent<TagDestroy>())
			entity.addComponent<TagDestroy>();
	}
	else
		destroyEntity(entity);
}

IComponent* World::tryGetComponentByID(const Entity& entity, ComponentTypeID componentTypeId)
{
	if (!IsValidWorldEntity(entity))
		return nullptr;

	return entity ? m_componentManager->tryGetComponentByID(entity.getId(), componentTypeId) : nullptr;
}

bool World::removeComponentByTypeID(const Entity& entity, ComponentTypeID componentTypeId)
{
	if (!IsValidWorldEntity(entity))
		return false;

	ComponentSlotID slot = 0;
	if (!m_componentManager->tryGetComponentSlot(componentTypeId, slot))
		return false;
	if (!m_componentManager->removeComponentByID(entity, componentTypeId))
		return false;

	m_entityManager->removeComponent(entity.getId(), slot);
	++m_structureVersion;
	return true;
}

// ==== 查询 ====
bool World::hasComponent(const Entity& entity, ComponentTypeID componentTypeId) const {
	if (!IsValidWorldEntity(entity))
		return false;

	ComponentMask mask = m_entityManager->getEntityComponentMask(entity.getId());
	ComponentSlotID slot = 0;
	return m_componentManager->tryGetComponentSlot(componentTypeId, slot) && mask.test(slot);
}

uint32_t World::getAllEntityCount()
{
	return m_entityManager->getLivingEntityCount();
}

std::vector<Entity> World::getAllEntity()
{
	std::vector<Entity> result;
	std::vector<EntityID> allEntities;

	m_entityManager->getAllActiveEntities(allEntities);

	for (EntityID entityId : allEntities)
		result.push_back(Entity(this, entityId));

	return result;
}

Entity World::DuplicateEntity(const Entity& srcEntity)
{
	if (!IsValidWorldEntity(srcEntity))
		return createEntity();


	EntityID newEntityId = m_entityManager->createEntity();
	++m_structureVersion;
	Entity newEntity(this, newEntityId);
	if (!newEntity)
		return newEntity;

	std::vector<ComponentSlotID> slots;
	m_componentManager->DuplicateAllComponent(newEntity, srcEntity, slots);
	m_entityManager->setEntityComponentMasks(newEntityId, slots);

	return newEntity;
}

void World::setSystemEnabled(const std::string& name, bool enabled) {
	m_systemManager->setSystemEnabled(name, enabled);
}

void World::setSystemPriority(const std::string& name, int priority) {
	m_systemManager->setSystemPriority(name, priority);
}

bool World::isSystemEnabled(const std::string& name) const
{
	return m_systemManager->isSystemEnabled(name);
}
int World::getSystemPriority(const std::string& name) const
{
	return m_systemManager->getSystemPriority(name);
}

std::vector<std::string> World::getSystemNames() const
{
	return m_systemManager->getSystemNames();
}

void World::update(float unscaledDeltaTime)
{
	if (!m_isRunning)
		return;

	// 逻辑性能统计：窗口开着才挂 profile；结尾（含异常）统一收尾
	std::shared_ptr<LogicFrameProfile> profile;
	if (m_logicProfiler && m_logicProfiler->IsEnabled())
	{
		profile = std::make_shared<LogicFrameProfile>();
		profile->startUs = LogicProfileNowUs();
	}
	struct ProfileFrameGuard
	{
		World& world;
		~ProfileFrameGuard()
		{
			world.m_systemManager->BeginProfileFrame(nullptr);
			world.m_currentLogicProfile = nullptr;
		}
	} profileGuard{ *this };
	m_currentLogicProfile = profile.get();
	m_systemManager->BeginProfileFrame(profile.get());

	const float timeScale = m_timeScale.load(std::memory_order_relaxed);
	const float scaledDeltaTime = unscaledDeltaTime * timeScale;

	m_unscaledDeltaTime = unscaledDeltaTime;
	m_unscaledWorldTime += unscaledDeltaTime;
	m_scaledWorldTime += scaledDeltaTime;
	m_frameCount++;

	if (profile)
	{
		profile->frameIndex = m_frameCount;
		profile->logicBudgetMs = m_logicDeltaTime;
		profile->timeScale = timeScale;
		const int64_t commandsStart = LogicProfileNowUs();
		ProcessCommands();
		profile->commandsUs = LogicProfileNowUs() - commandsStart;
	}
	else
		ProcessCommands();

	m_logicUnscaledAccumulator += unscaledDeltaTime;
	bool shouupdateLogic = m_logicUnscaledAccumulator >= m_logicDeltaTime;
	if (shouupdateLogic)
	{
		m_logicUnscaledAccumulator -= m_logicDeltaTime;
		const float logicStep = m_logicDeltaTime * timeScale;
		m_systemManager->preUpdate(logicStep);
		m_systemManager->update(logicStep);
	}

	int fixedSteps = 0;
	bool fixedCatchUp = false;
	{
		// 固定时间步长更新（真实时间节拍，步长按 timeScale 缩放）
		const int MAX_ITERATIONS = 6;

		int iterations = 0;
		m_fixedUnscaledAccumulator += unscaledDeltaTime;
		while (m_fixedUnscaledAccumulator >= m_fixedDeltaTime && iterations < MAX_ITERATIONS)
		{
			m_systemManager->fixedUpdate(m_fixedDeltaTime * timeScale);
			m_fixedUnscaledAccumulator -= m_fixedDeltaTime;
			iterations++;
		}
		//if (iterations >= MAX_ITERATIONS && m_fixedUnscaledAccumulator > m_fixedDeltaTime)
		//{
		//	m_fixedUnscaledAccumulator = m_fixedDeltaTime;
		//}

		if (iterations >= MAX_ITERATIONS &&
			m_fixedUnscaledAccumulator > m_fixedDeltaTime * 3)
		{
			// 严重落后（>50ms），执行一次大步长更新追赶真实时间
			float largeStep = std::min(m_fixedUnscaledAccumulator, m_fixedDeltaTime * 3);
			m_systemManager->fixedUpdate(largeStep * timeScale);
			m_fixedUnscaledAccumulator -= largeStep;
			fixedCatchUp = true;
		}
		fixedSteps = iterations + (fixedCatchUp ? 1 : 0);
	}

	if (shouupdateLogic)
	{
		m_systemManager->postUpdate(m_logicDeltaTime * timeScale);
	}

	if (profile)
	{
		profile->logicUpdated = shouupdateLogic;
		profile->fixedSteps = fixedSteps;
		profile->fixedCatchUp = fixedCatchUp;
		profile->entityCount = getAllEntityCount();
		profile->endUs = LogicProfileNowUs();
		m_currentLogicProfile = nullptr;
		m_systemManager->BeginProfileFrame(nullptr);
		m_logicProfiler->Publish(std::move(profile));
	}
}

void World::start()
{
	std::lock_guard lock(m_accessMutex);
	m_frameStopping = false;
	m_isRunning = true;
}

void World::stop()
{
	std::lock_guard lock(m_accessMutex);
	m_isRunning = false;
	m_frameStopping = false;
	m_accessChanged.notify_all();
}

bool World::isRunning() const { return m_isRunning.load(); }

uint64_t World::getFrameCount() const { return m_frameCount; }

uint64_t World::GetStructureVersion() const { return m_structureVersion; }

void World::setTimeScale(float scale)
{
	if (!std::isfinite(scale))
		return;
	m_timeScale.store(std::clamp(scale, 0.0f, 100.0f), std::memory_order_relaxed);
}

float World::getTimeScale() const { return m_timeScale.load(std::memory_order_relaxed); }

float World::getUnscaledDeltaTime() const { return m_unscaledDeltaTime; }
float World::getUnscaledWorldTime() const { return m_unscaledWorldTime; }
float World::getScaledWorldTime() const { return m_scaledWorldTime; }

float World::getLogicDeltaTime() const { return m_logicDeltaTime; }

void World::setLogicDeltaTime(float dt) { m_logicDeltaTime = dt; }

float World::getFixedDeltaTime() const { return m_fixedDeltaTime; }

void World::setFixedDeltaTime(float dt) { m_fixedDeltaTime = dt; }

bool World::IsValidWorldEntity(Entity entity) const
{
	return entity && entity.getWorld() == this && m_entityManager && m_entityManager->isValid(entity.getId());
}

void World::SetMainCamera(const Entity& entity)
{
	if (m_MainCameraEntity) {
		m_MainCameraEntity.removeComponent<TagMainCamera>();
	}
	if (entity.isValid())
	{
		if (!entity.hasComponent<TagMainCamera>())
			entity.addComponent<TagMainCamera>();
		m_MainCameraEntity = entity;
	}
	else
		m_MainCameraEntity = Entity();
}

Entity World::GetMainCameraEntity() const { return m_MainCameraEntity; }

bool World::HasMainCameraEntity() const { return m_MainCameraEntity.isValid(); }

void World::RefreshSceneTree()
{
	if (m_transformSystem)
		m_transformSystem->RefreshSceneTree();
}

const std::vector<SceneTreeNode>& World::GetSceneTreeNodes() const
{
	static const std::vector<SceneTreeNode> kEmpty;
	return m_transformSystem ? m_transformSystem->GetOrderedNodes() : kEmpty;
}

bool World::IsDescendant(const Entity& candidateAncestor, const Entity& entity) const
{
	if (!candidateAncestor || !entity)
		return false;
	Entity current = entity;
	// 限深防御：数据成环时不会死循环
	for (uint32_t depth = 0; depth < MAX_ENTITIES; ++depth)
	{
		if (current == candidateAncestor)
			return true;
		auto* parentComp = current.tryGetComponent<Parent>();
		if (!parentComp || !parentComp->parent)
			return false;
		current = parentComp->parent;
	}
	return false;
}

bool World::SetParent(const Entity& child, const Entity& parent)
{
	if (!IsValidWorldEntity(child) || !child.hasComponent<Transform>())
		return false;
	if (!parent)
	{
		ClearParent(child);
		return true;
	}
	if (!IsValidWorldEntity(parent) || !parent.hasComponent<Transform>())
		return false;
	if (IsDescendant(child, parent))
		return false;

	auto* parentComp = child.tryGetComponent<Parent>();
	if (!parentComp)
	{
		parentComp = &child.addComponent<Parent>();
		parentComp->parent = parent;
		return true;	// addComponent 已让结构版本自增
	}
	if (parentComp->parent == parent)
		return true;
	parentComp->parent = parent;
	// 只是改 Parent 字段不会触发组件增删，这里显式通知结构变化
	MarkStructureChanged();
	return true;
}

void World::ClearParent(const Entity& child)
{
	if (child && child.hasComponent<Parent>())
		child.removeComponent<Parent>();
}

bool World::SetParentKeepWorldTransform(const Entity& child, const Entity& parent)
{
	if (!IsValidWorldEntity(child) || !child.hasComponent<Transform>())
		return false;
	const glm::mat4 childWorld = ComputeWorldMatrix(child);
	glm::mat4 newLocal = childWorld;
	if (parent)
	{
		if (!IsValidWorldEntity(parent) || !parent.hasComponent<Transform>())
			return false;
		if (IsDescendant(child, parent))
			return false;
		newLocal = glm::inverse(ComputeWorldMatrix(parent)) * childWorld;
	}
	if (!SetParent(child, parent))
		return false;
	child.getComponent<Transform>().SetMatrix(newLocal);
	return true;
}

void World::DestroyEntitySubtree(const Entity& entity)
{
	if (!IsValidWorldEntity(entity))
		return;

	// 先收集再删：删除父节点会清掉组件，不能边遍历边改
	std::vector<Entity> toDestroy;
	for (const Entity& e : getAllEntity())
	{
		if (e != entity && IsDescendant(entity, e))
			toDestroy.push_back(e);
	}
	for (const Entity& e : toDestroy)
	{
		if (IsValidWorldEntity(e))
			destroyEntity(e);
	}
	if (IsValidWorldEntity(entity))
		destroyEntity(entity);
}

Entity World::DuplicateEntitySubtree(const Entity& entity, std::vector<Entity>* outNewEntities)
{
	if (!IsValidWorldEntity(entity))
		return Entity();

	// 收集根和所有子孙，按“父 -> 子”组织（getAllEntity 顺序不保证父子相邻）
	std::vector<Entity> oldEntities;
	oldEntities.push_back(entity);
	for (const Entity& e : getAllEntity())
	{
		if (e != entity && IsDescendant(entity, e))
			oldEntities.push_back(e);
	}
	std::vector<int32_t> oldToIndex(MAX_ENTITIES, -1);
	for (int32_t i = 0; i < static_cast<int32_t>(oldEntities.size()); ++i)
	{
		const EntityID id = oldEntities[i].getId();
		if (id < oldToIndex.size())
			oldToIndex[id] = i;
	}
	std::vector<std::vector<int32_t>> children(oldEntities.size());
	for (int32_t i = 1; i < static_cast<int32_t>(oldEntities.size()); ++i)
	{
		int32_t parentIndex = 0;	// 直接父节点不在子树里时按根的子节点处理（数据异常兜底）
		if (auto* parentComp = oldEntities[i].tryGetComponent<Parent>(); parentComp && parentComp->parent)
		{
			const EntityID pid = parentComp->parent.getId();
			if (pid < oldToIndex.size() && oldToIndex[pid] >= 0)
				parentIndex = oldToIndex[pid];
		}
		children[parentIndex].push_back(i);
	}

	std::vector<Entity> newEntities(oldEntities.size());
	std::vector<int32_t> order;
	order.reserve(oldEntities.size());
	newEntities[0] = DuplicateEntity(entity);	// 根沿用原实体的 Parent，副本与原实体同级
	order.push_back(0);
	for (size_t head = 0; head < order.size(); ++head)
	{
		const int32_t oldIndex = order[head];
		const Entity newParent = newEntities[oldIndex];
		if (!newParent)
			continue;
		for (int32_t childIndex : children[oldIndex])
		{
			Entity newChild = DuplicateEntity(oldEntities[childIndex]);
			if (!newChild)
				continue;
			// DuplicateEntity 把 Parent 原样复制成了老父节点，这里改成对应的副本
			if (newChild.hasComponent<Parent>())
				SetParent(newChild, newParent);
			else
			{
				auto& parentComp = newChild.addComponent<Parent>();
				parentComp.parent = newParent;
			}
			newEntities[childIndex] = newChild;
			order.push_back(childIndex);
		}
	}

	if (outNewEntities)
	{
		outNewEntities->clear();
		outNewEntities->reserve(order.size());
		for (int32_t index : order)
			outNewEntities->push_back(newEntities[index]);
	}
	return newEntities[0];
}

glm::mat4 World::GetWorldMatrixNow(const Entity& entity) const
{
	return ComputeWorldMatrix(entity);
}

glm::mat4 World::GetWorldMatrixCached(const Entity& entity) const
{
	if (entity)
	{
		if (auto* worldTransform = entity.tryGetComponent<WorldTransform>())
			return worldTransform->matrix;
	}
	return ComputeWorldMatrix(entity);
}

namespace
{
	bool DecomposeWorldTRS(const glm::mat4& world, glm::vec3& position, glm::quat& rotation, glm::vec3& scale)
	{
		glm::vec3 skew;
		glm::vec4 perspective;
		glm::vec3 worldScale;
		glm::quat worldRotation;
		glm::vec3 worldPosition;
		if (!glm::decompose(world, worldScale, worldRotation, worldPosition, skew, perspective))
			return false;
		position = worldPosition;
		rotation = worldRotation;
		scale = worldScale;
		return true;
	}
}

bool World::GetWorldTransformNow(const Entity& entity, glm::vec3& position, glm::quat& rotation, glm::vec3& scale) const
{
	if (!IsValidWorldEntity(entity) || !entity.hasComponent<Transform>())
		return false;
	return DecomposeWorldTRS(GetWorldMatrixNow(entity), position, rotation, scale);
}

bool World::GetWorldTransformCached(const Entity& entity, glm::vec3& position, glm::quat& rotation, glm::vec3& scale) const
{
	if (!IsValidWorldEntity(entity) || !entity.hasComponent<Transform>())
		return false;
	return DecomposeWorldTRS(GetWorldMatrixCached(entity), position, rotation, scale);
}

bool World::SetWorldTransform(const Entity& entity, const glm::vec3& position, const glm::quat& rotation, const glm::vec3& scale)
{
	if (!IsValidWorldEntity(entity) || !entity.hasComponent<Transform>())
		return false;
	const glm::mat4 world = glm::translate(glm::mat4(1.0f), position)
		* glm::mat4_cast(rotation)
		* glm::scale(glm::mat4(1.0f), scale);

	glm::mat4 local = world;
	if (auto* parentComp = entity.tryGetComponent<Parent>())
	{
		const Entity parent = parentComp->parent;
		if (parent && IsValidWorldEntity(parent) && parent.hasComponent<Transform>())
			local = glm::inverse(ComputeWorldMatrix(parent)) * world;
	}
	entity.getComponent<Transform>().SetMatrix(local);
	return true;
}

World::EditorAccess::EditorAccess(World& world) : m_world(world)
{
	const auto self = std::this_thread::get_id();
	std::unique_lock lock(world.m_accessMutex);
	if (world.m_frameActive && world.m_frameOwner == self)
		throw std::logic_error("Cannot acquire editor access inside a scene frame");
	if (world.m_editorOwner == self)
	{
		++world.m_editorDepth;
		return;
	}
	++world.m_editorRequests;
	world.m_accessChanged.notify_all();
	world.m_accessChanged.wait(lock, [&] {
		return (!world.m_frameActive && world.m_editorDepth == 0)
			|| (world.m_frameStopping && world.m_isRunning.load());
	});
	--world.m_editorRequests;
	if (world.m_frameStopping && world.m_isRunning.load())
	{
		world.m_accessChanged.notify_all();
		throw std::runtime_error("World is stopping");
	}
	world.m_editorOwner = self;
	world.m_editorDepth = 1;
}

World::EditorAccess::~EditorAccess()
{
	m_world.ReleaseEditorAccess();
}

World::EditorAccess World::AcquireEditorAccess()
{
	return EditorAccess(*this);
}

bool World::IsEditorAccessOwner() const
{
	std::lock_guard lock(m_accessMutex);
	return m_editorDepth != 0 && m_editorOwner == std::this_thread::get_id();
}

void World::ReleaseEditorAccess()
{
	std::lock_guard lock(m_accessMutex);
	if (!m_editorDepth || m_editorOwner != std::this_thread::get_id())
		std::terminate();
	if (--m_editorDepth == 0)
	{
		m_editorOwner = {};
		m_accessChanged.notify_all();
	}
}

bool World::RunFrame(const std::function<void()>& frame, bool* waitedForEditor)
{
	{
		std::unique_lock lock(m_accessMutex);
		if (waitedForEditor) *waitedForEditor = m_editorDepth != 0 || m_editorRequests != 0;
		m_accessChanged.wait(lock, [&] {
			return m_frameStopping || (!m_frameActive && !m_editorDepth && !m_editorRequests);
		});
		if (m_frameStopping || !m_isRunning.load()) return false;
		m_frameActive = true;
		m_frameOwner = std::this_thread::get_id();
	}
	try
	{
		frame();
	}
	catch (...)
	{
		FinishFrame();
		throw;
	}
	FinishFrame();
	return true;
}

void World::FinishFrame()
{
	std::lock_guard lock(m_accessMutex);
	m_frameActive = false;
	m_frameOwner = {};
	m_accessChanged.notify_all();
}

void World::RequestFrameStop()
{
	std::lock_guard lock(m_accessMutex);
	m_frameStopping = true;
	m_accessChanged.notify_all();
}

std::future<void> World::SubmitCommand(std::move_only_function<void()> command)
{
	std::promise<void> promise;
	auto future = promise.get_future();
	if (commandWorld == this || IsEditorAccessOwner())
	{
		try
		{
			if (command) command();
			promise.set_value();
		}
		catch (...) { promise.set_exception(std::current_exception()); }
		return future;
	}

	{
		LockGuard guard(m_commandMutex);
		if (isRunning())
		{
			m_commandQueue.push({ std::move(command), std::move(promise) });
			return future;
		}
	}
	try
	{
		// A stopped world has no scene thread to drain the queue. Acquire
		// ownership here so other stopped-world callers cannot overlap.
		auto access = AcquireEditorAccess();
		if (command) command();
		promise.set_value();
	}
	catch (...) { promise.set_exception(std::current_exception()); }
	return future;
}

std::future<void> World::SubmitCommand(std::move_only_function<void(World&)> command)
{
	// move_only_function 的 operator() 不是 const：外层 lambda 要 mutable 才能调用捕获的 command
	auto lambda = [this, command = std::move(command)]() mutable -> void { if (command) command(*this); };
	return SubmitCommand(std::move_only_function<void()>(std::move(lambda)));
}

void World::ProcessCommands()
{
	std::queue<CommandTask> localQueue;
	{
		LockGuard guard(m_commandMutex);
		m_commandQueue.swap(localQueue);
	}

	World* previous = commandWorld;
	commandWorld = this;
	while (!localQueue.empty())
	{
		auto& task = localQueue.front();
		try
		{
			if (task.command) task.command();
			task.promise.set_value();
		}
		catch (...) { task.promise.set_exception(std::current_exception()); }
		localQueue.pop();
	}
	commandWorld = previous;
}
