#pragma once

#include "EngineExport.h"
// 引擎消息总线

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "UI/Message.h"
#include "UI/UiTypes.h"

class World;

namespace UI
{
	using MessageHandler = std::function<void(const Message&, Message&, World&)>;
	using UiEventHandler = std::function<void(const UiEvent&, World&)>;

	struct CommandInfo
	{
		std::string command;
		std::string moduleId;
	};

	// 一次 Pump 的结果
	struct PumpReport
	{
		int dispatched = 0;	// 至少有一个订阅者并已派发的消息数（多订阅者只算一次）。
		int unclaimed = 0;	// 没有任何订阅者的消息数。
		std::vector<std::string> unclaimedCommands;
	};

	class HY_ENGINE_API MessageBus
	{
	public:
		bool Register(const std::string& moduleId, const std::string& topic, MessageHandler handler);
		bool RegisterUiCommand(const std::string& moduleId, const std::string& command, UiEventHandler handler);

		// 模块卸载时整块删掉。
		void UnregisterByModule(const std::string& moduleId);

		// 生产侧
		bool Post(Message message);
		bool Post(const UiEvent& event);
		bool Post(const std::vector<UiEvent>& events);

		// 同步请求：
		//   非派发线程：入队按 FIFO 等待场景线程派发完成，并把共享 dest 带回调用方；
		//   派发线程（BeginDispatch 建立的帧上下文内）：立即执行，但会插队、不保 FIFO 顺序；
		//   无活动帧上下文：返回 false（没有人会 Pump，不能阻塞等待）。
		// 场景停止 / 队列被丢弃时未完成的 Send 会被唤醒并返回 false。
		bool Send(const Message& source, Message& dest);
		bool Send(const Message& source);

		// 由宿主在持有 World 访问权的帧开始时调用（如 World::RunFrame 回调内），
		// 建立本帧的派发上下文；同一线程不可重复 BeginDispatch。
		bool BeginDispatch(World& world);
		void EndDispatch();

		PumpReport Pump(World& world);	// 消费侧，取出全部待处理消息并派发给全部订阅者。
		std::size_t Discard();			// 取出来后丢掉消息；同时唤醒并取消所有等待中的 Send。
		
		std::size_t PendingCount() const;// 还没被取走的消息数（诊断用）。

	private:
		struct Subscription
		{
			std::string topic;
			MessageHandler handler;
		};

		struct Entry
		{
			std::string moduleId;
			std::unordered_map<std::string, Subscription> topics;
		};

		// Send 的完成凭证。队列项和等待方各持一份 shared_ptr，任一方先销毁都不悬空。
		struct SendWaiter
		{
			std::mutex mutex;
			std::condition_variable cv;
			Message dest;
			bool done = false;
			bool succeeded = false;
		};

		struct PendingEntry
		{
			Message message;
			std::shared_ptr<SendWaiter> waiter;
		};

		bool Enqueue(PendingEntry entry);
		bool EnqueueLocked(PendingEntry entry);	// 调用方须持有 m_mutex
		bool DispatchImmediate(const Message& source, Message& dest);
		bool HasHandlerLocked(const std::string& topic) const;
		static void ResolveWaiter(const std::shared_ptr<SendWaiter>& waiter, bool succeeded);

	private:
		static constexpr std::size_t MaxPendingEvent = 8192;

		mutable CriticalSectionLock m_mutex;
		std::vector<PendingEntry> m_pending;

		// moduleId -> Entry
		std::unordered_map<std::string, Entry> m_table;

		// 派发上下文由 m_dispatchThread 唯一表示（默认 id = 无上下文；
		// BeginDispatch 绑定当前场景线程，EndDispatch 重置）。
		// 只要 m_dispatchThread 有值，本帧的 World 就随该上下文一起绑定在
		// m_dispatchWorld 上：Send 用它识别调用方就是派发线程，并取出 World 交给 handler，
		// 无需再单独判 m_dispatchWorld。
		std::thread::id m_dispatchThread;
		World* m_dispatchWorld = nullptr;
		uint32_t m_dispatchDepth = 0;   // handler 派发嵌套层数，仅用于诊断与重入保护
	};
}
