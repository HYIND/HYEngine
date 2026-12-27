#include "ImguiLayout.h"
#include "ECSCore/World.h"
#include "ImguiLayoutInternal.h"

#include "Helper/FileIO.h"
#include "glm/gtc/type_ptr.hpp"
#include "CommonComponent.h"
#include "PropertiesHelper.h"
#include "DDGIEditor.h"
#include "ViewportIcons.h"
#include "PhysicsDebugView.h"
#include "PhysicsShapeFromModel.h"
#include "RenderProfilerPanel.h"
#include "LogicProfilerPanel.h"
#include "RenderOptionPanels.h"
#include "IconManager.h"
#include "Sprite2DEditor.h"
#include "TextAssetEditor.h"
#include "AssetThumbnails.h"
#include "MaterialPreview.h"
#include "Render/Systems/RenderSystem.h"
#include "RenderEngine/Renderer3D.h"
#include "VulkanRenderEngine/General/EditorViewport.h"
#include "PlatformRuntimeComponents.h"
#include "SceneCodec/ComponentCodec.h"
#include <filesystem>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <array>
#include <future>
#include <vector>
#include <mutex>
#include <optional>
#include "glm/gtc/matrix_transform.hpp"
#include "Coroutine.h"
#include "EditorTags.h"
#include "Input/EngineInputContext.h"

#include <Windows.h>
#include <shellapi.h>
#include <shlwapi.h>

#pragma comment(lib, "shlwapi.lib")
#include <string>


bool g_showSelectionBounds = false;

namespace
{
	// Area light corner-drag state: which entity/corner is being dragged, and the size at drag start
	// (dragging reads the delta from the start, not frame-to-frame, so float error can't accumulate).
	struct AreaLightDragState
	{
		EntityID entity = std::numeric_limits<EntityID>::max();
		int corner = -1;			// 0..3, matches the corner order used when drawing the handles
		ImVec2 mouseStart = ImVec2(0, 0);	// screen pos at the moment the handle was clicked; the drag delta is measured from here, not from the rect center
		float startWidth = 1.0f;					// 世界空间宽度（已乘世界缩放）
		float startHeight = 1.0f;
		float widthScale = 1.0f;					// 世界缩放（用于把世界尺寸换算回 AreaLightData 的本地尺寸）
		float heightScale = 1.0f;
		glm::vec3 planeOrigin = glm::vec3(0.0f);	// light center at drag start
		glm::vec3 right = glm::vec3(1, 0, 0), up = glm::vec3(0, 1, 0);	// unit axes at drag start
	};

	AreaLightDragState s_areaLightDrag;

	// Forward decl: defined after this function, but used inside it to preview the scale-gizmo's live result.
	glm::vec2 EffectiveAreaLightSize(const AreaLightData& area, const Transform* transform);

	// Area light gizmo: draw the rect outline + a normal arrow when an area light is selected.
	// The math is cheap (4 corners from Transform), so this runs synchronously unlike the OBB bounds task below.
	//
	// blockedByGizmo 由调用方在【本帧 Manipulate 执行之后】算好传进来(IsUsing || IsOver)。
	// 不要在这里直接读 ImGuizmo::IsUsing():这个函数必须排在平移/缩放 gizmo 之后画才能拿到本帧状态,
	// 而早于它画的时候读到的是上一帧的值 —— 那正是「角点和 gizmo 同时进入拖拽」的根因
	void DrawAreaLightGizmo(EditorApp* app, const std::vector<Entity>& selection, const glm::mat4& viewProjGL, const ImVec2& viewportPos, const ImVec2& viewportSize, bool blockedByGizmo)
	{
		if (selection.empty() || viewportSize.x <= 0.0f || viewportSize.y <= 0.0f)
			return;

		auto toScreen = [&](const glm::vec4& clip) -> std::optional<ImVec2>
			{
				if (clip.w <= 1e-3f)
					return std::nullopt;
				const glm::vec3 ndc = glm::vec3(clip) / clip.w;
				return ImVec2(viewportPos.x + (ndc.x * 0.5f + 0.5f) * viewportSize.x, viewportPos.y + (0.5f - ndc.y * 0.5f) * viewportSize.y);
			};

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		constexpr ImU32 kAreaColor = IM_COL32(255, 200, 90, 255);
		constexpr ImU32 kNormalColor = IM_COL32(120, 220, 255, 255);
		constexpr ImU32 kHandleColor = IM_COL32(255, 230, 140, 255);
		constexpr ImU32 kHandleHoverColor = IM_COL32(255, 255, 255, 255);
		constexpr float kHandleHalfPx = 5.0f;		// half-size (px) of the drawn handle square
		constexpr float kHandleHitPx = 9.0f;		// hit-test radius (px), a bit larger than the drawn square so it's easy to grab

		const ImVec2 mouse = ImGui::GetMousePos();
		const bool mouseDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
		const bool mouseClicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
		const bool mouseReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
		// gizmo 优先:平移/旋转/缩放手柄一旦正在用或者鼠标悬在它上面,角点就不响应新的点击。
		// 用 IsOver 而不只是 IsUsing 是为了让"悬停在轴上也抢不到角点" —— 否则按下那一瞬间
		// 视觉上角点高亮、实际动的却是 gizmo,手感很怪
		const bool blockedByOtherGizmo = blockedByGizmo;

		World* world = app ? app->GetWorld() : nullptr;

		// Active drag: only touch the one entity/corner being dragged; mouse-up or Esc ends it.
		if (s_areaLightDrag.corner >= 0)
		{
			bool stillSelected = false;
			for (const Entity& e : selection)
				if (e.getId() == s_areaLightDrag.entity) { stillSelected = true; break; }

			if (!mouseDown || !stillSelected || ImGui::IsKeyPressed(ImGuiKey_Escape))
			{
				s_areaLightDrag.corner = -1;
			}
			else if (world)
			{
				// Map the mouse's screen delta back onto the rect plane using the right/up unit axes.
				// Orthographic approximation: fine near the viewport center; wide-FOV edges will be a bit off.
				const auto startScreenOpt = toScreen(viewProjGL * glm::vec4(s_areaLightDrag.planeOrigin, 1.0f));
				const glm::vec3 referenceCorner = s_areaLightDrag.planeOrigin
					+ s_areaLightDrag.right * s_areaLightDrag.startWidth * 0.5f
					+ s_areaLightDrag.up * s_areaLightDrag.startHeight * 0.5f;
				const auto cornerDirScreenOpt = toScreen(viewProjGL * glm::vec4(referenceCorner, 1.0f));

				if (startScreenOpt && cornerDirScreenOpt)
				{
					const ImVec2 startScreen = *startScreenOpt;
					const ImVec2 cornerDirScreen = *cornerDirScreenOpt;
					// Screen distance from the plane origin to the reference corner gives a rough px-to-world scale
					// (avoids solving the full perspective equation; good enough for a drag handle).
					const float screenDist = std::max(1.0f, std::hypot(cornerDirScreen.x - startScreen.x, cornerDirScreen.y - startScreen.y));
					const float worldHalfDiag = 0.5f * std::sqrt(s_areaLightDrag.startWidth * s_areaLightDrag.startWidth + s_areaLightDrag.startHeight * s_areaLightDrag.startHeight);
					const float worldPerPixel = worldHalfDiag / screenDist;

					const float signX = (s_areaLightDrag.corner == 0 || s_areaLightDrag.corner == 3) ? 1.0f : -1.0f;	// corner order matches corners[] below
					const float signY = (s_areaLightDrag.corner == 0 || s_areaLightDrag.corner == 1) ? 1.0f : -1.0f;

					// Delta is measured from where the mouse was when the handle was first clicked, not from the rect center
					// (the rect center is only used above to derive worldPerPixel, the px-to-world scale).
					const float dx = (mouse.x - s_areaLightDrag.mouseStart.x) * worldPerPixel;
					const float dy = -(mouse.y - s_areaLightDrag.mouseStart.y) * worldPerPixel;	// screen y is down, world up is up

					float newWidth = s_areaLightDrag.startWidth + 2.0f * signX * dx;
					float newHeight = s_areaLightDrag.startHeight + 2.0f * signY * dy;
					newWidth = std::clamp(newWidth, 0.05f, 1000.0f);
					newHeight = std::clamp(newHeight, 0.05f, 1000.0f);
					const float widthScale = s_areaLightDrag.widthScale;
					const float heightScale = s_areaLightDrag.heightScale;

					world->SubmitCommand([entityId = s_areaLightDrag.entity, newWidth, newHeight, widthScale, heightScale](World& w)
						{
							Entity e(&w, entityId);
							if (!e.isValid())
								return;
							auto* light = e.tryGetComponent<RenderLight>();
							auto* area = light ? light->GetData<AreaLightData>() : nullptr;
							if (area)
							{
								area->width = newWidth / widthScale;
								area->height = newHeight / heightScale;
							}
						});
				}
				// if either projects behind the camera this frame, skip silently and keep the last width/height
			}
		}

		for (const Entity& entity : selection)
		{
			const auto* light = entity.tryGetComponent<RenderLight>();
			if (!light || light->type != LightType::Area || !world)
				continue;
			const auto* area = light->GetData<AreaLightData>();
			if (!area)
				continue;
			// 世界位姿（跟随父节点）；世界缩放随缩放手柄实时变化
			glm::vec3 worldPosition, worldScale;
			glm::quat worldRotation;
			if (!world->GetWorldTransformNow(entity, worldPosition, worldRotation, worldScale))
				continue;

			const glm::mat3 rot = glm::mat3_cast(worldRotation);
			const glm::vec3 rightUnit = rot * glm::vec3(1.0f, 0.0f, 0.0f);
			const glm::vec3 upUnit = rot * glm::vec3(0.0f, 1.0f, 0.0f);
			const glm::vec3 absScale = glm::abs(worldScale);
			const float widthScale = std::max(absScale.x, 1.0e-4f);
			const float heightScale = std::max(absScale.y, 1.0e-4f);
			const glm::vec2 effectiveSize(area->width * widthScale, area->height * heightScale);
			const glm::vec3 right = rightUnit * (effectiveSize.x * 0.5f);
			const glm::vec3 up = upUnit * (effectiveSize.y * 0.5f);
			const glm::vec3 normal = rot * glm::vec3(0.0f, 0.0f, 1.0f);
			const glm::vec3& center = worldPosition;

			// Corner order: 0=++ 1=-+ 2=-- 3=+- (right, up), matching signX/signY in the drag logic above.
			const glm::vec3 corners[4] = {
				center + right + up, center - right + up, center - right - up, center + right - up
			};
			std::optional<ImVec2> screenCorners[4];
			for (int i = 0; i < 4; ++i)
				screenCorners[i] = toScreen(viewProjGL * glm::vec4(corners[i], 1.0f));

			for (int i = 0; i < 4; ++i)
			{
				const auto& a = screenCorners[i];
				const auto& b = screenCorners[(i + 1) % 4];
				if (a && b)
					drawList->AddLine(*a, *b, kAreaColor, 2.0f);
			}

			// Corner handles: square + hit test. Only react to a new click while nothing is being dragged.
			const bool thisEntityDragging = s_areaLightDrag.corner >= 0 && s_areaLightDrag.entity == entity.getId();
			for (int i = 0; i < 4; ++i)
			{
				if (!screenCorners[i])
					continue;
				const ImVec2& p = *screenCorners[i];
				const float dist = std::hypot(mouse.x - p.x, mouse.y - p.y);
				const bool hovered = !blockedByOtherGizmo && s_areaLightDrag.corner < 0 && dist <= kHandleHitPx;

				if (hovered && mouseClicked && world)
				{
					s_areaLightDrag.entity = entity.getId();
					s_areaLightDrag.corner = i;
					s_areaLightDrag.mouseStart = mouse;
					s_areaLightDrag.startWidth = effectiveSize.x;
					s_areaLightDrag.startHeight = effectiveSize.y;
					s_areaLightDrag.widthScale = widthScale;
					s_areaLightDrag.heightScale = heightScale;
					s_areaLightDrag.planeOrigin = center;
					s_areaLightDrag.right = rightUnit;
					s_areaLightDrag.up = upUnit;
				}

				const ImU32 handleColor = (hovered || (thisEntityDragging && s_areaLightDrag.corner == i)) ? kHandleHoverColor : kHandleColor;
				drawList->AddRectFilled(ImVec2(p.x - kHandleHalfPx, p.y - kHandleHalfPx), ImVec2(p.x + kHandleHalfPx, p.y + kHandleHalfPx), handleColor);
			}

			const float arrowLen = std::max(0.1f, std::min(effectiveSize.x, effectiveSize.y) * 0.5f);
			const auto centerScreen = toScreen(viewProjGL * glm::vec4(center, 1.0f));
			const auto tipScreen = toScreen(viewProjGL * glm::vec4(center + normal * arrowLen, 1.0f));
			if (centerScreen && tipScreen)
				drawList->AddLine(*centerScreen, *tipScreen, kNormalColor, 2.0f);
			if (area->twoSided)
			{
				const auto backTipScreen = toScreen(viewProjGL * glm::vec4(center - normal * arrowLen * 0.6f, 1.0f));
				if (centerScreen && backTipScreen)
				{
					const ImU32 dimColor = (kNormalColor & 0x00FFFFFFu) | (uint32_t(128) << 24);
					drawList->AddLine(*centerScreen, *backTipScreen, dimColor, 1.5f);
				}
			}
		}

		if (mouseReleased)
			s_areaLightDrag.corner = -1;
	}

	// Effective width/height while a drag has scale != 1 (same pattern as DDGIEditor::EffectiveCounts):
	// lets the property panel / gizmo preview show the live result without touching AreaLightData yet.
	glm::vec2 EffectiveAreaLightSize(const AreaLightData& area, const Transform* transform)
	{
		const glm::vec3 scale = transform ? glm::abs(transform->scale) : glm::vec3(1.0f);
		return glm::vec2(area.width * scale.x, area.height * scale.y);
	}

	// Drag end: fold the standard scale gizmo's scale.x/scale.y into width/height, then reset scale to 1
	// (rotation is kept, unlike DDGI volumes, since area lights do support arbitrary orientation).
	void FinalizeAreaLightTransform(Entity entity)
	{
		auto* light = entity.tryGetComponent<RenderLight>();
		auto* area = light ? light->GetData<AreaLightData>() : nullptr;
		auto* transform = entity.tryGetComponent<Transform>();
		if (!light || light->type != LightType::Area || !area || !transform)
			return;
		const glm::vec2 effective = EffectiveAreaLightSize(*area, transform);
		area->width = std::max(effective.x, 0.01f);
		area->height = std::max(effective.y, 0.01f);
		transform->scale = glm::vec3(1.0f);
	}
}


namespace
{
	// ---------------- 编辑器视口里的 2D 层：点选、手柄 ----------------

	// ---------------- 选中集合（多选 / 框选） ----------------
	// ImguiLayout::selectedEntity 始终是选中列表里的第一个（DDGI、阴影调试、单选时的手柄 / 属性面板等照旧只看它）；
	// 完整列表按加入顺序放在 s_selection 里。别处直接给 selectedEntity 赋值（删除、复制、切场景等）时，
	// SyncSelection 发现两者对不上，就把列表重置成只有它一个。
	// 多选只支持用手柄一起调整变换：属性面板只读、只显示变换组件，删除 / 复制在多选时不可用
	enum class SelectMode { Replace, Add, Toggle };

	std::vector<Entity> s_selection;
	uint64_t s_selectionVersion = 1;		// 选中每变一次 +1：异步拾取的结果据此判断还能不能用
	Entity s_hierarchyRangeAnchor;			// 层级面板 Shift 区间选的起点：上一次不带 Shift 点的那一行

	// 按下时的修饰键：Ctrl = 切换，Shift = 加入，否则替换
	SelectMode SelectModeFromKeys()
	{
		const ImGuiIO& io = ImGui::GetIO();
		if (io.KeyCtrl)
			return SelectMode::Toggle;
		if (io.KeyShift)
			return SelectMode::Add;
		return SelectMode::Replace;
	}

	bool IsSelected(Entity entity)
	{
		return entity && std::find(s_selection.begin(), s_selection.end(), entity) != s_selection.end();
	}

	void SetSelectionList(const std::vector<Entity>& list)
	{
		std::vector<Entity> unique;
		unique.reserve(list.size());
		for (const Entity& e : list)
		{
			if (e && std::find(unique.begin(), unique.end(), e) == unique.end())
				unique.push_back(e);
		}
		const Entity first = unique.empty() ? Entity() : unique.front();
		if (unique == s_selection && ImguiLayout::selectedEntity == first)
			return;
		s_selection = std::move(unique);
		ImguiLayout::selectedEntity = first;
		++s_selectionVersion;
	}

