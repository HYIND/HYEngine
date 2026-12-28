#pragma once

#include "EngineExport.h"
#include "Entity.h"
#include "View.h"
#include "Types.h"
#include "SceneTreeNode.h"
#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"
#include <vector>

//#include "EntityManager.h"
//#include "ComponentManager.h"
//#include "SystemManager.h"

#include "ECSCore/EventSystem.h"
#include "ECSCore/LogicProfiler.h"

#include <functional>
#include <future>
#include <queue>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "CriticalSectionLock.h"

class Entity;
class System;

class EntityManager;
class ComponentManager;
class SystemManager;
class TransformSystem;

class HY_ENGINE_API World {

public:
	World();
	~World();

	// Exclusive access to ECS between complete scene frames. The guard must be
	// destroyed on the acquiring thread and before the World is destroyed.
	class HY_ENGINE_API EditorAccess
	{
	public:
		~EditorAccess();
		EditorAccess(const EditorAccess&) = delete;
		EditorAccess& operator=(const EditorAccess&) = delete;
		EditorAccess(EditorAccess&&) = delete;
		EditorAccess& operator=(EditorAccess&&) = delete;
	private:
		friend class World;
		explicit EditorAccess(World& world);
		World& m_world;
	};

	[[nodiscard]] EditorAccess AcquireEditorAccess();
	bool IsEditorAccessOwner() const;

	// Host scene-thread protocol. RunFrame includes UI dispatch and all world
	// updates. RequestFrameStop wakes a frame waiting for editor access.
	bool RunFrame(const std::function<void()>& frame, bool* waitedForEditor = nullptr);
	void RequestFrameStop();

	bool IsValidWorldEntity(Entity entity) const;

	// ==== Entity 创建 ====
	Entity createEntity();

	// 带标签创建（标签作为组件）
	template<typename TagType, typename... Args>
	Entity createEntityWithTag(Args&&... args);
	template<typename... TagTypes>
	Entity createEntityWithTags();

	std::vector<Entity> createEntities(uint32_t count);	// 批量创建

	// ==== Entity 销毁 ====
	void destroyEntity(const Entity& entity);

	void destroyEntityLater(const Entity& entity);

	template<typename EventType>
	void destroyEntityLaterWithEvent(const Entity& entity, const EventType& event);

	// ==== 组件操作 ====
	template<typename T, typename... Args>
	T& addComponent(const Entity& entity, Args&&... args);

	template<typename T>
	void removeComponent(const Entity& entity);

	template<typename T>
	T& getComponent(const Entity& entity);

	template<typename T>
	T* tryGetComponent(const Entity& entity);

	IComponent* tryGetComponentByID(const Entity& entity, ComponentTypeID componentTypeId);
	bool removeComponentByTypeID(const Entity& entity, ComponentTypeID componentTypeId);

	// ==== 查询 ====
	bool hasComponent(const Entity& entity, ComponentTypeID componentTypeId) const;

	template<typename T>
	bool hasComponent(const Entity& entity) const;

	template<typename... Ts>
	bool hasComponents(const Entity& entity) const;

	template<typename... Ts>
	bool hasComponents(const EntityID& entityId) const;

	template<typename... Ts>
	bool hasAnyComponent(const EntityID& entityId) const;

	// 获取拥有特定组件组合的所有Entity
	template<typename... Ts>
	std::vector<Entity> getEntitiesWith();

	// 获取指定组件中拥有任意一个指定组件的实体
	template<typename... Ts>
	std::vector<Entity> getEntitiesWithAny();

	template<typename... Ts>
	View<Ts...> getViewWith();

	uint32_t getAllEntityCount();
	std::vector<Entity> getAllEntity();

	Entity DuplicateEntity(const Entity& entity);

	// ==== System 操作 ====
	template<typename T, typename... Args>
	T& registerSystem(int priority = 0, Args&&... args);

	template<typename T>
	T* getSystem();

	void setSystemEnabled(const std::string& name, bool enabled);
	void setSystemPriority(const std::string& name, int priority);

	bool isSystemEnabled(const std::string& name) const;
	int getSystemPriority(const std::string& name) const;

	std::vector<std::string> getSystemNames() const;

	void update(float unscaledDeltaTime);

	void start();
	void stop();
	bool isRunning() const;

	uint64_t getFrameCount() const;
	uint64_t GetStructureVersion() const;
	void MarkStructureChanged();
	void setTimeScale(float scale);
	float getTimeScale() const;
	float getUnscaledDeltaTime() const;
	float getUnscaledWorldTime() const;  // World 运行以来累计的无缩放时间（毫秒）
	float getScaledWorldTime() const;    // World 运行以来累计的缩放后世界时间（毫秒）
	float getLogicDeltaTime() const;
	void setLogicDeltaTime(float dt);
	float getFixedDeltaTime() const;
	void setFixedDeltaTime(float dt);

	// ==== 逻辑性能统计（编辑器「调试 → 逻辑性能」）====
	// 通道随 World 一起活着，编辑器每帧根据窗口开关调 SetEnabled
	const std::shared_ptr<LogicProfilerChannel>& GetLogicProfiler() const { return m_logicProfiler; }
	// 正在进行的这次 update 的统计；只在场景线程的 update 期间有效，没在统计时为 nullptr。
	// 系统可以往里写计数（SetCounter），线程池任务只能写 renderSections 这类原子量。
	LogicFrameProfile* GetCurrentLogicProfile() const { return m_currentLogicProfile; }

	// ==== 事件操作 ====

