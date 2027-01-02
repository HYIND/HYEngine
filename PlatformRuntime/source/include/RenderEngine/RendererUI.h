#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>

#include "Helper/TripleBuffer.h"
#include "RenderEngine/RenderFrameData.h"
#include "Input/EngineInputContext.h"

#include <string>
#include <unordered_map>
#include <vector>

struct ImGuiContext;
struct ImDrawList;
struct ImFont;
class Texture2D;
class ImGuiTextureCache;

namespace Render
{
	class HY_ENGINE_API RendererUI
	{
	public:
		RendererUI();
		~RendererUI();

		RendererUI(const RendererUI&) = delete;
		RendererUI& operator=(const RendererUI&) = delete;

		void Render(const std::shared_ptr<Texture2D>& target, uint64_t sceneGeneration = 0);
		void Shutdown();

		// 帧数据通道：RenderSystem 往这里写，RendererUI 在 Render 时取最新一份。
		using FrameBuffer = TripleBuffer<std::shared_ptr<RenderUIFrameData>>;
		std::shared_ptr<FrameBuffer> GetFrameBuffer() const { return m_frameBuffer; }

		// 输入源：宿主把鼠标/文字喂进 EngineInputContext，这里每帧读一次翻成 ImGuiIO 事件。
		void SetInputContext(std::shared_ptr<EngineInputContext> context) { m_input = std::move(context); }

		// 引擎内部 UI 输入开关：关闭时不再把输入喂给 ImGui，也不产出 UI 交互事件。
		// 这是引擎内部事件循环的事，与宿主的键鼠转发闸门相互独立。
		void SetUiInputEnabled(bool enabled) noexcept { m_uiInputEnabled.store(enabled, std::memory_order_relaxed); }
		bool IsUiInputEnabled() const noexcept { return m_uiInputEnabled.load(std::memory_order_relaxed); }

		// 这一帧 UI 上发生的交互事件（取走即清空）。事件结构体由 Common 的 UI::UiEvent 定义，
		// 渲染层只负责产出，派发是 UI::MessageBus 的事。
		std::vector<UI::UiEvent> PollEvents();

		// 引擎级场景转场 UI：不挂在 World 上，World 替换期间仍可绘制。
		void SetTransitionOverlay(RenderUIFrameData::View view);
		void ClearTransitionOverlay(uint64_t revealOnGeneration = 0);
		bool HasTransitionOverlay() const;

	private:
		// 按 RenderUIFrameData 画这一帧的内容。
		void DrawUiContent(const std::shared_ptr<RenderUIFrameData>& frame, uint64_t sceneGeneration);
		void DrawNode(::ImDrawList* drawList, const UI::UiNode& node,
			const UI::ParseResult& parsed, UI::UiInstanceState* instance,
			float scaleX, float scaleY, float offsetX, float offsetY);

		// 画一个图像引用（Sprite / Texture / 动图），支持 fit（fill / contain / cover / none）和九宫格；
		// 返回是否画成（引用解析失败时调用方退回纯色块）
		// region：Sprite 的区域名，为空或找不到就画整张图
		bool DrawImage(::ImDrawList* drawList, const std::string& reference, const std::string& region, const UI::UiNode& node, const UI::StyleFields& style,
			UI::UiInstanceState* instance, float x, float y, float w, float h, float scaleX, float scaleY, unsigned int color, float rounding);

		// 把 EngineInputContext 里的鼠标/文字翻成 ImGuiIO 事件（坐标换算到渲染目标像素）。
		void FeedInput(float targetWidth, float targetHeight);

		bool EnsureContext();
		// ImGui 的 Vulkan 后端跟着颜色格式建管线：格式变了要重建一次。
		bool EnsureBackend(vk::Format format);
		void ShutdownBackend();

	private:
		ImGuiContext* m_context = nullptr;

		// 常规/粗体两套字形
		ImFont* m_font = nullptr;
		ImFont* m_boldFont = nullptr;

		vk::Format m_format = vk::Format::eUndefined;
		bool m_backendReady = false;

		std::chrono::steady_clock::time_point m_lastFrameTime{};

		std::shared_ptr<FrameBuffer> m_frameBuffer;
		mutable std::mutex m_transitionMutex;
		std::optional<RenderUIFrameData::View> m_transitionOverlay;
		uint64_t m_revealOnGeneration = 0;
		std::shared_ptr<EngineInputContext> m_input;
		std::atomic<bool> m_uiInputEnabled{ true };
		std::vector<UI::UiEvent> m_events;

		// 本上下文的贴图描述符缓存（随后端创建 / 重建时清空）
		std::unique_ptr<ImGuiTextureCache> m_textureCache;
		// 正在画的那个视图的图像表（DrawUiContent 里逐视图切换）
		const Render2D::UIImageTable* m_currentImages = nullptr;
		// UI 时钟（毫秒）与动图节点的起始时间
		float m_uiTimeMs = 0.0f;
		std::unordered_map<uint64_t, float> m_animationStart;

		// 没有实例状态时的兜底（例如调试用的一帧数据没带 instance）。
		UI::UiNodeState m_fallbackState;
	};
}