	// 每帧用选中之前调一次：吸收别处对 selectedEntity 的直接赋值，去掉已经销毁的实体
	void SyncSelection(World* world)
	{
		const Entity first = s_selection.empty() ? Entity() : s_selection.front();
		if (ImguiLayout::selectedEntity != first)
		{
			s_selection.clear();
			if (ImguiLayout::selectedEntity)
				s_selection.push_back(ImguiLayout::selectedEntity);
			++s_selectionVersion;
		}
		if (!world)
			return;
		const size_t before = s_selection.size();
		std::erase_if(s_selection, [&](const Entity& e) { return !e || !world->IsValidWorldEntity(e); });
		if (s_selection.size() != before)
		{
			ImguiLayout::selectedEntity = s_selection.empty() ? Entity() : s_selection.front();
			++s_selectionVersion;
		}
	}

	// picked 按顺序排；Replace 时原来的第一个也在 picked 里就让它继续排第一（框选后手柄不跳到别的物体上）
	void ApplySelection(const std::vector<Entity>& picked, SelectMode mode)
	{
		std::vector<Entity> list;
		switch (mode)
		{
		case SelectMode::Replace:
		{
			const Entity first = s_selection.empty() ? Entity() : s_selection.front();
			if (first && std::find(picked.begin(), picked.end(), first) != picked.end())
				list.push_back(first);
			list.insert(list.end(), picked.begin(), picked.end());
			break;
		}
		case SelectMode::Add:
			list = s_selection;
			list.insert(list.end(), picked.begin(), picked.end());
			break;
		case SelectMode::Toggle:
			list = s_selection;
			for (const Entity& e : picked)
			{
				auto it = std::find(list.begin(), list.end(), e);
				if (it != list.end())
					list.erase(it);
				else
					list.push_back(e);
			}
			break;
		}
		SetSelectionList(list);
	}

	// ---------------- 多选删除（确认后执行） ----------------
	// 编辑器没有撤销，多选时右键菜单的 Delete 不直接删，先弹确认框；单选时照旧直接删。
	// 请求时把当前选中拍个快照，确认框在 DrawSceneView 末尾（所有窗口之外）打开和绘制，层级面板、视口的菜单共用一个
	struct MultiDeleteConfirm
	{
		bool requested = false;			// 本帧要打开确认框
		std::vector<Entity> entities;	// 要删除的实体（请求时的选中）
	};
	MultiDeleteConfirm s_multiDelete;
	constexpr const char* kMultiDeletePopup = "删除实体##ConfirmMultiDelete";
	// 确认框里最多列出多少个名字，其余的只显示数量
	constexpr size_t kMultiDeleteListMax = 10;

	void RequestMultiDelete()
	{
		s_multiDelete.requested = true;
		s_multiDelete.entities = s_selection;
	}

	// 最近一次从 2D 层点选到的实体：它用 2D 手柄直接改 Transform2D
	Entity s_pickedBy2D;

	// 2D 手柄每帧要用的相机：异步从场景线程取，界面用上一份结果，不阻塞界面线程
	struct Gizmo2DCameraCache
	{
		std::mutex mutex;
		VKRenderContext::Camera2DData camera;
		bool valid = false;
	};
	Gizmo2DCameraCache s_gizmo2DCamera;

	// 和 2D 渲染一致：按渲染目标的尺寸算可见区域（还没有目标时退回视口尺寸）
	VKRenderContext::View2D Viewport2DView(const VKRenderContext::Camera2DData& camera, EditorApp* app, const ImVec2& viewportSize)
	{
		uint32_t width = app->GetRenderTargetWidth();
		uint32_t height = app->GetRenderTargetHeight();
		if (width == 0 || height == 0)
		{
			width = static_cast<uint32_t>(std::max(1.0f, viewportSize.x));
			height = static_cast<uint32_t>(std::max(1.0f, viewportSize.y));
		}
		return VKRenderContext::ComputeView2D(camera, width, height);
	}

	// 鼠标位置 -> 2D 世界，点选最上面的 2D 实体
	Entity Pick2DAtMouse(EditorApp* app, const ImVec2& mouse, const ImVec2& viewportPos, const ImVec2& viewportSize)
	{
		World* world = app ? app->GetWorld() : nullptr;
		if (!world || viewportSize.x <= 0.0f || viewportSize.y <= 0.0f)
			return Entity();

		const glm::vec2 uv((mouse.x - viewportPos.x) / viewportSize.x, (mouse.y - viewportPos.y) / viewportSize.y);
		Entity picked;
		world->SubmitCommand([&](World& w)
			{
				const auto view = Viewport2DView(RenderSystem::GetActiveCamera2D(w), app, viewportSize);
				picked = RenderSystem::Pick2D(w, view.ScreenToWorld(uv * view.targetSize));
			}).get();
		return picked;
	}

	// 选中的实体用不用 2D 手柄：从 2D 层点选到的，或者只有 Transform2D、没有 3D Transform 的
	bool Use2DGizmo(Entity entity)
	{
		if (!entity || !entity.isValid() || !entity.tryGetComponent<Transform2D>())
			return false;
		return entity == s_pickedBy2D || !entity.tryGetComponent<Transform>();
	}

	// ---------------- 手柄（单选 / 多选） ----------------
	// 只选一个时保持原来的规则（Use2DGizmo：从 2D 层点选到的、或者只有 Transform2D 的用 2D 手柄，否则用 3D 手柄）。
	// 多选时：只要有一个实体有 Transform 就调 Transform（3D 手柄），否则有 Transform2D 就调 Transform2D（2D 手柄）；
	// 手柄放在列表里第一个有对应组件的实体（anchor）上、跟着它走，属性面板也显示它；
	// 改动作用于所有有对应组件的选中实体，没有对应组件的不受影响
	struct GizmoTargets
	{
		bool is3D = false;
		bool is2D = false;
		Entity anchor;
		std::vector<Entity> entities;		// 有对应组件的选中实体，第一个是 anchor
	};

	GizmoTargets ResolveGizmoTargets()
	{
		GizmoTargets targets;
		if (s_selection.size() <= 1)
		{
			const Entity e = ImguiLayout::selectedEntity;
			if (!e || !e.isValid())
				return targets;
			if (Use2DGizmo(e))
				targets.is2D = true;
			else if (e.tryGetComponent<Transform>())
				targets.is3D = true;
			else
				return targets;
			targets.anchor = e;
			targets.entities.push_back(e);
			return targets;
		}

		for (const Entity& e : s_selection)
		{
			if (e.isValid() && e.tryGetComponent<Transform>())
				targets.entities.push_back(e);
		}
		if (!targets.entities.empty())
			targets.is3D = true;
		else
		{
			for (const Entity& e : s_selection)
			{
				if (e.isValid() && e.tryGetComponent<Transform2D>())
					targets.entities.push_back(e);
			}
			targets.is2D = !targets.entities.empty();
		}
		if (!targets.entities.empty())
			targets.anchor = targets.entities.front();
		return targets;
	}

	// ── 2D 手柄 ──
	// 拖动开始时记下每个实体的值；之后每帧按 anchor 相对开始时的变化，从各自的开始值算新值（绝对赋值，不累积误差）：
	//   平移：加同样的位移；旋转：绕 anchor 的位置转同样的角度（位置跟着绕，各自的角度也加上）；缩放：各自的缩放乘同样的比例
	struct Transform2DState
	{
		Entity entity;
		glm::vec2 position{ 0.0f };
		float rotation = 0.0f;
		glm::vec2 scale{ 1.0f };
	};

	struct Gizmo2DDrag
	{
		bool active = false;
		Transform2DState anchorStart;
		Transform2DState current;				// 拖动中 anchor 的值（手柄用它，不等场景线程写回）
		std::vector<Transform2DState> starts;	// 其它实体拖动开始时的值
	};
	Gizmo2DDrag s_gizmo2DDrag;

