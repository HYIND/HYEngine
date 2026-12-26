#include "UI/MessageBus.h"

#include "ECSCore/World.h"

#include <algorithm>
#include <utility>

namespace UI
{
	bool MessageBus::Register(const std::string& moduleId, const std::string& topic, MessageHandler handler)
	{
		if (moduleId.empty() || topic.empty() || !handler)
			return false;

		std::lock_guard<CriticalSectionLock> lock(m_mutex);

		const auto moduleIt = m_table.find(moduleId);
		if (moduleIt == m_table.end())
		{
			Entry entry;
			entry.moduleId = moduleId;
			entry.topics.emplace(topic, Subscription{ topic, std::move(handler) });
			m_table.emplace(moduleId, std::move(entry));
			return true;
		}

		return moduleIt->second.topics.emplace(topic, Subscription{ topic, std::move(handler) }).second;
	}

	bool MessageBus::RegisterUiCommand(const std::string& moduleId, const std::string& command, UiEventHandler handler)
	{
		if (!handler)
			return false;

		return Register(moduleId, command,
			[handler = std::move(handler)](const Message& message, Message&, World& world)
			{
				handler(ToUiEvent(message), world);
			});
	}

	void MessageBus::UnregisterByModule(const std::string& moduleId)
	{
		std::lock_guard<CriticalSectionLock> lock(m_mutex);
		m_table.erase(moduleId);
	}

	bool MessageBus::Post(Message message)
	{
		PendingEntry entry;
		entry.message = std::move(message);
		return Enqueue(std::move(entry));
	}

	bool MessageBus::Post(const UiEvent& event)
	{
		return Post(FromUiEvent(event));
	}

	bool MessageBus::Post(const std::vector<UiEvent>& events)
	{
		if (events.empty())
			return false;

		// 只在渲染线程上做这次转换；入队一次锁。
		std::vector<Message> batch;
		batch.reserve(events.size());
		for (const auto& event : events)
			batch.push_back(FromUiEvent(event));

		bool accepted = false;
		for (auto& message : batch)
		{
			PendingEntry entry;
			entry.message = std::move(message);
			accepted = Enqueue(std::move(entry)) || accepted;
		}
		return accepted;
	}

	bool MessageBus::EnqueueLocked(PendingEntry entry)
	{
		if (!HasHandlerLocked(entry.message.topic))
			return false;

		// 丢掉最旧的：宁可丢失一条陈旧的点击，也不要让队列吃满内存。
		if (m_pending.size() >= MaxPendingEvent)
		{
			ResolveWaiter(m_pending.front().waiter, false);
			m_pending.erase(m_pending.begin());
		}
		m_pending.push_back(std::move(entry));
		return true;
	}

	bool MessageBus::Enqueue(PendingEntry entry)
	{
		std::lock_guard<CriticalSectionLock> lock(m_mutex);
		return EnqueueLocked(std::move(entry));
	}

	void MessageBus::ResolveWaiter(const std::shared_ptr<SendWaiter>& waiter, bool succeeded)
	{
		if (!waiter)
			return;
		{
			std::lock_guard<std::mutex> lock(waiter->mutex);
			waiter->succeeded = succeeded;
			waiter->done = true;
		}
		waiter->cv.notify_one();
	}

	bool MessageBus::Send(const Message& source, Message& dest)
	{
		dest = Message{};
		std::shared_ptr<SendWaiter> waiter;
		bool immediate = false;
		{
			std::lock_guard<CriticalSectionLock> lock(m_mutex);
			// 没有活动帧上下文：没有人会 Pump，直接失败。
			if (m_dispatchThread == std::thread::id{})
				return false;
			if (m_dispatchThread == std::this_thread::get_id())
			{
				// 同线程不能阻塞等自己的 Pump；立即执行并接受插队语义。
				immediate = true;
			}
			else
			{
				// 判定上下文与入队在同一把锁内，避免与 Discard 之间出现"入队后无人消费"的窗口。
				waiter = std::make_shared<SendWaiter>();
				PendingEntry entry;
				entry.message = source;
				entry.waiter = waiter;
				if (!EnqueueLocked(std::move(entry)))
					return false;
			}
		}

		if (immediate)
			return DispatchImmediate(source, dest);

		std::unique_lock<std::mutex> waitLock(waiter->mutex);
		waiter->cv.wait(waitLock, [&] { return waiter->done; });
		if (!waiter->succeeded)
			return false;
		dest = waiter->dest;
		return true;
	}

	bool MessageBus::Send(const Message& source)
	{
		Message ignored;
		return Send(source, ignored);
	}

	bool MessageBus::HasHandlerLocked(const std::string& topic) const
	{
		for (const auto& [moduleId, entry] : m_table)
			if (entry.topics.contains(topic))
				return true;
		return false;
	}