	// 订阅感兴趣事件
	template<typename System, typename Event>
	void Subscribe(std::function<void(Event&)> callback);

	// 广播事件
	template<typename Event>
	void Emit(Event& event);

	template<typename Event>
	void Emit(const Event& event);

	template<typename Event, typename... Args>
	void Emit(Args &&... args);

public:	//Camera
	void SetMainCamera(const Entity& entity);
	Entity GetMainCameraEntity() const;
	bool HasMainCameraEntity() const;

public:	
	void RefreshSceneTree();
	const std::vector<SceneTreeNode>& GetSceneTreeNodes() const;

	// 父子关系修改（校验自引用 / 成环 / 必须有 Transform）。
	// parent 为空或无效则解除父子关系（保留本地 Transform 数值，世界位姿会跳变）。
	bool SetParent(const Entity& child, const Entity& parent);
	void ClearParent(const Entity& child);
	bool IsDescendant(const Entity& candidateAncestor, const Entity& entity) const;	// candidateAncestor 是否是 entity 本身或它的祖先（成环检测、界面过滤用）。
	bool SetParentKeepWorldTransform(const Entity& child, const Entity& parent);	// 改父但保持世界位姿不变：反算新的本地变换。
	void DestroyEntitySubtree(const Entity& entity);	// 销毁实体及其所有子孙（先删子孙，再删实体）。

	// 复制实体及其所有子孙，保持内部父子关系：新根沿用原实体的父节点（与原实体同级），
	// 子节点挂到对应的副本下面。outNewEntities 返回所有新建实体（根在前，按先序）。
	Entity DuplicateEntitySubtree(const Entity& entity, std::vector<Entity>* outNewEntities = nullptr);

public:
	// ---- 世界变换读取：Now = 沿 Parent 链现算（任何时刻准确）；Cached = 读 TransformSystem 本帧算好的缓存 ----
	// 缓存缺失时退回现算。

	// 取世界矩阵
	glm::mat4 GetWorldMatrixNow(const Entity& entity) const;
	glm::mat4 GetWorldMatrixCached(const Entity& entity) const;

	// 取世界 TRS（位置 / 旋转 / 缩放）；实体不存在或没有 Transform 返回 false
	bool GetWorldTransformNow(const Entity& entity, glm::vec3& position, glm::quat& rotation, glm::vec3& scale) const;
	bool GetWorldTransformCached(const Entity& entity, glm::vec3& position, glm::quat& rotation, glm::vec3& scale) const;

	// 写世界 TRS：有父节点时反算成本地变换再写进 Transform，根节点直接写（缓存要等下一次 TransformSystem 刷新，之前请用 Now 读）
	bool SetWorldTransform(const Entity& entity, const glm::vec3& position, const glm::quat& rotation, const glm::vec3& scale);

public:	
	// 异步Command流，在每轮循环前统一处理
	// 命令用 std::move_only_function 存：可以捕获只能移动的对象（unique_ptr、promise 等）。
	// 可拷贝的 lambda / std::function 照样能传（会拷贝或移动进来），调用方不用改。
	// 两个重载按能不能用 () / (World&) 调用来区分，和原来 std::function 的行为一致
	std::future<void> SubmitCommand(std::move_only_function<void()> command);
	std::future<void> SubmitCommand(std::move_only_function<void(World&)> command);
	void ProcessCommands();

private:
	template<typename... Ts>
	ComponentMask getComponentMask() const;

	template<typename... Ts>
	bool tryGetComponentMask(ComponentMask& out) const;

private:
	EntityManager* m_entityManager;
	ComponentManager* m_componentManager;
	SystemManager* m_systemManager;
	TransformSystem* m_transformSystem;

	std::unique_ptr<EventSystem> m_eventsystem;

	float m_logicDeltaTime = 1000.f / 60.0f;
	float m_logicUnscaledAccumulator = 0.0f; // 预留，逻辑层已改可变步长，不再使用

	float m_fixedDeltaTime = 1000.f / 60.0f; // 60Hz物理更新（真实时间节拍）
	float m_fixedUnscaledAccumulator = 0.0f;

	std::atomic<float> m_timeScale{ 1.0f };

	float m_unscaledDeltaTime = 0.0f;		// 当前帧的无缩放时间
	float m_unscaledWorldTime = 0.0f;		// World 运行以来累计的无缩放时间（真实时间，毫秒）
	float m_scaledWorldTime = 0.0f;			// World 运行以来累计的缩放后世界时间（毫秒）

	uint64_t m_frameCount = 0;
	uint64_t m_structureVersion = 0;

	std::atomic<bool> m_isRunning{ false };

	Entity m_MainCameraEntity;

	std::shared_ptr<LogicProfilerChannel> m_logicProfiler = std::make_shared<LogicProfilerChannel>();
	LogicFrameProfile* m_currentLogicProfile = nullptr;

private:
	struct CommandTask
	{
		std::move_only_function<void()> command;
		std::promise<void> promise;
	};

	// Protects the handoff state, never held while executing ECS code.
	mutable std::mutex m_accessMutex;
	std::condition_variable m_accessChanged;
	std::thread::id m_editorOwner;
	std::thread::id m_frameOwner;
	size_t m_editorDepth = 0;
	size_t m_editorRequests = 0;
	bool m_frameActive = false;
	bool m_frameStopping = false;
	void ReleaseEditorAccess();
	void FinishFrame();

	std::queue<CommandTask> m_commandQueue;
	CriticalSectionLock m_commandMutex;
};

#include "ECSCore/World.inl"