	void Draw2DGizmo(EditorApp* app, const GizmoTargets& targets, const ImVec2& viewportSize, ImGuizmo::OPERATION operation, ImGuizmo::MODE mode, const float* snap)
	{
		World* world = app ? app->GetWorld() : nullptr;
		const Entity anchor = targets.anchor;
		auto* transform = anchor ? anchor.tryGetComponent<Transform2D>() : nullptr;
		if (!world || !transform)
		{
			s_gizmo2DDrag.active = false;
			return;
		}

		world->SubmitCommand([](World& w)
			{
				const auto camera = RenderSystem::GetActiveCamera2D(w);
				std::lock_guard lock(s_gizmo2DCamera.mutex);
				s_gizmo2DCamera.camera = camera;
				s_gizmo2DCamera.valid = true;
			});

		VKRenderContext::Camera2DData camera;
		{
			std::lock_guard lock(s_gizmo2DCamera.mutex);
			if (!s_gizmo2DCamera.valid)
				return;
			camera = s_gizmo2DCamera.camera;
		}

		const auto view2D = Viewport2DView(camera, app, viewportSize);
		// 2D 世界 y 朝下、viewProj 是 Vulkan 裁剪空间；ImGuizmo 按 OpenGL 习惯（NDC y 朝上）映射到屏幕，所以把 y 翻回来
		const glm::mat4 projection = glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, -1.0f, 1.0f)) * view2D.viewProj;
		const glm::mat4 view(1.0f);

		const bool continuing = s_gizmo2DDrag.active && s_gizmo2DDrag.anchorStart.entity == anchor;
		const Transform2DState cur = continuing ? s_gizmo2DDrag.current
			: Transform2DState{ anchor, transform->position, transform->rotation, transform->scale };
		const glm::vec2 position = cur.position;
		const float rotation = cur.rotation;
		const glm::vec2 scale = cur.scale;
		glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(position, 0.0f))
			* glm::rotate(glm::mat4(1.0f), glm::radians(rotation), glm::vec3(0.0f, 0.0f, 1.0f))
			* glm::scale(glm::mat4(1.0f), glm::vec3(scale, 1.0f));

		ImGuizmo::OPERATION op = ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Y;
		if (operation == ImGuizmo::ROTATE)
			op = ImGuizmo::ROTATE_Z;
		else if (operation == ImGuizmo::SCALE)
			op = ImGuizmo::SCALE_X | ImGuizmo::SCALE_Y;

		ImGuizmo::SetOrthographic(true);
		ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), op, mode, glm::value_ptr(model), nullptr, snap);
		ImGuizmo::SetOrthographic(false);
		if (!ImGuizmo::IsUsing())
		{
			s_gizmo2DDrag.active = false;
			return;
		}

		// 拆回位置 / 旋转 / 缩放；只写当前操作改的那一项，免得浮点误差把别的分量慢慢带偏
		glm::vec2 newPosition = position;
		float newRotation = rotation;
		glm::vec2 newScale = scale;
		const glm::vec2 ex(model[0]);
		const glm::vec2 ey(model[1]);
		if (operation == ImGuizmo::ROTATE || operation == ImGuizmo::SCALE)
		{
			// x 缩放为负（镜像）时，x 轴方向和旋转方向相反
			const float lengthX = glm::length(ex);
			if (lengthX < 1e-6f)
				return;
			const glm::vec2 dir = ex / (scale.x < 0.0f ? -lengthX : lengthX);
			if (operation == ImGuizmo::ROTATE)
			{
				const float angle = glm::degrees(std::atan2(dir.y, dir.x));
				newRotation = rotation + std::remainder(angle - rotation, 360.0f);
			}
			else
			{
				newScale.x = glm::dot(ex, dir);
				newScale.y = glm::dot(ey, glm::vec2(-dir.y, dir.x));
			}
		}
		else
		{
			newPosition = glm::vec2(model[3]);
		}

		if (!continuing)
		{
			s_gizmo2DDrag.active = true;
			s_gizmo2DDrag.anchorStart = cur;
			s_gizmo2DDrag.starts.clear();
			for (const Entity& e : targets.entities)
			{
				if (e == anchor)
					continue;
				if (auto* t = e.tryGetComponent<Transform2D>())
					s_gizmo2DDrag.starts.push_back({ e, t->position, t->rotation, t->scale });
			}
		}
		s_gizmo2DDrag.current = { anchor, newPosition, newRotation, newScale };

		const Transform2DState& a0 = s_gizmo2DDrag.anchorStart;
		std::vector<Transform2DState> results;
		results.reserve(s_gizmo2DDrag.starts.size());
		for (const auto& s : s_gizmo2DDrag.starts)
		{
			Transform2DState r = s;
			if (operation == ImGuizmo::ROTATE)
			{
				// 和 Transform2D 的旋转同一个方向约定（x 轴 (1, 0) 转到 (cos, sin)）
				const float delta = newRotation - a0.rotation;
				const float c = std::cos(glm::radians(delta));
				const float sn = std::sin(glm::radians(delta));
				const glm::vec2 o = s.position - a0.position;
				r.position = a0.position + glm::vec2(c * o.x - sn * o.y, sn * o.x + c * o.y);
				r.rotation = s.rotation + delta;
			}
			else if (operation == ImGuizmo::SCALE)
			{
				for (int k = 0; k < 2; ++k)
				{
					if (std::abs(a0.scale[k]) > 1e-6f)
						r.scale[k] = s.scale[k] * (newScale[k] / a0.scale[k]);
				}
			}
			else
				r.position = s.position + (newPosition - a0.position);
			results.push_back(r);
		}

		world->SubmitCommand([anchorState = s_gizmo2DDrag.current, results = std::move(results)](World& w) mutable
			{
				auto apply = [&w](const Transform2DState& s)
					{
						if (!w.IsValidWorldEntity(s.entity))
							return;
						if (auto* t = s.entity.tryGetComponent<Transform2D>())
						{
							t->position = s.position;
							t->rotation = s.rotation;
							t->scale = s.scale;
						}
					};
				apply(anchorState);
				for (const auto& r : results)
					apply(r);
			});
	}

	// ── 3D 手柄 ──
	// 和 2D 一样：拖动开始时记下每个实体的值，之后按 anchor 相对开始时的变化从各自的开始值算新值：
	//   平移：加同样的世界位移；旋转：绕 anchor 的位置转同样的世界旋转；缩放：各自的缩放乘同样的（anchor 局部轴上的）比例。
	// 变化量直接从 anchor 前后两个矩阵算（列向量），不走四元数分解
	struct TransformState
	{
		Entity entity;
		glm::vec3 position{ 0.0f };
		glm::quat rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 scale{ 1.0f };
	};

	struct Gizmo3DDrag
	{
		bool active = false;
		Entity anchor;
		glm::mat4 startMatrix{ 1.0f };			// anchor 拖动开始时的矩阵
		glm::mat4 current{ 1.0f };				// 拖动中 anchor 的矩阵（手柄用它，不等场景线程写回）
		std::vector<TransformState> starts;		// 其它实体拖动开始时的值
		std::vector<Entity> entities;			// 这次拖动改到的全部实体（含 anchor）
	};
	Gizmo3DDrag s_gizmo3DDrag;

	// 拖动结束：DDGI 体积把缩放折算成探针数、中心吸附到网格（原来只对单个选中做，现在对每个被拖动的体积做）
	void FinishGizmo3DDrag()
	{
		if (!s_gizmo3DDrag.active)
			return;
		for (const Entity& e : s_gizmo3DDrag.entities)
		{
			if (DDGIEditor::IsVolume(e))
				DDGIEditor::FinalizeVolumeTransform(e);
			else if (auto* light = e.tryGetComponent<RenderLight>(); light && light->type == LightType::Area)
				FinalizeAreaLightTransform(e);
		}
		s_gizmo3DDrag = Gizmo3DDrag{};
	}

	// 去掉缩放的旋转部分（列归一化；和 Transform::SetMatrix 的 decompose 一样不支持负缩放的镜像）
	glm::mat3 RotationPart(const glm::mat4& m)
	{
		glm::mat3 r(m);
		for (int i = 0; i < 3; ++i)
		{
			const float len = glm::length(r[i]);
			if (len > 1e-8f)
				r[i] /= len;
		}
		return r;
	}

	// 改了 Transform 的物理实体要同步到刚体并唤醒（场景线程上调用）
	void SyncPhysicsTransform(Entity entity)
	{
		auto* physics = entity.tryGetComponent<Physics>();
		auto* runtime = entity.tryGetComponent<PhysicsRuntime>();
		if (!physics || !runtime)
			return;
		physics->forceSyncTransform = true;
		if (runtime->body && !runtime->body->isActive())
			runtime->body->activate(true);
		if (physics->isCharacter && runtime->character && runtime->ghostObject && !runtime->ghostObject->isActive())
			runtime->ghostObject->activate(true);
	}

	void Draw3DGizmo(EditorApp* app, const GizmoTargets& targets, const glm::mat4& view, const glm::mat4& projection,
		ImGuizmo::OPERATION operation, ImGuizmo::MODE mode, const float* snap)
	{
		World* world = app ? app->GetWorld() : nullptr;
		const Entity anchor = targets.anchor;
		auto* transform = anchor ? anchor.tryGetComponent<Transform>() : nullptr;
		if (!world || !transform)
		{
			FinishGizmo3DDrag();
			return;
		}

		const bool continuing = s_gizmo3DDrag.active && s_gizmo3DDrag.anchor == anchor;
		// 用现算的世界矩阵，不等 TransformSystem 缓存刷新（属性面板 / 改父后同一帧也准确）
		glm::mat4 matrix = continuing ? s_gizmo3DDrag.current : world->GetWorldMatrixNow(anchor);
		const glm::mat4 before = matrix;

		glm::mat4 projOG = projection;
		projOG[1][1] *= -1;
		glm::mat4 deltaMatrix(1.0f);

		ImGuizmo::SetOrthographic(false);
		ImGuizmo::Manipulate(
			(float*)glm::value_ptr(view),
			(float*)glm::value_ptr(projOG),
			operation,
			mode,
			(float*)glm::value_ptr(matrix),
			(float*)glm::value_ptr(deltaMatrix),
			snap
		);

		if (!ImGuizmo::IsUsing())
		{
			FinishGizmo3DDrag();
			return;
		}

		if (!continuing)
		{
			FinishGizmo3DDrag();
			s_gizmo3DDrag.active = true;
			s_gizmo3DDrag.anchor = anchor;
			s_gizmo3DDrag.startMatrix = before;
			s_gizmo3DDrag.entities = targets.entities;
			for (const Entity& e : targets.entities)
			{
				if (e == anchor)
					continue;
				if (auto* t = e.tryGetComponent<Transform>())
				{
					glm::vec3 scl, pos, skew;
					glm::quat rot;
					glm::vec4 persp;
					if (glm::decompose(world->GetWorldMatrixNow(e), scl, rot, pos, skew, persp))
						s_gizmo3DDrag.starts.push_back({ e, pos, rot, scl });
					else
						s_gizmo3DDrag.starts.push_back({ e, t->position, t->rotation, t->scale });
				}
			}
		}
		s_gizmo3DDrag.current = matrix;

		std::vector<TransformState> results;
		if (!s_gizmo3DDrag.starts.empty())
		{
			const glm::mat4& m0 = s_gizmo3DDrag.startMatrix;
			const glm::vec3 p0(m0[3]);
			const glm::vec3 pN(matrix[3]);
			glm::mat3 dR(1.0f);
			glm::quat dq(1.0f, 0.0f, 0.0f, 0.0f);
			glm::vec3 ratio(1.0f);
			if (operation == ImGuizmo::ROTATE)
			{
				dR = RotationPart(matrix) * glm::transpose(RotationPart(m0));
				dq = glm::normalize(glm::quat_cast(dR));
			}
			else if (operation == ImGuizmo::SCALE)
			{
				for (int k = 0; k < 3; ++k)
				{
					const float len0 = glm::length(glm::vec3(m0[k]));
					if (len0 > 1e-6f)
						ratio[k] = glm::length(glm::vec3(matrix[k])) / len0;
				}
			}

			results.reserve(s_gizmo3DDrag.starts.size());
			for (const auto& s : s_gizmo3DDrag.starts)
			{
				TransformState r = s;
				if (operation == ImGuizmo::ROTATE)
				{
					r.position = p0 + dR * (s.position - p0);
					r.rotation = glm::normalize(dq * s.rotation);
				}
				else if (operation == ImGuizmo::SCALE)
					r.scale = s.scale * ratio;
				else
					r.position = s.position + (pN - p0);
				results.push_back(r);
			}
		}

		world->SubmitCommand([anchor, anchorWorld = matrix, results = std::move(results)](World& w) mutable
			{
				// 每个被动到的实体先算出目标世界矩阵，再按层级深度升序写回本地：
				// 父节点先写，子节点用“父的新世界矩阵”反算本地，父子同时被选中时子节点不会被多移一次。
				struct Pending
				{
					Entity entity;
					glm::mat4 world{ 1.0f };
				};
				std::vector<Pending> pending;
				pending.reserve(results.size() + 1);
				if (w.IsValidWorldEntity(anchor) && anchor.hasComponent<Transform>())
					pending.push_back({ anchor, anchorWorld });
				for (const auto& r : results)
				{
					if (!w.IsValidWorldEntity(r.entity) || !r.entity.hasComponent<Transform>())
						continue;
					const glm::mat4 worldMatrix = glm::translate(glm::mat4(1.0f), r.position)
						* glm::toMat4(r.rotation)
						* glm::scale(glm::mat4(1.0f), r.scale);
					pending.push_back({ r.entity, worldMatrix });
				}
				if (pending.empty())
					return;

				const auto hierarchyDepth = [&w](const Entity& entity) -> int
				{
					int depth = 0;
					Entity current = entity;
					for (int i = 0; i < 256; ++i)
					{
						auto* parentComp = current.tryGetComponent<Parent>();
						if (!parentComp || !parentComp->parent || !w.IsValidWorldEntity(parentComp->parent))
							break;
						current = parentComp->parent;
						++depth;
					}
					return depth;
				};
				std::stable_sort(pending.begin(), pending.end(), [&](const Pending& a, const Pending& b)
					{
						return hierarchyDepth(a.entity) < hierarchyDepth(b.entity);
					});

				std::vector<glm::mat4> newWorlds(MAX_ENTITIES, glm::mat4(1.0f));
				std::vector<uint8_t> hasNewWorld(MAX_ENTITIES, 0);
				for (const Pending& p : pending)
				{
					if (!w.IsValidWorldEntity(p.entity) || !p.entity.hasComponent<Transform>())
						continue;
					glm::mat4 parentWorld(1.0f);
					if (auto* parentComp = p.entity.tryGetComponent<Parent>(); parentComp && parentComp->parent && w.IsValidWorldEntity(parentComp->parent))
					{
						const Entity parent = parentComp->parent;
						if (parent.getId() < hasNewWorld.size() && hasNewWorld[parent.getId()])
							parentWorld = newWorlds[parent.getId()];
						else
							parentWorld = w.GetWorldMatrixNow(parent);
					}
					auto* t = p.entity.tryGetComponent<Transform>();
					t->SetMatrix(glm::inverse(parentWorld) * p.world);
					// 记录实际写回后的世界矩阵：父节点非均匀缩放 + 子节点旋转时本地 TRS 表达不出剪切，
					// 以实际结果为准，保证后面跟着写的后代跟父节点走
					const glm::mat4 actualWorld = parentWorld * t->GetMatrix();
					if (p.entity.getId() < newWorlds.size())
					{
						newWorlds[p.entity.getId()] = actualWorld;
						hasNewWorld[p.entity.getId()] = 1;
					}
				}

				// 被拖实体及其后代里的物理体都要唤醒并同步世界位姿
				for (const Entity& e : w.getAllEntity())
				{
					if (!e.hasComponent<Physics>())
						continue;
					bool affected = false;
					for (const Pending& p : pending)
					{
						if (e == p.entity || w.IsDescendant(p.entity, e))
						{
							affected = true;
							break;
						}
					}
					if (affected)
						SyncPhysicsTransform(e);
				}
			});
	}

	// ---------------- 选中物体的包围盒（2D 矩形 / 3D OBB） ----------------
	// 青色：和选中描边、图标选中圈（橙色）区分开
	constexpr ImU32 kBoundsColor = IM_COL32(70, 200, 255, 255);
	constexpr ImU32 kBoundsShadow = IM_COL32(0, 0, 0, 160);

	// 多选时最多给多少个实体画包围盒（每帧都要在场景线程算一遍）
	constexpr size_t kMaxBoundsEntities = 256;

	// ---------------- 选中的 2D 精灵 / 动图的包围盒 ----------------

	// 和 2D 手柄的相机一样异步取：场景线程算好当前帧的四个角（动图每帧尺寸 / 轴心可能变），界面用上一份结果
	struct Selection2DBoundsCache
	{
		std::mutex mutex;
		std::vector<Entity> entities;					// 这份结果是给哪些实体算的
		std::vector<RenderSystem::Bounds2D> bounds;		// 只有算得出来的（精灵 / 动图）
		VKRenderContext::Camera2DData camera;
		bool valid = false;
	};
	Selection2DBoundsCache s_selection2DBounds;
	std::future<void> s_selection2DBoundsTask;		// 上一次请求没执行完就不再提交

	// 画在 Scene View 窗口的绘制列表上（在手柄之前调用，手柄盖在上面），裁剪到视口矩形
	void DrawSelection2DBounds(EditorApp* app, const std::vector<Entity>& selection, const ImVec2& viewportPos, const ImVec2& viewportSize)
	{
		World* world = app ? app->GetWorld() : nullptr;
		if (!world || selection.empty() || viewportSize.x <= 0.0f || viewportSize.y <= 0.0f)
			return;
		const std::vector<Entity> entities(selection.begin(), selection.begin() + std::min(selection.size(), kMaxBoundsEntities));

		using namespace std::chrono_literals;
		if (!s_selection2DBoundsTask.valid() || s_selection2DBoundsTask.wait_for(0s) == std::future_status::ready)
		{
			s_selection2DBoundsTask = world->SubmitCommand([entities](World& w)
				{
					std::vector<RenderSystem::Bounds2D> bounds;
					for (const Entity& e : entities)
					{
						RenderSystem::Bounds2D b;
						if (RenderSystem::Get2DBounds(w, e, b))
							bounds.push_back(b);
					}
					const auto camera = RenderSystem::GetActiveCamera2D(w);
					std::lock_guard lock(s_selection2DBounds.mutex);
					s_selection2DBounds.entities = entities;
					s_selection2DBounds.bounds = std::move(bounds);
					s_selection2DBounds.camera = camera;
					s_selection2DBounds.valid = true;
				});
		}

		std::vector<RenderSystem::Bounds2D> bounds;
		VKRenderContext::Camera2DData camera;
		{
			std::lock_guard lock(s_selection2DBounds.mutex);
			// 刚改了选中时缓存还是上一份选中的，不画，等下一帧
			if (!s_selection2DBounds.valid || s_selection2DBounds.entities != entities)
				return;
			bounds = s_selection2DBounds.bounds;
			camera = s_selection2DBounds.camera;
		}
		if (bounds.empty())
			return;

		// 2D 世界 -> 渲染目标像素 -> 视口屏幕坐标（与 Pick2DAtMouse 的换算互逆）
		const auto view = Viewport2DView(camera, app, viewportSize);
		const glm::vec2 target = glm::max(view.targetSize, glm::vec2(1.0f));
		auto toScreen = [&](const glm::vec2& p)
			{
				const glm::vec2 pixel = view.WorldToScreen(p);
				return ImVec2(viewportPos.x + pixel.x / target.x * viewportSize.x,
					viewportPos.y + pixel.y / target.y * viewportSize.y);
			};

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->PushClipRect(viewportPos, ImVec2(viewportPos.x + viewportSize.x, viewportPos.y + viewportSize.y), true);
		for (const auto& b : bounds)
		{
			ImVec2 pts[4];
			for (int i = 0; i < 4; ++i)
				pts[i] = toScreen(b.corners[i]);
			const ImVec2 pivot = toScreen(b.pivot);
			// 先画一圈深色描边再画亮色线，浅色 / 深色背景上都看得清
			drawList->AddPolyline(pts, 4, kBoundsShadow, ImDrawFlags_Closed, 3.0f);
			drawList->AddPolyline(pts, 4, kBoundsColor, ImDrawFlags_Closed, 1.5f);
			for (const ImVec2& p : pts)
				drawList->AddRectFilled(ImVec2(p.x - 2.5f, p.y - 2.5f), ImVec2(p.x + 2.5f, p.y + 2.5f), kBoundsColor);
			drawList->AddCircle(pivot, 4.0f, IM_COL32(255, 255, 255, 230), 12, 1.5f);
		}
		drawList->PopClipRect();
	}

	// 3D：选中的静态模型（RenderStaticModel）画 OBB 线框——整个模型的局部 AABB（所有网格合并）乘上渲染用的矩阵，
	// 跟着物体旋转 / 缩放。和 2D 一样在场景线程算角点、界面用上一份结果；只画线不做深度测试（被挡住也看得见）
	struct Selection3DBoundsCache
	{
		std::mutex mutex;
		std::vector<Entity> entities;							// 这份结果是给哪些实体算的
		std::vector<std::array<glm::vec3, 8>> boxes;			// 只有静态模型的；下标的第 0 / 1 / 2 位分别选 x / y / z 的 min / max
		bool valid = false;
	};
	Selection3DBoundsCache s_selection3DBounds;
	std::future<void> s_selection3DBoundsTask;		// 上一次请求没执行完就不再提交

	// 场景线程上调用
	bool Get3DModelBounds(World& world, Entity entity, std::array<glm::vec3, 8>& out)
	{
		if (!entity || !world.IsValidWorldEntity(entity))
			return false;
		const auto* transform = entity.tryGetComponent<Transform>();
		const auto* renderModel = entity.tryGetComponent<RenderStaticModel>();
		if (!transform || !renderModel || !renderModel->model)
			return false;

		const auto aabb = renderModel->model->GetAABB();
		if (!aabb.isValid())
			return false;

		// 和 RenderSystem::ProcessStaticModel 用同一个矩阵
		const glm::mat4 model = world.GetWorldMatrixNow(entity) * renderModel->trans;
		for (int i = 0; i < 8; ++i)
		{
			const glm::vec3 local((i & 1) ? aabb.max.x : aabb.min.x, (i & 2) ? aabb.max.y : aabb.min.y, (i & 4) ? aabb.max.z : aabb.min.z);
			out[i] = glm::vec3(model * glm::vec4(local, 1.0f));
		}
		return true;
	}

	// viewProjGL：投影已翻回 GL 约定（projection[1][1] *= -1，同视口图标 / DDGIEditor）
	void DrawSelection3DBounds(EditorApp* app, const std::vector<Entity>& selection, const glm::mat4& viewProjGL, const ImVec2& viewportPos, const ImVec2& viewportSize)
	{
		World* world = app ? app->GetWorld() : nullptr;
		if (!world || selection.empty() || viewportSize.x <= 0.0f || viewportSize.y <= 0.0f)
			return;
		const std::vector<Entity> entities(selection.begin(), selection.begin() + std::min(selection.size(), kMaxBoundsEntities));

		using namespace std::chrono_literals;
		if (!s_selection3DBoundsTask.valid() || s_selection3DBoundsTask.wait_for(0s) == std::future_status::ready)
		{
			s_selection3DBoundsTask = world->SubmitCommand([entities](World& w)
				{
					std::vector<std::array<glm::vec3, 8>> boxes;
					for (const Entity& e : entities)
					{
						std::array<glm::vec3, 8> corners{};
						if (Get3DModelBounds(w, e, corners))
							boxes.push_back(corners);
					}
					std::lock_guard lock(s_selection3DBounds.mutex);
					s_selection3DBounds.entities = entities;
					s_selection3DBounds.boxes = std::move(boxes);
					s_selection3DBounds.valid = true;
				});
		}

		std::vector<std::array<glm::vec3, 8>> boxes;
		{
			std::lock_guard lock(s_selection3DBounds.mutex);
			// 刚改了选中时缓存还是上一份选中的，不画，等下一帧
			if (!s_selection3DBounds.valid || s_selection3DBounds.entities != entities)
				return;
			boxes = s_selection3DBounds.boxes;
		}
		if (boxes.empty())
			return;

		auto toScreen = [&](const glm::vec4& clip)
			{
				const glm::vec3 ndc = glm::vec3(clip) / clip.w;
				return ImVec2(viewportPos.x + (ndc.x * 0.5f + 0.5f) * viewportSize.x, viewportPos.y + (0.5f - ndc.y * 0.5f) * viewportSize.y);
			};

		// 12 条棱：两个角点的下标只差一位。一端在相机后面时先在裁剪空间截到 w = eps 再投影（同 DDGIEditor 的 Projector::Line）
		std::vector<std::pair<ImVec2, ImVec2>> lines;
		lines.reserve(boxes.size() * 12);
		constexpr float eps = 1e-3f;
		for (const auto& corners : boxes)
		{
			std::array<glm::vec4, 8> clip;
			for (int i = 0; i < 8; ++i)
				clip[i] = viewProjGL * glm::vec4(corners[i], 1.0f);
			for (int i = 0; i < 8; ++i)
			{
				for (int bit = 1; bit < 8; bit <<= 1)
				{
					if (i & bit)
						continue;
					glm::vec4 a = clip[i];
					glm::vec4 b = clip[i | bit];
					if (a.w <= eps && b.w <= eps)
						continue;
					if (a.w <= eps)
						a = glm::mix(a, b, (eps - a.w) / (b.w - a.w));
					else if (b.w <= eps)
						b = glm::mix(b, a, (eps - b.w) / (a.w - b.w));
					lines.push_back({ toScreen(a), toScreen(b) });
				}
			}
		}
		if (lines.empty())
			return;

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->PushClipRect(viewportPos, ImVec2(viewportPos.x + viewportSize.x, viewportPos.y + viewportSize.y), true);
		// 先画一圈深色再画亮色线，浅色 / 深色背景上都看得清
		for (const auto& line : lines)
			drawList->AddLine(line.first, line.second, kBoundsShadow, 3.0f);
		for (const auto& line : lines)
			drawList->AddLine(line.first, line.second, kBoundsColor, 1.5f);
		drawList->PopClipRect();
	}

	// ---------------- 3D 拾取：实体 ID 缓冲（异步） ----------------
	// 点击时把请求交给渲染器（EditorViewportChannel），下一次场景渲染时读回鼠标附近的实体 ID，
	// 过 2 ~ 3 帧拿到结果再改选中。等待期间再点一次，新请求直接覆盖旧的；晚到的旧结果对不上 id，丢掉
	// 「添加物体」菜单的落点：对视口中心做一次 3D 拾取（带世界坐标），放在中心处的网格表面上；
	// 没命中（天空）、3D 层关掉、超时时放在相机前方 15 米。和点选 / 拖放共用一个通道，同一时间只有一个请求在途
	struct PendingAddPlacement
	{
		bool submitted = false;		// 请求已提交、在等结果
		uint64_t requestId = 0;
		std::chrono::steady_clock::time_point submitTime;
	};
	PendingAddPlacement s_addPlacement;

	struct Pending3DPick
	{
		bool active = false;
		uint64_t requestId = 0;
		std::chrono::steady_clock::time_point submitTime;
		uint64_t selectionVersion = 0;		// 提交时的选中版本：等待期间选中被别处改了（层级面板等），结果就不再应用
		SelectMode mode = SelectMode::Replace;	// 结果怎么并进选中（按下时的 Ctrl / Shift）
		bool isBox = false;
		std::vector<Entity> extra;			// 框选：同步得到的图标 / 2D 实体，和 3D 结果一起应用
	};
	Pending3DPick s_pending3DPick;
	uint64_t s_nextPickRequestId = 1;
	// 渲染器正常每帧出图，几十毫秒内就有结果；超过这个时间按「没点中」处理
	constexpr auto kPickTimeout = std::chrono::milliseconds(500);
	// 点选时读鼠标周围 (2r+1)² 的像素，鼠标下没有物体时取最近的那个，细小物体也点得中
	constexpr int kPickRadius = 2;

	std::shared_ptr<EditorViewportChannel> GetViewportChannel(EditorApp* app)
	{
		auto* renderer3D = app ? app->Runtime().GetRenderer3D() : nullptr;
		auto renderer = renderer3D ? renderer3D->GetVulkanRenderer() : nullptr;
		return renderer ? renderer->GetEditorViewportChannel() : nullptr;
	}

	// 鼠标 -> 渲染目标像素（渲染目标和视口尺寸可能不一致，和 Pick2DAtMouse 一样按渲染目标尺寸换算）
	bool MouseToTargetPixel(EditorApp* app, const ImVec2& mouse, const ImVec2& viewportPos, const ImVec2& viewportSize,
		glm::ivec2& pixel, glm::uvec2& targetSize)
	{
		if (!app || viewportSize.x <= 0.0f || viewportSize.y <= 0.0f)
			return false;
		targetSize = glm::uvec2(app->GetRenderTargetWidth(), app->GetRenderTargetHeight());
		if (targetSize.x == 0 || targetSize.y == 0)
			return false;
		const glm::vec2 uv((mouse.x - viewportPos.x) / viewportSize.x, (mouse.y - viewportPos.y) / viewportSize.y);
		if (uv.x < 0.0f || uv.y < 0.0f || uv.x >= 1.0f || uv.y >= 1.0f)
			return false;
		pixel = glm::clamp(glm::ivec2(glm::floor(uv * glm::vec2(targetSize))), glm::ivec2(0), glm::ivec2(targetSize) - glm::ivec2(1));
		return true;
	}

	// 提交拾取请求（点选 / 框选共用）：撤掉之前在等的点选和「添加物体」落点请求
	void SubmitPickRequest(const std::shared_ptr<EditorViewportChannel>& channel, EditorPickRequest request, SelectMode mode, std::vector<Entity> extra)
	{
		if (s_pending3DPick.active)
			channel->CancelPick(s_pending3DPick.requestId);
		// 点选优先：「添加物体」的落点请求还在等就撤掉，点选结果出来后它会重新提交
		if (s_addPlacement.submitted)
		{
			channel->CancelPick(s_addPlacement.requestId);
			s_addPlacement.submitted = false;
		}

		request.id = s_nextPickRequestId++;
		channel->SubmitPick(request);

		s_pending3DPick.active = true;
		s_pending3DPick.requestId = request.id;
		s_pending3DPick.submitTime = std::chrono::steady_clock::now();
		s_pending3DPick.selectionVersion = s_selectionVersion;
		s_pending3DPick.mode = mode;
		s_pending3DPick.isBox = request.isBox;
		s_pending3DPick.extra = std::move(extra);
	}

	// 提交点选请求。返回 false：渲染器不可用 / 鼠标不在视口里，调用方按「没点中」处理
	bool Submit3DPick(EditorApp* app, const ImVec2& mouse, const ImVec2& viewportPos, const ImVec2& viewportSize, SelectMode mode)
	{
		auto channel = GetViewportChannel(app);
		glm::ivec2 pixel;
		glm::uvec2 targetSize;
		if (!channel || !MouseToTargetPixel(app, mouse, viewportPos, viewportSize, pixel, targetSize))
			return false;

		EditorPickRequest request;
		request.targetSize = targetSize;
		request.focus = pixel;
		request.rectMin = pixel - glm::ivec2(kPickRadius);
		request.rectMax = pixel + glm::ivec2(kPickRadius);
		request.isBox = false;
		SubmitPickRequest(channel, request, mode, {});
		return true;
	}

	// 提交框选请求（屏幕矩形 [a, b]，任意两个对角）。extra：图标 / 2D 层同步框到的实体。
	// 返回 false：渲染器不可用 / 矩形整个在视口外，调用方直接用 extra
	bool Submit3DBoxPick(EditorApp* app, const ImVec2& a, const ImVec2& b, const ImVec2& viewportPos, const ImVec2& viewportSize,
		SelectMode mode, std::vector<Entity> extra)
	{
		auto channel = GetViewportChannel(app);
		const glm::uvec2 targetSize(app ? app->GetRenderTargetWidth() : 0u, app ? app->GetRenderTargetHeight() : 0u);
		if (!channel || targetSize.x == 0 || targetSize.y == 0 || viewportSize.x <= 0.0f || viewportSize.y <= 0.0f)
			return false;

		auto toPixel = [&](const ImVec2& p)
			{
				const glm::vec2 uv((p.x - viewportPos.x) / viewportSize.x, (p.y - viewportPos.y) / viewportSize.y);
				return glm::ivec2(glm::floor(uv * glm::vec2(targetSize)));
			};
		const glm::ivec2 pa = toPixel(a);
		const glm::ivec2 pb = toPixel(b);
		const glm::ivec2 lo = glm::max(glm::min(pa, pb), glm::ivec2(0));
		const glm::ivec2 hi = glm::min(glm::max(pa, pb), glm::ivec2(targetSize) - glm::ivec2(1));
		if (lo.x > hi.x || lo.y > hi.y)
			return false;

		EditorPickRequest request;
		request.targetSize = targetSize;
		request.rectMin = lo;
		request.rectMax = hi;
		request.focus = (lo + hi) / 2;
		request.isBox = true;
		SubmitPickRequest(channel, request, mode, std::move(extra));
		return true;
	}

	// 不再等正在进行的请求（选中被别的途径改了、点到了 2D 物体等）
	void Cancel3DPick(EditorApp* app)
	{
		if (!s_pending3DPick.active)
			return;
		if (auto channel = GetViewportChannel(app))
			channel->CancelPick(s_pending3DPick.requestId);
		s_pending3DPick.active = false;
	}

	// 每帧调一次。有结论（拿到结果或超时）时返回 true，picked 为拾取到的实体：
	// 点选最多一个（没点中为空），框选是矩形里的全部（按实体 id 升序）
	bool Poll3DPick(EditorApp* app, std::vector<Entity>& picked)
	{
		picked.clear();
		if (!s_pending3DPick.active)
			return false;
		auto channel = GetViewportChannel(app);
		World* world = app ? app->GetWorld() : nullptr;
		if (!channel || !world)
		{
			s_pending3DPick.active = false;
			return true;
		}

		if (auto result = channel->PollPick(s_pending3DPick.requestId))
		{
			s_pending3DPick.active = false;
			if (!result->valid)
				return true;
			auto add = [&](uint32_t id)
				{
					if (id == UINT32_MAX)
						return;
					const Entity entity(world, static_cast<EntityID>(id));
					if (world->IsValidWorldEntity(entity))
						picked.push_back(entity);
				};
			if (s_pending3DPick.isBox)
			{
				for (uint32_t id : result->entities)
					add(id);
			}
			else
				add(result->focusEntity);
			return true;
		}

		if (std::chrono::steady_clock::now() - s_pending3DPick.submitTime > kPickTimeout)
		{
			channel->CancelPick(s_pending3DPick.requestId);
			s_pending3DPick.active = false;
			return true;
		}
		return false;
	}

	// 多选删除的确认框：每帧在所有窗口之外调用一次（DrawSceneView 末尾），打开和绘制在同一个 ID 栈里
	void DrawMultiDeleteConfirm(EditorApp* app)
	{
		World* world = app ? app->GetWorld() : nullptr;
		if (s_multiDelete.requested)
		{
			s_multiDelete.requested = false;
			if (world && !s_multiDelete.entities.empty())
				ImGui::OpenPopup(kMultiDeletePopup);
		}

		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		if (!ImGui::BeginPopupModal(kMultiDeletePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
			return;

		// 打开期间实体可能被别处销毁（脚本、切场景等）：只算还在的
		std::vector<Entity> alive;
		if (world)
		{
			for (const Entity& e : s_multiDelete.entities)
			{
				if (e && world->IsValidWorldEntity(e))
					alive.push_back(e);
			}
		}

		ImGui::Text("确定删除选中的 %d 个实体？", static_cast<int>(alive.size()));
		ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.35f, 1.0f), "编辑器没有撤销，删除后无法恢复。");
		ImGui::TextDisabled("有子节点的实体会连同整棵子树一起删除。");
		ImGui::Separator();
		const size_t listed = std::min(alive.size(), kMultiDeleteListMax);
		for (size_t i = 0; i < listed; ++i)
		{
			const Entity& e = alive[i];
			if (const auto* tag = e.tryGetComponent<TagEditorName>(); tag && !tag->name.empty())
				ImGui::BulletText("%s", tag->name.c_str());
			else
				ImGui::BulletText("Unnamed_Entity_%d", static_cast<int>(e.getId()));
		}
		if (alive.size() > listed)
			ImGui::TextDisabled("……还有 %d 个", static_cast<int>(alive.size() - listed));
		ImGui::Spacing();

		bool close = false;
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.20f, 0.18f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.27f, 0.24f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.15f, 0.13f, 1.0f));
		const bool confirm = ImGui::Button("删除", ImVec2(120.0f, 0.0f));
		ImGui::PopStyleColor(3);
		ImGui::SameLine();
		// 默认焦点放在「取消」上：误按回车 / 空格不会删
		if (ImGui::IsWindowAppearing())
			ImGui::SetKeyboardFocusHere();
		if (ImGui::Button("取消", ImVec2(120.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
			close = true;

		if (confirm && world && !alive.empty())
		{
			// 父子都选中时删父节点可能已经连带删掉子节点，逐个再检查一次
			world->SubmitCommand([entities = alive](World& w)
				{
					for (const Entity& e : entities)
					{
						if (w.IsValidWorldEntity(e))
							w.DestroyEntitySubtree(e);
					}
				});
			Cancel3DPick(app);
			s_pickedBy2D = Entity();
			SetSelectionList({});
			close = true;
		}
		else if (confirm)
			close = true;

		if (close)
		{
			s_multiDelete.entities.clear();
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	// ---------------- 视口点选 / 框选 ----------------
	// 左键在视口里按下（没点在手柄上、没被 DDGI 探针编辑用掉）后：松手时移动不到 kBoxSelectThreshold 像素按点选处理，
	// 否则按框选处理。点选和以前一样按 图标 → 2D → 3D（异步）的顺序；框选三层一起：
	//   图标看中心点在不在框里，2D 看精灵 / 动图的矩形和框有没有重叠，3D 看实体 ID 缓冲里框内出现过的网格（异步）
	struct BoxSelectState
	{
		bool armed = false;			// 左键按下了，在等松手
		bool dragging = false;		// 已经拖过阈值，按框选处理
		ImVec2 start{ 0.0f, 0.0f };
		SelectMode mode = SelectMode::Replace;
	};
	BoxSelectState s_boxSelect;
	constexpr float kBoxSelectThreshold = 4.0f;

	// 上一帧视口的屏幕矩形：鼠标在里面时 Scene View 窗口不响应左键拖动移动窗口（框选要用左键拖动）
	struct LastViewportRect
	{
		bool valid = false;
		ImVec2 min{ 0.0f, 0.0f };
		ImVec2 max{ 0.0f, 0.0f };
	};
	LastViewportRect s_lastViewportRect;

	void ClickSelect(EditorApp* app, const ImVec2& mouse, const ImVec2& viewportPos, const ImVec2& viewportSize, SelectMode mode)
	{
		const auto visibility = app->GetLayerVisibility();
		bool pickedBy2D = false;
		// 图标只在 3D 层打开时画（ViewportIcons::Draw），没画时 Pick 什么都点不中
		Entity picked = ViewportIcons::Pick(app, mouse);
		if (!picked && visibility.layer2D)
		{
			picked = Pick2DAtMouse(app, mouse, viewportPos, viewportSize);
			pickedBy2D = static_cast<bool>(picked);
		}
		if (mode == SelectMode::Replace)
			s_pickedBy2D = pickedBy2D ? picked : Entity();
		if (picked)
		{
			Cancel3DPick(app);
			ApplySelection({ picked }, mode);
		}
		// 3D：读实体 ID 缓冲，异步。结果到了（几帧后）在 DrawSceneView 开头的 Poll3DPick 里改选中
		else if (!visibility.layer3D || !Submit3DPick(app, mouse, viewportPos, viewportSize, mode))
		{
			Cancel3DPick(app);
			if (mode == SelectMode::Replace)
				ApplySelection({}, SelectMode::Replace);		// 点在空白处：取消选中（Ctrl / Shift 时保持不变）
		}
	}

	// 框选里的 2D 实体：在场景线程上把每个精灵 / 动图的矩形映射到视口屏幕坐标再和框比（2D 相机旋转 / 缩放都不影响）
	std::vector<Entity> Pick2DRectAtScreen(EditorApp* app, const ImVec2& a, const ImVec2& b, const ImVec2& viewportPos, const ImVec2& viewportSize)
	{
		World* world = app ? app->GetWorld() : nullptr;
		if (!world || viewportSize.x <= 0.0f || viewportSize.y <= 0.0f)
			return {};
		const glm::vec2 lo(std::min(a.x, b.x), std::min(a.y, b.y));
		const glm::vec2 hi(std::max(a.x, b.x), std::max(a.y, b.y));
		std::vector<Entity> result;
		world->SubmitCommand([&](World& w)
			{
				const auto view = Viewport2DView(RenderSystem::GetActiveCamera2D(w), app, viewportSize);
				const glm::vec2 target = glm::max(view.targetSize, glm::vec2(1.0f));
				const auto toViewport = [&](const glm::vec2& p)
					{
						const glm::vec2 pixel = view.WorldToScreen(p);
						return glm::vec2(viewportPos.x + pixel.x / target.x * viewportSize.x, viewportPos.y + pixel.y / target.y * viewportSize.y);
					};
				result = RenderSystem::Pick2DRect(w, toViewport, lo, hi);
			}).get();
		return result;
	}

	void BoxSelect(EditorApp* app, const ImVec2& a, const ImVec2& b, const ImVec2& viewportPos, const ImVec2& viewportSize, SelectMode mode)
	{
		const auto visibility = app->GetLayerVisibility();
		std::vector<Entity> extra;
		if (visibility.layer3D)
			extra = ViewportIcons::PickRect(app, a, b);
		if (visibility.layer2D)
		{
			auto picked2D = Pick2DRectAtScreen(app, a, b, viewportPos, viewportSize);
			extra.insert(extra.end(), picked2D.begin(), picked2D.end());
		}
		if (mode == SelectMode::Replace)
			s_pickedBy2D = Entity();
		// 3D 结果几帧后才到，到了和 extra 一起应用；3D 层关掉 / 渲染器不可用时直接用 extra
		if (!visibility.layer3D || !Submit3DBoxPick(app, a, b, viewportPos, viewportSize, mode, extra))
		{
			Cancel3DPick(app);
			ApplySelection(extra, mode);
		}
	}

	// 每帧在 Scene View 里调一次（视口图标 Draw 之后：点选图标要用本帧的屏幕矩形）。按下后鼠标移出视口也照常跟踪
	void UpdateBoxSelect(EditorApp* app, const ImVec2& viewportPos, const ImVec2& viewportSize)
	{
		if (!s_boxSelect.armed)
			return;
		if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGuizmo::IsUsing())
		{
			s_boxSelect.armed = false;
			return;
		}

		const ImVec2 vpMax(viewportPos.x + viewportSize.x, viewportPos.y + viewportSize.y);
		ImVec2 mouse = ImGui::GetMousePos();
		mouse.x = std::clamp(mouse.x, viewportPos.x, vpMax.x);
		mouse.y = std::clamp(mouse.y, viewportPos.y, vpMax.y);
		const float dx = mouse.x - s_boxSelect.start.x;
		const float dy = mouse.y - s_boxSelect.start.y;
		if (!s_boxSelect.dragging && dx * dx + dy * dy > kBoxSelectThreshold * kBoxSelectThreshold)
			s_boxSelect.dragging = true;

		if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			if (s_boxSelect.dragging)
			{
				const ImVec2 lo(std::min(s_boxSelect.start.x, mouse.x), std::min(s_boxSelect.start.y, mouse.y));
				const ImVec2 hi(std::max(s_boxSelect.start.x, mouse.x), std::max(s_boxSelect.start.y, mouse.y));
				ImDrawList* drawList = ImGui::GetWindowDrawList();
				drawList->PushClipRect(viewportPos, vpMax, true);
				drawList->AddRectFilled(lo, hi, IM_COL32(70, 200, 255, 40));
				drawList->AddRect(lo, hi, IM_COL32(70, 200, 255, 220), 0.0f, 0, 1.0f);
				drawList->PopClipRect();
			}
			return;
		}

		// 松手
		s_boxSelect.armed = false;
		if (s_boxSelect.dragging)
			BoxSelect(app, s_boxSelect.start, mouse, viewportPos, viewportSize, s_boxSelect.mode);
		else
			ClickSelect(app, s_boxSelect.start, viewportPos, viewportSize, s_boxSelect.mode);
	}

	// Delete 键：在当前窗口（层级面板 / 场景视口）获得焦点时调用。单选直接删除，多选弹确认框（同右键菜单）。
	// 正在输入文字（重命名等）、有弹窗或菜单打开、正在拖手柄或框选时不响应
	void HandleDeleteShortcut(EditorApp* app)
	{
		if (!app || app->Scene().GetEditorState() == EditorWorldState::Playing)
			return;
		if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
			return;
		const ImGuiIO& io = ImGui::GetIO();
		if (io.WantTextInput || ImGuizmo::IsUsing() || s_boxSelect.armed
			|| ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
			return;
		if (!ImGui::IsKeyPressed(ImGuiKey_Delete, false))
			return;

		World* world = app->GetWorld();
		SyncSelection(world);
		if (!world || s_selection.empty())
			return;
		if (s_selection.size() > 1)
		{
			RequestMultiDelete();
			return;
		}
		world->SubmitCommand([entity = s_selection.front()](World& w)
			{
				if (w.IsValidWorldEntity(entity))
					w.DestroyEntitySubtree(entity);
			});
		Cancel3DPick(app);
		s_pickedBy2D = Entity();
		SetSelectionList({});
	}

	// ---------------- 拖放：拖动过程中持续拾取 ----------------
	// 资源 / 文件拖在场景视口上方时，对鼠标位置不停地做 3D 拾取（一次只有一个请求在途），记下最近一次的结果：
	// 松手时直接用，不用等几帧；要挂到物体上的资源（脚本、UI、材质）还会把鼠标下的网格当成选中描边高亮出来。
	// 和点选共用一个通道：点选的请求还在等时不提交，免得把它挤掉
	enum class DropKind
	{
		None,
		Surface,		// 摆放物体（模型）：要鼠标下的表面位置
		Entity			// 挂到物体上（脚本、UI、材质）：要鼠标下的实体
	};

	struct DragHoverPick
	{
		bool hovering = false;			// 有资源拖在视口上方
		DropKind kind = DropKind::None;
		bool pending = false;			// 有请求在途
		uint64_t requestId = 0;
		std::chrono::steady_clock::time_point submitTime;
		// 最近一次 3D 结果
		bool hasResult = false;
		uint32_t entity = UINT32_MAX;
		bool hasSurface = false;
		glm::vec3 surface{ 0.0f };
		// 鼠标在视口图标上（图标优先于 3D，也不需要描边高亮：图标自己有悬停高亮）
		bool overIcon = false;
	};
	DragHoverPick s_dragHover;

	DropKind ClassifyDragPayload(const ImGuiPayload* payload, ProjectManager* projectManager)
	{
		if (!payload || !payload->Data || payload->DataSize <= 0)
			return DropKind::None;
		const char* data = static_cast<const char*>(payload->Data);
		if (payload->IsDataType("ASSET_GUID"))
		{
			if (!projectManager || strlen(data) == 0)
				return DropKind::None;
			auto meta = projectManager->GetDatabase()->GetAssetMetaByGuid(AssetGUID(data));
			if (!meta)
				return DropKind::None;
			switch (meta->type)
			{
			case AssetType::StaticMesh:
			case AssetType::SkinnedMesh:
			case AssetType::StaticModel:
			case AssetType::SkinnedModel:
				return DropKind::Surface;
			case AssetType::Material:
			case AssetType::Script:
			case AssetType::UiDocument:
			case AssetType::Audio:
			case AssetType::HdrEnvironment:
				return DropKind::Entity;
			default:
				return DropKind::None;
			}
		}
		if (payload->IsDataType("ASSET_FILE"))
		{
			const std::string ext = fs::path(std::string(data)).extension().string();
			return (ext == ".lua" || ext == ".ui") ? DropKind::Entity : DropKind::None;
		}
		return DropKind::None;
	}

	void EndDragHover(EditorApp* app)
	{
		if (s_dragHover.pending)
		{
			if (auto channel = GetViewportChannel(app))
				channel->CancelPick(s_dragHover.requestId);
		}
		s_dragHover = DragHoverPick{};
	}

	// 拖在视口上方的每一帧调一次：取上一个请求的结果，再按当前鼠标位置提交下一个
	void UpdateDragHover(EditorApp* app, DropKind kind, const ImVec2& mouse, const ImVec2& viewportPos, const ImVec2& viewportSize)
	{
		s_dragHover.hovering = true;
		s_dragHover.kind = kind;
		// 图标用上一帧画出来的屏幕矩形（这段在图标绘制之前），不经过场景线程，每帧调也没有开销
		s_dragHover.overIcon = static_cast<bool>(ViewportIcons::Pick(app, mouse));

		auto channel = GetViewportChannel(app);
		if (!channel || !app->GetLayerVisibility().layer3D)
		{
			if (s_dragHover.pending && channel)
				channel->CancelPick(s_dragHover.requestId);
			s_dragHover.pending = false;
			s_dragHover.hasResult = false;
			return;
		}

		if (s_dragHover.pending)
		{
			if (auto result = channel->PollPick(s_dragHover.requestId))
			{
				s_dragHover.pending = false;
				s_dragHover.hasResult = result->valid;
				s_dragHover.entity = result->valid ? result->focusEntity : UINT32_MAX;
				s_dragHover.hasSurface = result->valid && result->hasPosition;
				s_dragHover.surface = result->focusPosition;
			}
			else if (std::chrono::steady_clock::now() - s_dragHover.submitTime > kPickTimeout)
			{
				channel->CancelPick(s_dragHover.requestId);
				s_dragHover.pending = false;
			}
		}

		if (s_dragHover.pending || s_pending3DPick.active || s_addPlacement.submitted)
			return;

		glm::ivec2 pixel;
		glm::uvec2 targetSize;
		if (!MouseToTargetPixel(app, mouse, viewportPos, viewportSize, pixel, targetSize))
			return;

		EditorPickRequest request;
		request.id = s_nextPickRequestId++;
		request.targetSize = targetSize;
		request.focus = pixel;
		request.rectMin = pixel - glm::ivec2(kPickRadius);
		request.rectMax = pixel + glm::ivec2(kPickRadius);
		request.wantPosition = true;
		channel->SubmitPick(request);

		s_dragHover.pending = true;
		s_dragHover.requestId = request.id;
		s_dragHover.submitTime = std::chrono::steady_clock::now();
	}

	// 选中描边顺带高亮的拖放目标：要挂到物体上的资源拖在一个网格上方时，就是那个网格
	Entity DragHighlightEntity(EditorApp* app)
	{
		World* world = app ? app->GetWorld() : nullptr;
		if (!world || !s_dragHover.hovering || s_dragHover.kind != DropKind::Entity || s_dragHover.overIcon
			|| !s_dragHover.hasResult || s_dragHover.entity == UINT32_MAX)
			return Entity();
		const Entity entity(world, static_cast<EntityID>(s_dragHover.entity));
		return world->IsValidWorldEntity(entity) ? entity : Entity();
	}

	// 松手时的目标：和点选同样的顺序（视口图标 → 2D → 3D）。3D 用拖动过程中最近一次的拾取结果，
	// 2D 只在这里同步拾取一次（要等场景线程，不适合每帧做）
	ViewportDropTarget ResolveDropTarget(EditorApp* app, const ImVec2& mouse, const ImVec2& viewportPos, const ImVec2& viewportSize)
	{
		ViewportDropTarget target;
		World* world = app ? app->GetWorld() : nullptr;
		if (!world)
			return target;

		glm::mat4 view(1.f), projection(1.f);
		glm::vec3 cameraPosition(0.f), cameraDirection(0.f, 0.f, -1.f);
		if (app->GetCameraSnapshot(view, projection, cameraPosition, cameraDirection))
		{
			glm::mat4 projOG = projection;
			projOG[1][1] *= -1;
			ImGuizmo::ComputeMouseRay((float*)&view, (float*)&projOG, mouse, viewportPos, viewportSize,
				(float*)&target.rayOrigin, (float*)&target.rayDirection);
		}
		else
		{
			target.rayOrigin = cameraPosition;
			target.rayDirection = cameraDirection;
		}

		const auto visibility = app->GetLayerVisibility();
		Entity entity = ViewportIcons::Pick(app, mouse);
		if (!entity && visibility.layer2D)
			entity = Pick2DAtMouse(app, mouse, viewportPos, viewportSize);
		if (!entity && visibility.layer3D && s_dragHover.hasResult && s_dragHover.entity != UINT32_MAX)
		{
			const Entity picked(world, static_cast<EntityID>(s_dragHover.entity));
			if (world->IsValidWorldEntity(picked))
				entity = picked;
		}
		target.entity = entity;

		if (visibility.layer3D && s_dragHover.hasResult && s_dragHover.hasSurface)
		{
			target.hasSurface = true;
			target.surfacePosition = s_dragHover.surface;
		}
		return target;
	}

	// 「添加物体」的落点。返回 true 表示有结果（position 已填好），false 表示还在等拾取结果（下一帧再调）
	bool ResolveAddPlacement(EditorApp* app, const ImVec2& viewportPos, const ImVec2& viewportSize, glm::vec3& position)
	{
		glm::mat4 view(1.f), projection(1.f);
		glm::vec3 cameraPosition(0.f), cameraDirection(0.f, 0.f, -1.f);
		const bool hasCamera = app && app->GetCameraSnapshot(view, projection, cameraPosition, cameraDirection);
		const glm::vec3 fallback = cameraPosition + cameraDirection * 15.f;

		auto channel = GetViewportChannel(app);
		auto finish = [&](const glm::vec3& p) {
			position = p;
			s_addPlacement = PendingAddPlacement{};
			return true;
			};
		if (!hasCamera || !channel || !app->GetLayerVisibility().layer3D)
		{
			if (s_addPlacement.submitted && channel)
				channel->CancelPick(s_addPlacement.requestId);
			return finish(fallback);
		}

		if (!s_addPlacement.submitted)
		{
			// 点选 / 拖放的请求还在等：等它们出结果再提交，免得把它们挤掉
			if (s_pending3DPick.active || s_dragHover.pending)
				return false;

			glm::ivec2 pixel;
			glm::uvec2 targetSize;
			const ImVec2 center(viewportPos.x + viewportSize.x * 0.5f, viewportPos.y + viewportSize.y * 0.5f);
			if (!MouseToTargetPixel(app, center, viewportPos, viewportSize, pixel, targetSize))
				return finish(fallback);

			EditorPickRequest request;
			request.id = s_nextPickRequestId++;
			request.targetSize = targetSize;
			request.focus = pixel;
			request.rectMin = pixel;		// 只看正中心那一个像素：旁边的小物体不该抢走落点
			request.rectMax = pixel;
			request.wantPosition = true;
			channel->SubmitPick(request);

			s_addPlacement.submitted = true;
			s_addPlacement.requestId = request.id;
			s_addPlacement.submitTime = std::chrono::steady_clock::now();
			return false;
		}

		if (auto result = channel->PollPick(s_addPlacement.requestId))
			return finish((result->valid && result->hasPosition) ? result->focusPosition : fallback);

		if (std::chrono::steady_clock::now() - s_addPlacement.submitTime > kPickTimeout)
		{
			channel->CancelPick(s_addPlacement.requestId);
			return finish(fallback);
		}
		return false;
	}

	// 找 code.cmd：先查 PATH，再查两个常见安装位置。
}

static bool s_editComponentRemoveArmed = false;

void ImguiLayout::DrawSceneObjectList(EditorApp* editorApp)
{
	World* world = editorApp->GetWorld();
	SyncSelection(world);
	ImGui::Begin("Scene Objects");
	HandleDeleteShortcut(editorApp);
	ImGui::Text("场景对象");
	ImGui::Separator();

	if (!world)
	{
		ImGui::End();
		return;
	}

	// 场景树由 World 内置的 TransformSystem 维护，统一经 World 接口访问：
	// 结构变了先重建拓扑，再把世界矩阵求值一遍。
	// The caller holds World access while reading the tree.
	if (!world->isRunning())
		world->RefreshSceneTree();

	// 面板数据：World 的拓扑序节点 + 没有 Transform 的实体（作为根补在后面，
	// 保持老面板“所有实体都能看到”的行为）。parent / firstChild / nextSibling 都是本数组的下标。
	struct TreeItem
	{
		Entity entity;
		int32_t parent = -1;
		int32_t firstChild = -1;
		int32_t nextSibling = -1;
	};
	std::vector<TreeItem> items;
	{
		const auto& nodes = world->GetSceneTreeNodes();
		items.reserve(nodes.size());
		for (const auto& node : nodes)
			items.push_back(TreeItem{ node.entity, node.parent, node.firstChild, node.nextSibling });
	}
	for (const Entity& entity : world->getAllEntity())
	{
		if (!entity.hasComponent<Transform>())
			items.push_back(TreeItem{ entity, -1, -1, -1 });
	}

	// 扁平（先序 DFS）顺序：Shift 区间选择用它算锚点到当前行之间的范围
	std::vector<int32_t> flatOrder;
	std::vector<int32_t> preorderIndex(items.size(), -1);
	flatOrder.reserve(items.size());
	{
		std::vector<int32_t> stack;
		for (int32_t i = static_cast<int32_t>(items.size()) - 1; i >= 0; --i)
		{
			if (items[i].parent < 0)
				stack.push_back(i);
		}
		std::vector<int32_t> children;
		while (!stack.empty())
		{
			const int32_t idx = stack.back();
			stack.pop_back();
			preorderIndex[idx] = static_cast<int32_t>(flatOrder.size());
			flatOrder.push_back(idx);

			children.clear();
			for (int32_t c = items[idx].firstChild; c >= 0; c = items[c].nextSibling)
				children.push_back(c);
			for (int32_t k = static_cast<int32_t>(children.size()) - 1; k >= 0; --k)
				stack.push_back(children[k]);
		}
	}

	static Entity renamingEntity;
	static char renameBuffer[256] = "";
	static bool isRenaming = false;
	static float renamingStartTime = 0.0f;

	// 在 UI 线程（编辑态）立刻刷新树缓存，让同一帧后面的面板也能看到父子变化
	auto refreshNow = [&]()
	{
		if (!world->isRunning())
			world->RefreshSceneTree();
	};

	// 改父：保持世界位姿不变（走 SubmitCommand，播放态会排到场景线程执行）
	auto reparentKeepWorld = [&](Entity child, Entity parent)
	{
		if (!child || !parent || child == parent)
			return;
		world->SubmitCommand([world, child, parent]() -> void {
			if (!world->IsValidWorldEntity(child) || !world->IsValidWorldEntity(parent))
				return;
			world->SetParentKeepWorldTransform(child, parent);
			});
		refreshNow();
	};

	auto unparentKeepWorld = [&](Entity child)
	{
		if (!child)
			return;
		world->SubmitCommand([world, child]() -> void {
			if (!world->IsValidWorldEntity(child))
				return;
			world->SetParentKeepWorldTransform(child, Entity());
			});
		refreshNow();
	};

	std::function<void(int32_t)> drawNode = [&](int32_t index)
	{
		TreeItem& item = items[index];
		const bool hasChildren = item.firstChild >= 0;

		std::string name;
		if (auto tag = item.entity.tryGetComponent<TagEditorName>())
			name = tag->name;
		else
			name = std::format("Unnamed_Entity_{}", item.entity.getId());

		ImGui::PushID(item.entity.getId());

		const bool isSelected = IsSelected(item.entity);
		bool isShowRename = false;
		if (isSelected)
		{
			isShowRename = isRenaming && renamingEntity == item.entity;
		}

		bool pushed = false;
		bool open = false;

		if (isShowRename)
		{
			// 重命名模式：输入框替换这一行的文字
			ImGui::SetKeyboardFocusHere();
			if (ImGui::InputText("##RenameInput", renameBuffer, sizeof(renameBuffer),
				ImGuiInputTextFlags_EnterReturnsTrue))
			{
				if (strlen(renameBuffer) > 0)
				{
					world->SubmitCommand([entity = item.entity, newName = std::string(renameBuffer)]() -> void {
						if (!entity) return;
						SetNameTag(entity, newName);
						});
				}
				isRenaming = false;
				renamingEntity = Entity();
			}
			if (ImGui::IsKeyPressed(ImGuiKey_Escape))
			{
				isRenaming = false;
				renamingEntity = Entity();
			}
			if (!ImGui::IsItemActive() && !ImGui::IsItemHovered())
			{
				if (ImGui::GetTime() - renamingStartTime > 0.2f)
				{
					isRenaming = false;
					renamingEntity = Entity();
				}
			}
			// 重命名时没走 TreeNodeEx，子节点先按展开画出来，避免这一帧子树消失
			open = hasChildren;
		}
		else
		{
			ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow;
			if (hasChildren)
				flags |= ImGuiTreeNodeFlags_DefaultOpen;
			else
				flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
			if (isSelected)
				flags |= ImGuiTreeNodeFlags_Selected;

			// 用实体 ID 当 PushID，节点文字只做显示
			open = ImGui::TreeNodeEx("##node", flags, "%s", name.c_str());
			if (hasChildren)
				pushed = true;

			// 点击选中：Ctrl 切换、Shift 从上次点的那一行选到这一行（区间）、否则只选这一个
			if (ImGui::IsItemClicked())
			{
				const SelectMode mode = SelectModeFromKeys();
				if (mode == SelectMode::Add && s_hierarchyRangeAnchor && s_hierarchyRangeAnchor != item.entity)
				{
					int32_t anchorItem = -1;
					for (int32_t k = 0; k < static_cast<int32_t>(items.size()); ++k)
					{
						if (items[k].entity == s_hierarchyRangeAnchor)
						{
							anchorItem = k;
							break;
						}
					}
					if (anchorItem >= 0 && preorderIndex[anchorItem] >= 0 && preorderIndex[index] >= 0)
					{
						int32_t from = preorderIndex[anchorItem];
						int32_t to = preorderIndex[index];
						if (from > to)
							std::swap(from, to);
						std::vector<Entity> range;
						range.reserve(static_cast<size_t>(to - from + 1));
						for (int32_t k = from; k <= to; ++k)
							range.push_back(items[flatOrder[k]].entity);
						ApplySelection(range, SelectMode::Add);
					}
					else
						ApplySelection({ item.entity }, SelectMode::Add);
				}
				else
				{
					ApplySelection({ item.entity }, mode);
					s_hierarchyRangeAnchor = item.entity;
				}
			}

			// 右键菜单：点在没选中的行上先只选它；点在选中的行上保留多选
			if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
			{
				if (!IsSelected(item.entity))
				{
					ApplySelection({ item.entity }, SelectMode::Replace);
					s_hierarchyRangeAnchor = item.entity;
				}
				ImGui::OpenPopup("EntityContextMenu");
			}

			if (isSelected && s_selection.size() <= 1 && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
			{
				strncpy_s(renameBuffer, name.c_str(), sizeof(renameBuffer) - 1);
				renamingEntity = selectedEntity;
				isRenaming = true;
				renamingStartTime = ImGui::GetTime();
			}

			// 拖动源：把拖起的实体挂到落点实体下面
			if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None))
			{
				const EntityID draggedId = item.entity.getId();
				ImGui::SetDragDropPayload("SCENE_ENTITY", &draggedId, sizeof(draggedId));
				ImGui::Text("移动 %s", name.c_str());
				ImGui::EndDragDropSource();
			}
			if (ImGui::BeginDragDropTarget())
			{
				if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("SCENE_ENTITY"))
				{
					if (payload->DataSize == static_cast<int>(sizeof(EntityID)))
					{
						const EntityID draggedId = *static_cast<const EntityID*>(payload->Data);
						const Entity dragged(world, draggedId);
						// 自身 / 成环 / 没有 Transform 由 World 内部校验拒绝
						reparentKeepWorld(dragged, item.entity);
					}
				}
				ImGui::EndDragDropTarget();
			}

			if (ImGui::BeginPopup("EntityContextMenu"))
			{
				const bool multi = s_selection.size() > 1;
				if (multi)
				{
					if (ImGui::MenuItem(std::format("Delete Selected ({})...", s_selection.size()).c_str()))
						RequestMultiDelete();
				}
				else if (ImGui::MenuItem("Delete"))
				{
					world->SubmitCommand([entity = item.entity, world]() -> void {
						if (!entity || !world)
							return;
						world->DestroyEntitySubtree(entity);
						});
				}
				if (ImGui::MenuItem("Duplicate", nullptr, false, !multi))
				{
					if (Entity newEntity; editorApp->Scene().DuplicateEntity(item.entity, newEntity) && newEntity)
						selectedEntity = newEntity;
				}
				if (!multi && item.parent >= 0)
				{
					ImGui::Separator();
					if (ImGui::MenuItem("解除父子关系（保持世界变换）"))
						unparentKeepWorld(item.entity);
				}
				ImGui::EndPopup();
			}
		}

		if (hasChildren && open)
		{
			for (int32_t child = item.firstChild; child >= 0; child = items[child].nextSibling)
				drawNode(child);
			if (pushed)
				ImGui::TreePop();
		}

		ImGui::PopID();
	};

	for (int32_t i = 0; i < static_cast<int32_t>(items.size()); ++i)
	{
		if (items[i].parent < 0)
			drawNode(i);
	}

	ImGui::End();
}
void ImguiLayout::DrawObjectProperties(ProjectManager* projectManager)
{
	ImGui::Begin("Properties");
	ImGui::Text("属性");
	ImGui::Separator();
	auto world = EditorApp::Instance()->GetWorld();
	SyncSelection(world);
	// 后台凸分解完成时把结果写回 Physics 组件（属性面板没显示这个实体时也要写回）
	PhysicsShapeFromModel::Decomposition::Update(world);
	const bool entitySelected = world && selectedEntity && world->IsValidWorldEntity(selectedEntity);
	if (entitySelected && s_selection.size() > 1)
	{
		// 多选：只读显示手柄所在实体（第一个有对应组件的）的 Transform / Transform2D，改动只能用手柄一起调
		const GizmoTargets targets = ResolveGizmoTargets();
		ImGui::Text("已选择 %d 个实体", static_cast<int>(s_selection.size()));
		if (targets.anchor)
		{
			ImGui::Text("%s：%d（%d 个实体有%s）", targets.is3D ? "Transform 显示" : "Transform2D 显示",
				static_cast<int>(targets.anchor.getId()), static_cast<int>(targets.entities.size()), targets.is3D ? " Transform" : " Transform2D");
			ImGui::TextDisabled("多选时属性只读，用手柄一起调整；没有对应组件的实体不受影响");
		}
		else
			ImGui::TextDisabled("选中的实体都没有 Transform / Transform2D，无法调整");
		ImGui::Separator();
		if (targets.anchor)
		{
			const IComponent* shown = targets.is3D
				? static_cast<const IComponent*>(targets.anchor.tryGetComponent<Transform>())
				: static_cast<const IComponent*>(targets.anchor.tryGetComponent<Transform2D>());
			auto components = PropertiesHelper::GetAllComponents(targets.anchor);
			std::erase_if(components, [shown](const ComponentData& data) { return !shown || data.component != shown; });
			ImGui::BeginDisabled();
			PropertiesHelper::DrawAllProperties(targets.anchor, components, projectManager);
			ImGui::EndDisabled();
		}
	}
	else if (entitySelected)
	{
		ImGui::Text("已选择: %d", selectedEntity.getId());
		ImGui::Separator();
		auto components = PropertiesHelper::GetAllComponents(selectedEntity);	// 获取所有组件
		PropertiesHelper::DrawAllProperties(selectedEntity, components, projectManager);		// 绘制所有属性
		ImGui::Spacing();
		if (ImGui::Button("Edit Component", ImVec2(-1.f, 36.f)))
		{
			ImGui::OpenPopup("EditComponentPopup");
			s_editComponentRemoveArmed = false;
		}
		if (ImGui::BeginPopupModal("EditComponentPopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::TextUnformatted("编辑组件：左边添加，右边移除");
			ImGui::TextDisabled("按 A-Z 两栏都会跳到对应首字母；点左栏添加，点击“移除”后双击右栏移除");
			ImGui::Separator();

			// 两栏都按显示名首字母排序（大小写不敏感），同首字母的组件聚在一起。
			struct AddableComponentCodec
			{
				ComponentTypeID type;
				std::string displayName;
				bool removable = false;
			};
			const auto byDisplayName = [](const AddableComponentCodec& lhs, const AddableComponentCodec& rhs)
				{
					return std::lexicographical_compare(lhs.displayName.begin(), lhs.displayName.end(),
						rhs.displayName.begin(), rhs.displayName.end(),
						[](char left, char right)
						{
							return std::tolower(static_cast<unsigned char>(left)) < std::tolower(static_cast<unsigned char>(right));
						});
				};

			std::vector<AddableComponentCodec> addableComponents;
			std::vector<AddableComponentCodec> existingComponents;
			for (const auto& codec : NComponentCodec::GetComponentCodecs())
			{
				if (!codec.editorBehavior.addable || !codec.editorBehavior.add || !codec.has)
					continue;
				const std::string displayName = codec.displayName.empty() ? codec.type : codec.displayName;
				const bool removable = codec.editorBehavior.removable && static_cast<bool>(codec.editorBehavior.remove);
				(codec.has(selectedEntity) ? existingComponents : addableComponents).push_back({ codec.componentType, displayName, removable });
			}
			std::sort(addableComponents.begin(), addableComponents.end(), byDisplayName);
			std::sort(existingComponents.begin(), existingComponents.end(), byDisplayName);

			// 按下字母后记下两栏各自要跳到的行，绘制到那一行时把它滚进视野。
			char pressedLetter = 0;
			if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
			{
				for (int letter = 0; letter < 26; ++letter)
				{
					const ImGuiKey key = static_cast<ImGuiKey>(static_cast<int>(ImGuiKey_A) + letter);
					if (ImGui::IsKeyPressed(key, false))
					{
						pressedLetter = static_cast<char>('a' + letter);
						break;
					}
				}
			}
			// 没有以该字母开头的组件时，跳到下一个字典序更靠后的组件，手感更接近“跳到那里”。
			const auto findRowForLetter = [](const std::vector<AddableComponentCodec>& components, char letter) -> int
				{
					for (int row = 0; row < static_cast<int>(components.size()); ++row)
					{
						const char firstLetter = static_cast<char>(std::tolower(
							static_cast<unsigned char>(components[row].displayName.front())));
						if (firstLetter >= letter)
							return row;
					}
					return -1;
				};
			const int jumpToAddableRow = pressedLetter ? findRowForLetter(addableComponents, pressedLetter) : -1;
			const int jumpToExistingRow = pressedLetter ? findRowForLetter(existingComponents, pressedLetter) : -1;

			const ImVec2 listSize(300.f, 340.f);
			const float columnGap = ImGui::GetStyle().ItemSpacing.x;
			const float leftColumnX = ImGui::GetCursorPosX();
			const float rightColumnX = leftColumnX + listSize.x + columnGap;

			// 两栏共用一行标题：“移除”和“已添加”同一行，两栏的列表起点也就自然对齐了。
			ImGui::TextUnformatted("未添加");
			ImGui::SameLine();
			ImGui::SetCursorPosX(rightColumnX);
			ImGui::TextUnformatted("已添加");
			ImGui::SameLine();
			// 防误操作：先点“移除”，右栏才可点；双击右栏的组件才是移除，窗口不关。
			if (s_editComponentRemoveArmed)
				ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
			if (ImGui::Button("移除", ImVec2(52.f, 0.f)))
				s_editComponentRemoveArmed = !s_editComponentRemoveArmed;
			if (s_editComponentRemoveArmed)
				ImGui::PopStyleColor();
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip(s_editComponentRemoveArmed ? "移除模式已开启，双击右栏组件才会移除；再点一次关闭" : "点一下开启移除模式，之后双击右栏组件即可移除");

			ImGui::BeginGroup();
			ImGui::SetCursorPosX(leftColumnX);
			ImGui::BeginChild("##AddComponentAddable", listSize, ImGuiChildFlags_Borders);
			if (addableComponents.empty())
				ImGui::TextDisabled("没有可添加的组件");
			for (int row = 0; row < static_cast<int>(addableComponents.size()); ++row)
			{
				const AddableComponentCodec& component = addableComponents[row];
				ImGui::PushID(static_cast<int>(component.type));
				if (ImGui::Selectable(component.displayName.c_str()))
				{
					const Entity target = selectedEntity;
					const ComponentTypeID typeID = component.type;
					world->SubmitCommand([target, typeID]() {
						auto* targetWorld = target.getWorld();
						if (!targetWorld || !targetWorld->IsValidWorldEntity(target)) return;
						auto& codecs = NComponentCodec::GetComponentCodecs();
						auto it = std::find_if(codecs.begin(), codecs.end(), [typeID](const auto& item) {
							return item.componentType == typeID;
							});
						if (it != codecs.end() && it->editorBehavior.addable && it->editorBehavior.add
							&& it->has && !it->has(target))
							it->editorBehavior.add(target);
						});
					// 添加完不关闭窗口：下一帧这个组件会自己从左边挪到右边。
				}
				if (jumpToAddableRow == row)
					ImGui::SetScrollHereY(0.0f);
				ImGui::PopID();
			}
			ImGui::EndChild();
			ImGui::EndGroup();

			ImGui::SameLine();
			ImGui::BeginGroup();
			ImGui::SetCursorPosX(rightColumnX);
			ImGui::BeginChild("##EditComponentExisting", listSize, ImGuiChildFlags_Borders);
			if (existingComponents.empty())
				ImGui::TextDisabled("还没有任何组件");
			// 未解锁时整栏灰掉（和以前一样）；解锁后文字转白，一眼能看出现在点下去是删除。
			if (!s_editComponentRemoveArmed)
				ImGui::BeginDisabled();
			else
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 1.f, 1.f, 1.f));
			for (int row = 0; row < static_cast<int>(existingComponents.size()); ++row)
			{
				const AddableComponentCodec& component = existingComponents[row];
				// 移除模式下，本身不允许移除的组件（比如 Transform）仍然灰着，避免“点了没反应”。
				const bool itemDisabled = s_editComponentRemoveArmed && !component.removable;
				ImGui::PushID(static_cast<int>(component.type));
				if (itemDisabled)
					ImGui::BeginDisabled();
				if (ImGui::Selectable(component.displayName.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick)
					&& ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
					&& s_editComponentRemoveArmed && component.removable)
				{
					const Entity target = selectedEntity;
					const ComponentTypeID typeID = component.type;
					world->SubmitCommand([target, typeID]() {
						auto* targetWorld = target.getWorld();
						if (!targetWorld || !targetWorld->IsValidWorldEntity(target)) return;
						auto& codecs = NComponentCodec::GetComponentCodecs();
						auto it = std::find_if(codecs.begin(), codecs.end(), [typeID](const auto& item) {
							return item.componentType == typeID;
							});
						if (it != codecs.end() && it->editorBehavior.removable && it->editorBehavior.remove
							&& it->has && it->has(target))
							it->editorBehavior.remove(target);
						});
				}
				if (jumpToExistingRow == row)
					ImGui::SetScrollHereY(0.0f);
				if (itemDisabled)
					ImGui::EndDisabled();
				ImGui::PopID();
			}
			if (!s_editComponentRemoveArmed)
				ImGui::EndDisabled();
			else
				ImGui::PopStyleColor();
			ImGui::EndChild();
			ImGui::EndGroup();

			ImGui::Spacing();
			if (ImGui::Button("Close", ImVec2(120.f, 0.f)))
			{
				// 关窗口时复位移除模式，下次打开默认是安全状态。
				s_editComponentRemoveArmed = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		else
		{
			// Esc 等其它关闭方式也复位。
			s_editComponentRemoveArmed = false;
		}
	}
	else
	{
		ImGui::Text("未选中实体");
		ImGui::Separator();
	}

	ImGui::End();
}
void ImguiLayout::DrawSceneView(EditorApp* editorApp, ProjectManager* projectManager)
{
	// The viewport cannot hold World access while waiting for a rendered image.
	World* const viewportWorld = editorApp->GetWorld();
	std::unique_ptr<World::EditorAccess> worldAccess;
	auto acquireWorld = [&] {
		if (viewportWorld && !worldAccess)
			worldAccess.reset(new World::EditorAccess(viewportWorld->AcquireEditorAccess()));
	};
	acquireWorld();
	const EditorWorldState editorState = editorApp->Scene().GetEditorState();
	// 只在 Playing 下隐藏编辑态叠加（gizmo、图标、包围盒、轮廓线、物理碰撞体等）并屏蔽拾取与拖放交互；
	// Editing / Paused 保持原样，回到编辑态后自动恢复。
	const bool showEditorOverlays = editorState != EditorWorldState::Playing;
	// 鼠标在视口画面上（上一帧的矩形）或正在框选时不让左键拖动移动窗口，标题栏 / 标签照常能拖
	{
		const ImVec2 mouse = ImGui::GetMousePos();
		const bool overViewport = s_lastViewportRect.valid
			&& mouse.x >= s_lastViewportRect.min.x && mouse.y >= s_lastViewportRect.min.y
			&& mouse.x < s_lastViewportRect.max.x && mouse.y < s_lastViewportRect.max.y;
		ImGui::Begin("Scene View", nullptr, (overViewport || s_boxSelect.armed) ? ImGuiWindowFlags_NoMove : ImGuiWindowFlags_None);
	}
	if (showEditorOverlays)
		HandleDeleteShortcut(editorApp);

	ImGuizmo::BeginFrame();
	ImGuizmo::SetDrawlist();

	// 获取场景视口区域
	ImVec2 viewportPos = ImGui::GetCursorScreenPos();
	ImVec2 viewportSize = ImGui::GetContentRegionAvail();
	s_lastViewportRect = { true, viewportPos, ImVec2(viewportPos.x + viewportSize.x, viewportPos.y + viewportSize.y) };
	// 引擎 UI（ImGui 拾取）要知道渲染目标摆在窗口的哪块矩形里。
	if (auto inputContext = editorApp->GetInputContext())
		inputContext->SetViewportRect(viewportPos.x, viewportPos.y, viewportSize.x, viewportSize.y);
	// 抽身态只有实际点到最上层 Scene View 的画面区域才恢复 Play 输入。
	// 在 ImGui 窗口里判定，避免被覆盖的 Scene View 矩形误吃到其它面板的点击。
	if (editorState == EditorWorldState::Playing
		&& editorApp->Scene().GetHostInputMode() == EditorInputMode::EditorInput)
	{
		const ImVec2 mouse = ImGui::GetMousePos();
		const bool insideViewport = viewportSize.x > 0.0f && viewportSize.y > 0.0f
			&& mouse.x >= viewportPos.x && mouse.y >= viewportPos.y
			&& mouse.x < viewportPos.x + viewportSize.x
			&& mouse.y < viewportPos.y + viewportSize.y;
		if (insideViewport
			&& ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)
			&& ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			editorApp->Scene().SetHostInputMode(EditorInputMode::PlayInput);
		}
	}
	ImGuizmo::SetRect(viewportPos.x, viewportPos.y,
		viewportSize.x, viewportSize.y);

	// 吸收别处对 selectedEntity 的直接赋值（删除、复制、切场景等），去掉已销毁的实体
	SyncSelection(editorApp->GetWorld());

	// 3D 拾取（点选 / 框选）的异步结果：提交后选中没被别处改过才应用（手柄、属性面板等本帧就能看到新选中）
	if (!showEditorOverlays)
	{
		// Play：不接收拾取结果，上一帧在途的请求直接取消
		if (s_pending3DPick.active)
			Cancel3DPick(editorApp);
	}
	else if (std::vector<Entity> picked3D; Poll3DPick(editorApp, picked3D))
	{
		if (s_selectionVersion == s_pending3DPick.selectionVersion)
		{
			std::vector<Entity> picked = std::move(s_pending3DPick.extra);
			picked.insert(picked.end(), picked3D.begin(), picked3D.end());
			if (!s_pending3DPick.isBox && picked.size() == 1 && s_pending3DPick.mode == SelectMode::Replace)
				s_pickedBy2D = Entity();		// 点到的是 3D 网格
			ApplySelection(picked, s_pending3DPick.mode);
		}
		s_pending3DPick.extra.clear();
	}
	else if (s_pending3DPick.active && s_selectionVersion != s_pending3DPick.selectionVersion)
		Cancel3DPick(editorApp);

	// 选中描边：把当前选中推给渲染器（内容没变时什么都不做）。本帧稍后点击改的选中，下一帧推送
	if (auto channel = GetViewportChannel(editorApp))
	{
		if (!showEditorOverlays)
		{
			// Play：推空选中，渲染器的选中轮廓线 / 遮罩自然不画
			if (!ImGui::GetDragDropPayload())
				EndDragHover(editorApp);
			channel->SetSelection({}, UINT32_MAX);
		}
		else
		{
			World* world = editorApp->GetWorld();
			// 主选中（主色描边）：手柄所在的实体；都没有变换组件时用列表第一个
			const Entity anchor = ResolveGizmoTargets().anchor;
			const Entity primary = anchor ? anchor : selectedEntity;
			const bool valid = primary && world && world->IsValidWorldEntity(primary);
			const uint32_t id = valid ? static_cast<uint32_t>(primary.getId()) : UINT32_MAX;
			// 拖动结束（松手 / 取消）时清掉拖放状态，免得高亮残留
			if (!ImGui::GetDragDropPayload())
				EndDragHover(editorApp);
			std::vector<uint32_t> ids;
			for (const Entity& e : s_selection)
			{
				if (world && world->IsValidWorldEntity(e))
					ids.push_back(static_cast<uint32_t>(e.getId()));
			}
			// 脚本 / UI / 材质拖在网格上方：把它当成非主选中一起描边，提示会挂到哪个物体上
			if (Entity highlight = DragHighlightEntity(editorApp))
				ids.push_back(static_cast<uint32_t>(highlight.getId()));
			channel->SetSelection(std::move(ids), id);
		}
	}

	// DDGI：推送调试设置（可视化、选中体积 / 探针、漏光像素）、处理烘焙结果
	DDGIEditor::UpdateFrame(editorApp, selectedEntity);

	// 阴影调试：只对选中的、启用了的方向光生效。选中别的实体 / 灯被禁用时渲染器收到 UINT32_MAX，按正常画面显示
	{
		uint32_t shadowDebugEntity = UINT32_MAX;
		if (showEditorOverlays && selectedEntity && selectedEntity.isValid())
		{
			if (auto* light = selectedEntity.tryGetComponent<RenderLight>())
			{
				if (light->visible && light->type == LightType::Directional)
					shadowDebugEntity = selectedEntity.getId();
			}
		}
		auto option = editorApp->GetOption();
		if (option.shadowDebugEntity != shadowDebugEntity)
		{
			option.shadowDebugEntity = shadowDebugEntity;
			editorApp->SetOption(option);
		}
	}

	{
		const ImVec2 mouse = ImGui::GetMousePos();
		const bool inside = showEditorOverlays && viewportSize.x > 0 && viewportSize.y > 0
			&& mouse.x >= viewportPos.x && mouse.y >= viewportPos.y
			&& mouse.x < viewportPos.x + viewportSize.x && mouse.y < viewportPos.y + viewportSize.y
			&& ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
		DDGIEditor::SetViewportHover(inside, glm::vec2((mouse.x - viewportPos.x) / std::max(1.0f, viewportSize.x),
			(mouse.y - viewportPos.y) / std::max(1.0f, viewportSize.y)));
	}

	if (showEditorOverlays && (WantToAddDirLight || WantToAddPointLight || WantToAddSpotLight || WantToAddAreaLight || WantToAddCube || WantToAddSphere || WantToAddEmptyEntity || WantToAddDDGIVolume))
	{
		// 落点：视口中心的网格表面（实体 ID 缓冲拾取，异步，一般 2 ~ 3 帧）。结果到之前菜单的请求保留，下一帧再来
		glm::vec3 position(0.f);
		const bool placed = ResolveAddPlacement(editorApp, viewportPos, viewportSize, position);

		if (placed && WantToAddDirLight)
		{
			editorApp->Scene().AddLight(LightType::Directional, position);
			WantToAddDirLight = false;
		}
		if (placed && WantToAddPointLight)
		{
			editorApp->Scene().AddLight(LightType::Point, position);
			WantToAddPointLight = false;
		}
		if (placed && WantToAddSpotLight)
		{
			editorApp->Scene().AddLight(LightType::Spot, position);
			WantToAddSpotLight = false;
		}
		if (placed && WantToAddAreaLight)
		{
			editorApp->Scene().AddLight(LightType::Area, position);
			WantToAddAreaLight = false;
		}
		if (placed && WantToAddCube)
		{
			editorApp->Scene().AddGeometry(GeometryType::Cube, position);
			WantToAddCube = false;
		}
		if (placed && WantToAddSphere)
		{
			editorApp->Scene().AddGeometry(GeometryType::Sphere, position);
			WantToAddSphere = false;
		}
		if (placed && WantToAddEmptyEntity)
		{
			editorApp->Scene().AddEmptyEntity(position);
			WantToAddEmptyEntity = false;
		}
		if (placed && WantToAddDDGIVolume)
		{
			editorApp->Scene().AddDDGIVolume(position);
			WantToAddDDGIVolume = false;
		}
	}

	// Rendering and target resizing may wait for other threads.
	worldAccess.reset();
	// 显示场景渲染
	if (editorApp->IsRenderDeviceReady() && viewportSize.x > 0 && viewportSize.y > 0)
	{
		ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);

		static Task<bool> targetInitializationTask;
		static bool targetInitialized = false;
		static bool targetInitializationFailed = false;

		if (!targetInitialized)
		{
			if (!targetInitializationTask)
			{
				auto width = static_cast<uint32_t>(viewportSize.x);
				auto height = static_cast<uint32_t>(viewportSize.y);
				targetInitializationTask = CoroTask::Run([width, height, editorApp]() mutable -> bool {
					try
					{
						if (editorApp->CreateRenderTarget(width, height))
						{
							editorApp->StartSceneRender();
							return true;
						}
						return false;
					}
					catch (const std::exception&)
					{
						return false;
					}
					});
			}
			else if (targetInitializationTask && targetInitializationTask.is_done())
			{
				auto width = static_cast<uint32_t>(viewportSize.x);
				auto height = static_cast<uint32_t>(viewportSize.y);
				if (editorApp->GetRenderTargetWidth() != width || editorApp->GetRenderTargetHeight() != height)
				{
					targetInitializationTask = CoroTask::Run([width, height, editorApp]() mutable -> bool {
						try
						{
							return editorApp->ResizeRenderTarget(width, height);
						}
						catch (const std::exception&)
						{
							return false;
						}
						});
				}
				else
				{
					try
					{
						targetInitializationFailed = !targetInitializationTask.sync_wait();
					}
					catch (const std::exception&)
					{
						targetInitializationFailed = true;
					}
					targetInitialized = true;
				}
			}
		}

		if (targetInitialized && !targetInitializationFailed && editorApp->IsRenderTargetReady())
		{
			static std::unordered_map<VkImageView, VkDescriptorSet> imguiRegisterTexture;

			auto prevClear = [&]()
				{
					{
						LockGuard guard_pool(VKCONTEXT->GetDescriptorPoolRequestMutex());
						vkDeviceWaitIdle(g_Device);
						for (auto& [view, textureId] : imguiRegisterTexture)
						{
							if (textureId != VK_NULL_HANDLE)
								ImGui_ImplVulkan_RemoveTexture(textureId);
						}
					}
					imguiRegisterTexture.clear();
				};

			editorApp->ResizeRenderer(viewportSize.x, viewportSize.y, prevClear);

			editorApp->WaitImage([&](std::shared_ptr<Texture2D> tex) {
				if (!tex) return;

				VkImageView view = tex->GetImageView(vk::ImageAspectFlagBits::eColor);
				if (view == VK_NULL_HANDLE)
					return;

				VkDescriptorSet textureId;
				auto it = imguiRegisterTexture.find(view);
				if (it == imguiRegisterTexture.end())
				{
					LockGuard guard_pool(VKCONTEXT->GetDescriptorPoolRequestMutex());
					textureId =
						ImGui_ImplVulkan_AddTexture(
							view,
							VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
						);

					imguiRegisterTexture[view] = textureId;
				}
				else
				{
					textureId = it->second;
				}

				ImGui::Image(
					(ImTextureID)textureId,
					viewportSize,
					ImVec2(0, 0),
					ImVec2(1, 1)
				);

				});
		}
		else
		{
			// 当前视口左上角和可用区域
			const ImVec2 pos = ImGui::GetCursorScreenPos();
			const ImVec2 size = viewportSize;

			ImDrawList* drawList = ImGui::GetWindowDrawList();

			// 视口背景
			drawList->AddRectFilled(
				pos,
				ImVec2(pos.x + size.x, pos.y + size.y),
				IM_COL32(30, 30, 30, 255)
			);

			const ImVec2 center(
				pos.x + size.x * 0.5f,
				pos.y + size.y * 0.5f - 12.0f
			);

			if (targetInitializationFailed)
			{
				const char* message = "Scene Renderer Initialization Failed";
				const ImVec2 textSize = ImGui::CalcTextSize(message);

				drawList->AddText(
					ImVec2(center.x - textSize.x * 0.5f,
						center.y + 30.0f),
					IM_COL32(255, 100, 100, 255),
					message
				);
			}
			else
			{
				// 旋转加载圆环
				const float time = static_cast<float>(ImGui::GetTime());
				const float startAngle = time * 4.0f;
				const float radius = 16.0f;

				drawList->PathClear();
				drawList->PathArcTo(
					center,
					radius,
					startAngle,
					startAngle + 4.2f,
					32
				);
				drawList->PathStroke(
					IM_COL32(80, 170, 255, 255),
					ImDrawFlags_None,
					3.0f
				);

				// 加载文字
				const char* message = "Initializing Scene Renderer...";
				const ImVec2 textSize = ImGui::CalcTextSize(message);

				drawList->AddText(
					ImVec2(center.x - textSize.x * 0.5f,
						center.y + 30.0f),
					IM_COL32(220, 220, 220, 255),
					message
				);

				// 动态省略号：Initializing Vulkan.
				//                         ..
				//                         ...
				const int dots =
					static_cast<int>(time * 2.0f) % 3 + 1;

				char loadingText[64] = "Loading";
				for (int i = 0; i < dots; ++i)
				{
					const size_t len = strlen(loadingText);
					loadingText[len] = '.';
					loadingText[len + 1] = '\0';
				}

				const ImVec2 loadingSize =
					ImGui::CalcTextSize(loadingText);

				drawList->AddText(
					ImVec2(center.x - loadingSize.x * 0.5f,
						center.y + 52.0f),
					IM_COL32(160, 160, 160, 255),
					loadingText
				);
			}

			// 为视口占据布局空间，避免后续 ImGui 控件重叠
			ImGui::Dummy(size);
		}


		acquireWorld();
		if (showEditorOverlays && ImGui::BeginDragDropTarget())
		{
			// 拖在视口上方的每一帧：持续拾取鼠标下的目标，松手时直接用（见 DragHoverPick）
			const ImVec2 dropMouse = ImGui::GetMousePos();
			const DropKind dropKind = ClassifyDragPayload(ImGui::GetDragDropPayload(), projectManager);
			if (dropKind != DropKind::None)
				UpdateDragHover(editorApp, dropKind, dropMouse, viewportPos, viewportSize);
			else
				EndDragHover(editorApp);

			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ASSET_GUID"))
			{
				const char* data = (const char*)payload->Data;
				if (data && strlen(data) > 0) {
					AssetGUID guid(data);
					if (auto meta = projectManager->GetDatabase()->GetAssetMetaByGuid(guid))
					{
						if (meta->type == AssetType::Scene)
							RequestOpenScene(projectManager, guid);
						else
						{
							const ViewportDropTarget target = ResolveDropTarget(editorApp, dropMouse, viewportPos, viewportSize);
							HandleAssetDrop(*meta, editorApp, projectManager, viewportPos, viewportSize, target);
						}
					}
				}
				EndDragHover(editorApp);
			}
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ASSET_FILE"))
			{
				const char* data = (const char*)payload->Data;
				if (data && strlen(data) > 0)
				{
					std::string fileFullPath(data);
					std::string ext = fs::path(fileFullPath).extension().string();
					if (ext == ".lua" || ext == ".ui")
					{
						const ViewportDropTarget target = ResolveDropTarget(editorApp, dropMouse, viewportPos, viewportSize);
						if (target.entity)
						{
							if (ext == ".ui")
								HandleUIAssetFileDrop(fileFullPath, target.entity, projectManager);
							else
								HandleScriptFileDrop(fileFullPath, target.entity, projectManager);
						}
					}
				}
				EndDragHover(editorApp);
			}
			ImGui::EndDragDropTarget();
		}
		else if (s_dragHover.hovering)
			EndDragHover(editorApp);		// 拖出视口

		// 相机矩阵取渲染线程最近一帧的快照（不再从生产者的三缓冲里抢）。
		glm::mat4 view(1.f), projection(1.f);
		glm::vec3 cameraPosition(0.f), cameraDirection(0.f, 0.f, -1.f);
		const bool hasCamera = editorApp->GetCameraSnapshot(view, projection, cameraPosition, cameraDirection);

		// 没有网格的 3D 实体的图标（先画，2D 包围盒和手柄盖在上面）。点选在下面的点击处理里，用本帧算出的屏幕矩形
		if (showEditorOverlays && hasCamera && editorApp->GetLayerVisibility().layer3D)
		{
			glm::mat4 projGL = projection;
			projGL[1][1] *= -1;
			ViewportIcons::Draw(editorApp, s_selection, projGL * view, cameraPosition, viewportPos, viewportSize);
		}
		else
			ViewportIcons::Clear();

		// 选中物体的包围盒（先画，手柄盖在上面）：2D 精灵 / 动图画矩形，3D 静态模型画 OBB。对应的层关掉时不画
		if (showEditorOverlays && !s_selection.empty() && g_showSelectionBounds)
		{
			const auto boundsVisibility = editorApp->GetLayerVisibility();
			if (boundsVisibility.layer2D)
				DrawSelection2DBounds(editorApp, s_selection, viewportPos, viewportSize);
			if (boundsVisibility.layer3D && hasCamera)
			{
				glm::mat4 projGL = projection;
				projGL[1][1] *= -1;
				DrawSelection3DBounds(editorApp, s_selection, projGL * view, viewportPos, viewportSize);
			}
		}

		// 物理碰撞体（Bullet 里实际的碰撞形状），画在手柄下面。3D 层关掉时不画
		if (showEditorOverlays && hasCamera && editorApp->GetLayerVisibility().layer3D)
		{
			glm::mat4 projGL = projection;
			projGL[1][1] *= -1;
			PhysicsDebugView::Draw(editorApp, s_selection, projGL * view, cameraPosition, viewportPos, viewportSize);
		}

		// 手柄：单选沿用原来的规则；多选时按 ResolveGizmoTargets 选 3D / 2D，放在第一个有对应组件的实体上，改动作用于所有有该组件的选中实体
		const GizmoTargets gizmoTargets = ResolveGizmoTargets();
		// 本帧 gizmo 是否占用了鼠标（正在拖 / 悬停在手柄上）。面光源角点手柄据此让位
		bool gizmoEngagedThisFrame = false;
		if (showEditorOverlays && gizmoTargets.anchor && (gizmoTargets.is2D || hasCamera))
		{
			if (gizmoTargets.is2D)
			{
				FinishGizmo3DDrag();
				Draw2DGizmo(editorApp, gizmoTargets, viewportSize, mCurrentGizmoOperation, mCurrentGizmoMode, useSnap ? snap : nullptr);
			}
			else
			{
				s_gizmo2DDrag.active = false;
				Draw3DGizmo(editorApp, gizmoTargets, view, projection, mCurrentGizmoOperation, mCurrentGizmoMode, useSnap ? snap : nullptr);
			}

			ImGuiIO& io = ImGui::GetIO();
			// 有弹窗（比如 Add Component）时，字母键归弹窗用（跳转首字母），不能再顺手切 Gizmo。
			const bool anyPopupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
			if (io.WantCaptureKeyboard && !anyPopupOpen)
			{
				if (ImGui::IsKeyPressed(ImGuiKey_T))
					mCurrentGizmoOperation = ImGuizmo::TRANSLATE;
				if (ImGui::IsKeyPressed(ImGuiKey_E))
					mCurrentGizmoOperation = ImGuizmo::ROTATE;
				if (ImGui::IsKeyPressed(ImGuiKey_R))
					mCurrentGizmoOperation = ImGuizmo::SCALE;
				if (ImGui::IsKeyPressed(ImGuiKey_L))
					mCurrentGizmoMode = (mCurrentGizmoMode == ImGuizmo::LOCAL) ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
				if (ImGui::IsKeyPressed(ImGuiKey_Q))
					useSnap = !useSnap;
			}

			if (ImGuizmo::IsUsing() || ImGuizmo::IsOver())
			{
				// 右键菜单
				if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
					ImGui::OpenPopup("EntityContextMenu");
			}

			// 必须在 Manipulate 之后取:IsUsing/IsOver 都是 Manipulate 内部在本帧更新的状态
			gizmoEngagedThisFrame = ImGuizmo::IsUsing() || ImGuizmo::IsOver();
		}
		else
		{
			// 没有可调整的实体（或者没有相机）：结束进行中的拖动（DDGI 体积照常收尾）
			FinishGizmo3DDrag();
			s_gizmo2DDrag.active = false;
		}

		// 面光源角点手柄排在 gizmo 之后:必须让 Manipulate 先消费掉点击,这里读到的 gizmoEngaged 才是本帧的真值。
		// 以前它排在 Manipulate 之前,点击那一帧 IsUsing() 还是 false,角点先抢到点击、gizmo 同时也认为按在了轴上,
		// 于是两者一同进入拖拽 —— 一次拖动把矩形尺寸和位置都改了。
		// 画在后面的附带好处:手柄用的 transform 已经是本帧拖拽后的结果,不再滞后一帧
		if (showEditorOverlays && !s_selection.empty() && hasCamera && editorApp->GetLayerVisibility().layer3D)
		{
			glm::mat4 projGL = projection;
			projGL[1][1] *= -1;
			DrawAreaLightGizmo(editorApp, s_selection, projGL * view, viewportPos, viewportSize, gizmoEngagedThisFrame);
		}

		if (showEditorOverlays && hasCamera)
		{
			glm::mat4 projGL = projection;
			projGL[1][1] *= -1;
			DDGIEditor::DrawViewportOverlay(editorApp, selectedEntity, view, projGL,
				glm::vec2(viewportPos.x, viewportPos.y), glm::vec2(viewportSize.x, viewportSize.y));
		}

		if (ImGui::BeginPopup("EntityContextMenu"))
		{
			// 多选：删除全部选中（先弹确认框）；复制不可用
			const bool multi = s_selection.size() > 1;
			if (multi)
			{
				if (ImGui::MenuItem(std::format("Delete Selected ({})...", s_selection.size()).c_str()))
					RequestMultiDelete();
			}
			else if (ImGui::MenuItem("Delete"))
			{
				editorApp->GetWorld()->SubmitCommand([entity = selectedEntity, world = editorApp->GetWorld()]() -> void {
					if (!entity || !world)
						return;
					world->DestroyEntitySubtree(entity);
					}
				);
				selectedEntity = Entity();
			}
			if (ImGui::MenuItem("Duplicate", nullptr, false, !multi))
			{
				if (Entity newEntity; editorApp->Scene().DuplicateEntity(selectedEntity, newEntity) && newEntity)
					selectedEntity = newEntity;
			}

			ImGui::EndPopup();
		}

		// 播放态下引擎输入要一直保持激活：第一人称视角锁定鼠标后 ImGui 光标不在视口上，
		// IsItemHovered() 会变 false，若不强制激活，按键/鼠标增量会被输入上下文清掉，角色不能动也不能开枪。
		const bool playing = editorState == EditorWorldState::Playing;
		editorApp->Scene().SetInputActive(playing || ImGui::IsItemHovered());
		if (showEditorOverlays && ImGui::IsItemHovered())
		{
			ImGuiIO& io = ImGui::GetIO();
			ImVec2 mousePos = ImGui::GetMousePos();

			if (!ImGuizmo::IsUsing() && !ImGuizmo::IsOver())
			{

				// 1. 鼠标左键点击 - 拾取物体
				if (ImGui::IsMouseClicked(0))
				{
					// 获取摄像机的 View 和 Projection 矩阵
					glm::mat4 view(1.f), projection(1.f);
					glm::vec3 snapPos(0.f), snapDir(0.f, 0.f, -1.f);
					editorApp->GetCameraSnapshot(view, projection, snapPos, snapDir);

					glm::mat4 projOG = projection;
					projOG[1][1] *= -1;

					// 计算射线
					glm::vec3 rayOrigin;
					glm::vec3 rayDirection;
					ImGuizmo::ComputeMouseRay(
						(float*)&view,
						(float*)&projOG,
						mousePos,
						viewportPos,
						viewportSize,
						(float*)&rayOrigin,
						(float*)&rayDirection
					);

					// DDGI 探针编辑模式下先点选探针；没被它用掉时先不选：松手时没拖动就是点选，拖动超过几个像素就是框选
					// （见 UpdateBoxSelect）。Ctrl = 切换、Shift = 加入，按下那一刻的修饰键为准
					// 面光源角点手柄同理:这一帧 DrawAreaLightGizmo 已经跑过了,命中并进入拖拽态时 corner 已经被设置好,这里不该再去框选
					if (s_areaLightDrag.corner < 0 && !DDGIEditor::HandleViewportClick(selectedEntity, rayOrigin, rayDirection, io.KeyShift))
					{
						s_boxSelect.armed = true;
						s_boxSelect.dragging = false;
						s_boxSelect.start = mousePos;
						s_boxSelect.mode = SelectModeFromKeys();
					}
				}

				// 3. 鼠标右键拖拽 - 旋转摄像机
				if (ImGui::IsMouseDragging(1))
				{
					ImVec2 delta = ImGui::GetMouseDragDelta(1);
					editorApp->Scene().RotateCamera(delta.x, delta.y);
					ImGui::ResetMouseDragDelta(1);
				}

				// 4. 鼠标中键拖拽 - 平移摄像机
				if (ImGui::IsMouseDragging(2))
				{
					ImVec2 delta = ImGui::GetMouseDragDelta(2);
					editorApp->Scene().PanCamera(delta.x, delta.y);
					ImGui::ResetMouseDragDelta(2);
				}

				// 5. 滚轮缩放
				if (io.MouseWheel != 0)
				{
				}
			}
		}

		// 点选 / 框选：松手时结算（框选时画框）；Playing 下不结算并清掉残留的按下状态
		if (showEditorOverlays)
			UpdateBoxSelect(editorApp, viewportPos, viewportSize);
		else
			s_boxSelect.armed = false;

		if (showEditorOverlays)
		{
		std::string sceneLabel;
		if (m_currentSceneAssetGuid.empty())
		{
			sceneLabel = "当前场景：临时场景（未保存）";
		}
		else if (projectManager && projectManager->IsProjectOpen())
		{
			if (auto database = projectManager->GetDatabase())
			{
				if (auto meta = database->GetAssetMetaByGuid(m_currentSceneAssetGuid))
					sceneLabel = "当前场景：" + meta->path;
			}
		}
		if (sceneLabel.empty())
			sceneLabel = "当前场景资产未找到：" + m_currentSceneAssetGuid;

		// ========== 显示信息 ==========
		// 左上角显示场景信息和操作模式
		std::string text = sceneLabel
			+ std::format("\nGizmo: {} | {} {}", GetOpName(mCurrentGizmoOperation), GetModeName(mCurrentGizmoMode), useSnap ? "[Snap]" : "")
			+ "\nShortcuts:"
			+ "\nQ - Toggle Snap"
			+ "\nL - Toggle World/Local"
			+ "\nT - Translate"
			+ "\nE - Rotate"
			+ "\nR - Scale";

		ImGui::SetCursorPos(ImVec2(15, 15));
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
		ImGui::TextWrapped("%s", text.c_str());
		ImGui::PopStyleColor();
		}

		ImGui::PopItemFlag();
	}

	ImGui::End();

	acquireWorld();
	// 多选删除的确认框（在所有窗口之外打开 / 绘制）
	DrawMultiDeleteConfirm(editorApp);
	worldAccess.reset();
	// Scene loading destroys the old World, so do it after releasing access.
	// 目标场景由 RequestOpenScene 在保存确认 / 停止运行确认之后放入 m_pendingSceneToLoad
	if (!m_pendingSceneToLoad.empty())
	{
		const AssetGUID sceneToLoad = m_pendingSceneToLoad;
		m_pendingSceneToLoad.clear();
		if (editorApp->Scene().LoadSceneAsset(sceneToLoad))
		{
			m_currentSceneAssetGuid = sceneToLoad;
			selectedEntity = Entity();
		}
	}
}
void ImguiLayout::DrawStatusBar(EditorApp* editorApp)
{
	// 获取视口信息
	ImGuiViewport* viewport = ImGui::GetMainViewport();

	const float statusBarHeight = ImGui::GetFrameHeightWithSpacing();

	// 设置状态栏位置：屏幕底部
	ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x, viewport->Pos.y + viewport->Size.y - statusBarHeight));
	ImGui::SetNextWindowSize(ImVec2(viewport->Size.x, statusBarHeight));

	// 关键：确保状态栏在 Z 序最上层
	ImGui::SetNextWindowViewport(viewport->ID);

	// 窗口样式
	ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar
		| ImGuiWindowFlags_NoResize
		| ImGuiWindowFlags_NoMove
		| ImGuiWindowFlags_NoScrollbar
		| ImGuiWindowFlags_NoSavedSettings
		| ImGuiWindowFlags_NoNavFocus
		| ImGuiWindowFlags_NoInputs;

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 4));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.12f, 0.12f, 0.12f, 1.0f));  // 深灰色背景
	ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.3f, 0.3f, 0.3f, 1.0f));

	ImGui::Begin("##StatusBar", nullptr, flags);
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor(2);

	// 用 ImDrawList 在顶部画一条亮色分割线，让状态栏更明显
	ImDrawList* drawList = ImGui::GetWindowDrawList();
	ImVec2 windowPos = ImGui::GetWindowPos();
	ImVec2 windowSize = ImGui::GetWindowSize();
	drawList->AddLine(
		ImVec2(windowPos.x, windowPos.y),
		ImVec2(windowPos.x + windowSize.x, windowPos.y),
		IM_COL32(80, 80, 80, 255),
		1.5f
	);

	if (ImGui::BeginTable("StatusBarTable", 3, ImGuiTableFlags_None))
	{
		ImGui::TableSetupColumn("##col0", ImGuiTableColumnFlags_WidthFixed, 200.0f);
		ImGui::TableSetupColumn("##col1", ImGuiTableColumnFlags_WidthFixed, 180.0f);
		ImGui::TableSetupColumn("##col2", ImGuiTableColumnFlags_WidthStretch);

		ImGui::TableNextRow();

		// ---- 第1列：场景信息 ----
		ImGui::TableNextColumn();
		auto* world = editorApp->GetWorld();
		ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "实体数量: %d", world ? world->getAllEntityCount() : 0u);

		// ---- 第2列：选中的物体 ----
		ImGui::TableNextColumn();
		if (s_selection.size() > 1) {
			ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "选择实体: %d 个（第一个 %d）", static_cast<int>(s_selection.size()), selectedEntity.getId());
		}
		else if (selectedEntity) {
			ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "选择实体: %d", selectedEntity.getId());
		}
		else {
			ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "未选中实体");
		}

		// ---- 第3列：FPS（右对齐） ----
		ImGui::TableNextColumn();
		float fps = ImGui::GetIO().Framerate;
		float ms = 1000.0f / fps;
		float textWidth = ImGui::CalcTextSize("FPS: 000.0  (00.00ms)").x;
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetColumnWidth() - textWidth - 8.0f);
		ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "FPS: %.1f  (%.2fms)", fps, ms);

		ImGui::EndTable();
	}
	ImGui::End();
}