	bool MessageBus::BeginDispatch(World& world)
	{
		std::lock_guard<CriticalSectionLock> lock(m_mutex);
		// m_dispatchThread 是上下文的唯一标志；有值即已处于派发上下文。
		if (m_dispatchThread != std::thread::id{})
			return false;
		m_dispatchWorld = &world;
		m_dispatchThread = std::this_thread::get_id();
		return true;
	}

	void MessageBus::EndDispatch()
	{
		std::lock_guard<CriticalSectionLock> lock(m_mutex);
		m_dispatchThread = {};
		m_dispatchWorld = nullptr;
		m_dispatchDepth = 0;
	}

	bool MessageBus::DispatchImmediate(const Message& source, Message& dest)
	{
		dest = Message{};
		std::vector<std::pair<std::string, MessageHandler>> subscribers;
		World* world = nullptr;
		{
			std::lock_guard<CriticalSectionLock> lock(m_mutex);
			// 调用方已由 Send 确认处于派发上下文中；取随上下文绑定的 World 与订阅者。
			world = m_dispatchWorld;
			for (const auto& [moduleId, entry] : m_table)
			{
				const auto found = entry.topics.find(source.topic);
				if (found != entry.topics.end())
					subscribers.emplace_back(moduleId, found->second.handler);
			}
		}

		if (subscribers.empty())
			return false;
		std::sort(subscribers.begin(), subscribers.end(),
			[](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });

		for (auto& [moduleId, handler] : subscribers)
		{
			{
				std::lock_guard<CriticalSectionLock> lock(m_mutex);
				++m_dispatchDepth;
			}
			handler(source, dest, *world);
			{
				std::lock_guard<CriticalSectionLock> lock(m_mutex);
				--m_dispatchDepth;
			}
		}
		return true;
	}

	PumpReport MessageBus::Pump(World& world)
	{
		std::vector<PendingEntry> batch;
		uint32_t baseDepth = 0;
		{
			// 只在换手的时候拿锁。锁本身是递归的，持锁调 handler 不会死锁，
			// 但那样会把渲染线程的 Post 卡在派发期间，所以还是换完就放。
			// 帧派发上下文由宿主 BeginDispatch 建立，Pump 不负责设置/清理。
			std::lock_guard<CriticalSectionLock> lock(m_mutex);
			baseDepth = m_dispatchDepth;
			batch.swap(m_pending);
		}

		struct DispatchScope
		{
			MessageBus& self;
			uint32_t baseDepth;
			~DispatchScope()
			{
				std::lock_guard<CriticalSectionLock> lock(self.m_mutex);
				self.m_dispatchDepth = baseDepth;
			}
		} scope{ *this, baseDepth };

		PumpReport report;
		for (const auto& entry : batch)
		{
			const Message& message = entry.message;
			// 把这一条消息的全部订阅者先抄出来，然后放锁调用：handler 里可能又要
			// Register / UnregisterByModule，直接迭代 m_table 会踩到被改的容器
			std::vector<std::pair<std::string, MessageHandler>> subscribers;
			{
				std::lock_guard<CriticalSectionLock> lock(m_mutex);
				for (const auto& pair : m_table)
				{
					const Entry& module = pair.second;
					const auto found = module.topics.find(message.topic);
					if (found != module.topics.end())
						subscribers.emplace_back(module.moduleId, found->second.handler);
				}
			}

			if (subscribers.empty())
			{
				++report.unclaimed;
				if (std::find(report.unclaimedCommands.begin(), report.unclaimedCommands.end(), message.topic)
					== report.unclaimedCommands.end())
				{
					report.unclaimedCommands.push_back(message.topic);
				}
				ResolveWaiter(entry.waiter, false);
				continue;
			}

			// unordered_map 的遍历顺序不保证，排序让同一条 topic 的派发顺序稳定可复现。
			std::sort(subscribers.begin(), subscribers.end(),
				[](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });

			Message ignoredResponse;
			Message& response = entry.waiter ? entry.waiter->dest : ignoredResponse;
			for (const auto& subscriber : subscribers)
			{
				if (auto& handle = subscriber.second)
				{
					{
						std::lock_guard<CriticalSectionLock> lock(m_mutex);
						++m_dispatchDepth;
					}
					handle(message, response, world);
					{
						std::lock_guard<CriticalSectionLock> lock(m_mutex);
						--m_dispatchDepth;
					}
				}
			}
			ResolveWaiter(entry.waiter, true);
			++report.dispatched;
		}
		return report;
	}

	std::size_t MessageBus::Discard()
	{
		std::vector<PendingEntry> dropped;
		{
			std::lock_guard<CriticalSectionLock> lock(m_mutex);
			dropped.swap(m_pending);
		}
		for (const auto& entry : dropped)
			ResolveWaiter(entry.waiter, false);
		return dropped.size();
	}

	std::size_t MessageBus::PendingCount() const
	{
		std::lock_guard<CriticalSectionLock> lock(m_mutex);
		return m_pending.size();
	}
}