void ImguiLayout::DrawOptions(EditorApp* editorApp)
{
	ImGui::Begin("Options");
	ImGui::Text("渲染选项");
	ImGui::Separator();

	PropertiesHelper::SetNextPropertyFieldWidth(250.0f, 0.55f);
	int targetFps = static_cast<int>(editorApp->GetTargetFps());
	if (ImGui::SliderInt("目标帧率", &targetFps, 0, 360, targetFps == 0 ? "不限" : "%d FPS"))
		editorApp->SetTargetFps(static_cast<uint32_t>(targetFps < 0 ? 0 : targetFps));

	PropertiesHelper::SetNextPropertyFieldWidth(250.0f, 0.55f);
	float timeScale = editorApp->Runtime().GetWorldTimeScale();
	if (ImGui::SliderFloat("世界时间膨胀", &timeScale, 0.0f, 20.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp))
		editorApp->Runtime().SetWorldTimeScale(timeScale);
	ImGui::SameLine();
	if (ImGui::SmallButton("重置 1x"))
		editorApp->Runtime().SetWorldTimeScale(1.0f);

	ImGui::Separator();

	auto option = editorApp->GetOption();

	// 这里只保留功能开关与后处理参数；其余各组参数在「场景 → 渲染参数」里，
	// 或点开关右边的「参数」按钮打开（同一个独立浮动面板）
	bool change = false;
	if (ImGui::CollapsingHeader("PostProcessFlags", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::PushID("PostProcessFlags");
		change |= RenderOptionPanels::DrawFlags(option);
		ImGui::PopID();
	}
	if (ImGui::Button("PostProcessOption"))
		RenderOptionPanels::OpenPostProcessOption();
	if (change)
		editorApp->SetOption(option);

	ImGui::End();

	// 独立浮动窗口（不参与停靠）
	RenderOptionPanels::Draw(editorApp);	// 「场景 → 渲染参数」/ 开关右边的「参数」
	DDGIEditor::DrawDebugWindow(editorApp);	// 「调试 → DDGI 调试」
	DDGIEditor::DrawLeakWindow(editorApp);
	RenderProfilerPanel::Draw(editorApp);	// 「调试 → 渲染性能」；关着时只负责关闭统计
	LogicProfilerPanel::Draw(editorApp);	// 「调试 → 逻辑性能」；关着时只负责关闭统计
}
