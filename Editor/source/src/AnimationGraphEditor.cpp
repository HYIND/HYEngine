#include "AnimationGraphEditor.h"

#include "imgui.h"
#include "Project/AssetObject.h"
#include "Project/ProjectManager.h"
#include "Render/Animation/AnimationGraph.h"
#include "UnsavedChangesPopup.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <string>
#include <utility>

namespace
{
	AssetGUID s_openGuid;
	bool s_open = false;
	bool s_dirty = false;
	bool s_confirmClose = false;
	bool s_loaded = false;
	std::string s_saveError;

	AnimationGraph s_origin;
	AnimationGraph s_draft;

	// 画布交互状态
	ImVec2 s_pan(40.0f, 40.0f);
	float s_zoom = 1.0f;
	int s_selectedState = -1;
	int s_selectedTransition = -1;
	int s_connectingFrom = -1; // >= 0 表示正在从某个状态拉出新迁移连线
	int s_draggingNode = -1;
	ImVec2 s_dragOffset(0.0f, 0.0f);
	int s_contextNode = -1;
	int s_contextTransition = -1;
	ImVec2 s_contextWorldPos(0.0f, 0.0f);

	constexpr float kNodeWidth = 176.0f;
	constexpr float kNodeHeight = 64.0f;
	constexpr float kZoomMin = 0.35f;
	constexpr float kZoomMax = 2.5f;

	const char* ParamTypeLabel(AnimParamType t)
	{
		switch (t)
		{
		case AnimParamType::Float: return "Float";
		case AnimParamType::Bool: return "Bool";
		case AnimParamType::Int: return "Int";
		case AnimParamType::Trigger: return "Trigger";
		}
		return "Float";
	}

	const char* ConditionOpLabel(AnimConditionOp op)
	{
		switch (op)
		{
		case AnimConditionOp::Less: return "<";
		case AnimConditionOp::LessOrEqual: return "<=";
		case AnimConditionOp::Greater: return ">";
		case AnimConditionOp::GreaterOrEqual: return ">=";
		case AnimConditionOp::Equal: return "==";
		case AnimConditionOp::NotEqual: return "!=";
		case AnimConditionOp::Triggered: return "Triggered";
		}
		return "Triggered";
	}

	const char* EaseCurveLabel(AnimEaseCurve c)
	{
		return (c == AnimEaseCurve::Linear) ? "Linear" : "SmoothStep";
	}

	const char* FromPoseModeLabel(AnimFromPoseMode m)
	{
		switch (m)
		{
		case AnimFromPoseMode::Freeze: return "Freeze";
		case AnimFromPoseMode::Inertial: return "Inertial";
		case AnimFromPoseMode::StandardBlend: return "StandardBlend";
		}
		return "StandardBlend";
	}

	const char* TimePolicyLabel(AnimTimePolicy p)
	{
		switch (p)
		{
		case AnimTimePolicy::Resume: return "Resume";
		case AnimTimePolicy::Restart: return "Restart";
		case AnimTimePolicy::PhaseAlign: return "PhaseAlign";
		}
		return "Restart";
	}

	std::string MakeUniqueStateName(const AnimationGraph& graph, const std::string& preferred = "State")
	{
		const std::string base = preferred.empty() ? "State" : preferred;
		for (int i = 0; i < 10000; ++i)
		{
			std::string candidate = (i == 0) ? base : std::format("{}_{}", base, i);
			bool exists = false;
			for (const auto& s : graph.states)
			{
				if (s.name == candidate)
				{
					exists = true;
					break;
				}
			}
			if (!exists)
				return candidate;
		}
		return base;
	}

	std::string MakeUniqueParamName(const AnimationGraph& graph)
	{
		for (int i = 0; i < 10000; ++i)
		{
			std::string candidate = (i == 0) ? "Param" : std::format("Param_{}", i);
			bool exists = false;
			for (const auto& p : graph.params)
			{
				if (p.name == candidate)
				{
					exists = true;
					break;
				}
			}
			if (!exists)
				return candidate;
		}
		return "Param";
	}

	void CopyTextToBuf(char* buf, size_t bufSize, const std::string& text)
	{
		std::snprintf(buf, bufSize, "%s", text.c_str());
	}

	const AnimationGraphParam* FindParam(const std::string& name)
	{
		for (const auto& p : s_draft.params)
		{
			if (p.name == name)
				return &p;
		}
		return nullptr;
	}

	// 按参数类型把条件规范到合法运算符：Bool 用 Equal(0/1)，Trigger 用 Triggered，数值用比较运算符。
	void NormalizeConditionForParam(AnimCondition& c, const AnimationGraphParam* param)
	{
		if (!param)
			return;
		switch (param->type)
		{
		case AnimParamType::Bool:
			c.op = AnimConditionOp::Equal;
			c.threshold = c.threshold >= 0.5f ? 1.0f : 0.0f;
			break;
		case AnimParamType::Trigger:
			c.op = AnimConditionOp::Triggered;
			c.threshold = 0.0f;
			break;
		case AnimParamType::Float:
		case AnimParamType::Int:
			if (c.op == AnimConditionOp::Triggered)
				c.op = AnimConditionOp::Greater;
			break;
		}
	}

	int AddStateAt(float worldX, float worldY)
	{
		AnimStateNode node;
		node.name = MakeUniqueStateName(s_draft);
		node.editorPosX = worldX - kNodeWidth * 0.5f;
		node.editorPosY = worldY - kNodeHeight * 0.5f;
		s_draft.states.push_back(std::move(node));
		const int idx = static_cast<int>(s_draft.states.size()) - 1;
		s_selectedState = idx;
		s_selectedTransition = -1;
		s_draft.ResolveIndices();
		s_dirty = true;
		return idx;
	}

	// 从资产浏览器拖入 AnimationClip：在释放位置直接用 clip 名建状态并绑定
	int AddStateFromClip(const AssetMeta* meta, float worldX, float worldY)
	{
		if (!meta || meta->type != AssetType::AnimationClip)
			return -1;
		AnimStateNode node;
		node.name = MakeUniqueStateName(s_draft, meta->name);
		node.clipGuid = meta->guid;
		node.editorPosX = worldX - kNodeWidth * 0.5f;
		node.editorPosY = worldY - kNodeHeight * 0.5f;
		s_draft.states.push_back(std::move(node));
		const int idx = static_cast<int>(s_draft.states.size()) - 1;
		if (s_draft.states.size() == 1)
			s_draft.defaultState = 0; // 空图首节点自动设为入口
		s_selectedState = idx;
		s_selectedTransition = -1;
		s_connectingFrom = -1;
		s_draft.ResolveIndices();
		s_dirty = true;
		return idx;
	}

	void RemoveState(int index)
	{
		if (index < 0 || index >= static_cast<int>(s_draft.states.size()))
			return;

		const uint32_t rm = static_cast<uint32_t>(index);
		s_draft.states.erase(s_draft.states.begin() + index);

		// 删除与该状态关联的迁移边，并修正后续状态下标
		s_draft.transitions.erase(
			std::remove_if(s_draft.transitions.begin(), s_draft.transitions.end(),
				[rm](const AnimTransition& tr) { return tr.from == rm || tr.to == rm; }),
			s_draft.transitions.end());
		for (auto& tr : s_draft.transitions)
		{
			if (tr.from > rm) --tr.from;
			if (tr.to > rm) --tr.to;
		}

		if (s_draft.defaultState == rm)
			s_draft.defaultState = 0;
		else if (s_draft.defaultState > rm)
			--s_draft.defaultState;
		if (s_draft.defaultState >= s_draft.states.size())
			s_draft.defaultState = 0;

		s_selectedState = -1;
		s_selectedTransition = -1;
		s_connectingFrom = -1;
		s_draggingNode = -1;
		s_draft.ResolveIndices();
		s_dirty = true;
	}

	void AddTransition(uint32_t from, uint32_t to)
	{
		if (from >= s_draft.states.size() || to >= s_draft.states.size() || from == to)
			return;
		AnimTransition tr;
		tr.from = from;
		tr.to = to;
		tr.durationMs = 200.0f;
		tr.curve = AnimEaseCurve::SmoothStep;
		tr.fromPoseMode = AnimFromPoseMode::StandardBlend;
		tr.timePolicy = AnimTimePolicy::Restart;
		tr.canInterrupt = true;
		s_draft.transitions.push_back(std::move(tr));
		s_selectedState = -1;
		s_selectedTransition = static_cast<int>(s_draft.transitions.size()) - 1;
		s_draft.ResolveIndices();
		s_dirty = true;
	}

	float DistPointToSegment(const ImVec2& p, const ImVec2& a, const ImVec2& b)
	{
		const float dx = b.x - a.x;
		const float dy = b.y - a.y;
		const float lenSq = dx * dx + dy * dy;
		if (lenSq < 1e-4f)
			return std::hypot(p.x - a.x, p.y - a.y);
		const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / lenSq, 0.0f, 1.0f);
		const float px = a.x + t * dx;
		const float py = a.y + t * dy;
		return std::hypot(p.x - px, p.y - py);
	}

	void DrawParamsPanel()
	{
		ImGui::TextUnformatted("Parameters");
		ImGui::SameLine();
		if (ImGui::SmallButton("+ 添加##AddParam"))
		{
			AnimationGraphParam p;
			p.name = MakeUniqueParamName(s_draft);
			p.type = AnimParamType::Float;
			p.defaultValue = 0.0f;
			s_draft.params.push_back(std::move(p));
			s_draft.ResolveIndices();
			s_dirty = true;
		}
		ImGui::Separator();

		int removeIdx = -1;
		for (int i = 0; i < static_cast<int>(s_draft.params.size()); ++i)
		{
			auto& param = s_draft.params[i];
			ImGui::PushID(i);

			char nameBuf[128] = {};
			CopyTextToBuf(nameBuf, sizeof(nameBuf), param.name);
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 28.0f);
			if (ImGui::InputText("##ParamName", nameBuf, sizeof(nameBuf)))
			{
				const std::string oldName = param.name;
				param.name = nameBuf;
				// 同步更新迁移条件里引用的参数名
				if (oldName != param.name)
				{
					for (auto& tr : s_draft.transitions)
					{
						for (auto& c : tr.conditions)
						{
							if (c.paramName == oldName)
								c.paramName = param.name;
						}
					}
					s_draft.ResolveIndices();
					s_dirty = true;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("X##DelParam", ImVec2(22.0f, 0.0f)))
				removeIdx = i;

			int typeIdx = static_cast<int>(param.type);
			ImGui::SetNextItemWidth(86.0f);
			if (ImGui::Combo("##ParamType", &typeIdx, "Float\0Bool\0Int\0Trigger\0"))
			{
				param.type = static_cast<AnimParamType>(typeIdx);
				param.defaultValue = 0.0f;
				for (auto& tr : s_draft.transitions)
				{
					for (auto& c : tr.conditions)
					{
						if (c.paramName == param.name)
							NormalizeConditionForParam(c, &param);
					}
				}
				s_dirty = true;
			}
			ImGui::SameLine();
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (param.type == AnimParamType::Float)
			{
				if (ImGui::DragFloat("##DefF", &param.defaultValue, 0.05f))
					s_dirty = true;
			}
			else if (param.type == AnimParamType::Int)
			{
				int v = static_cast<int>(std::lround(param.defaultValue));
				if (ImGui::DragInt("##DefI", &v))
				{
					param.defaultValue = static_cast<float>(v);
					s_dirty = true;
				}
			}
			else if (param.type == AnimParamType::Bool)
			{
				bool b = param.defaultValue != 0.0f;
				if (ImGui::Checkbox("默认开##DefB", &b))
				{
					param.defaultValue = b ? 1.0f : 0.0f;
					s_dirty = true;
				}
			}
			else
			{
				ImGui::TextDisabled("一次性触发");
			}

			ImGui::Separator();
			ImGui::PopID();
		}

		if (removeIdx >= 0)
		{
			s_draft.params.erase(s_draft.params.begin() + removeIdx);
			s_draft.ResolveIndices();
			s_dirty = true;
		}
		if (s_draft.params.empty())
			ImGui::TextDisabled("暂无参数\n点击上方「+ 添加」创建");
	}

	void DrawCanvas(AssetDatabase* database)
	{
		if (s_connectingFrom >= 0 && ImGui::IsKeyPressed(ImGuiKey_Escape))
			s_connectingFrom = -1;

		// 顶部工具条
		if (ImGui::Button("+ 新建状态"))
		{
			const float n = static_cast<float>(s_draft.states.size());
			AddStateAt(80.0f + std::fmod(n, 4.0f) * 220.0f + kNodeWidth * 0.5f,
				80.0f + std::floor(n / 4.0f) * 110.0f + kNodeHeight * 0.5f);
		}
		ImGui::SameLine();
		if (s_connectingFrom >= 0)
		{
			if (ImGui::Button("取消连线"))
				s_connectingFrom = -1;
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "请点击目标状态节点…");
		}
		else
		{
			ImGui::BeginDisabled(s_selectedState < 0 || s_selectedState >= static_cast<int>(s_draft.states.size()));
			if (ImGui::Button("创建连线"))
				s_connectingFrom = s_selectedState;
			ImGui::SameLine();
			if (ImGui::Button("设为入口"))
			{
				s_draft.defaultState = static_cast<uint32_t>(s_selectedState);
				s_dirty = true;
			}
			ImGui::EndDisabled();
		}

		ImGui::SameLine();
		const bool canDelete = (s_selectedState >= 0) || (s_selectedTransition >= 0);
		ImGui::BeginDisabled(!canDelete);
		if (ImGui::Button("删除选中"))
		{
			if (s_selectedState >= 0)
				RemoveState(s_selectedState);
			else if (s_selectedTransition >= 0 && s_selectedTransition < static_cast<int>(s_draft.transitions.size()))
			{
				s_draft.transitions.erase(s_draft.transitions.begin() + s_selectedTransition);
				s_selectedTransition = -1;
				s_dirty = true;
			}
		}
		ImGui::EndDisabled();

		ImGui::SameLine();
		ImGui::TextDisabled("Zoom %.0f%%", s_zoom * 100.0f);
		ImGui::SameLine();
		if (ImGui::SmallButton("重置视图"))
		{
			s_zoom = 1.0f;
			s_pan = ImVec2(40.0f, 40.0f);
		}

		// 画布区域
		const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
		ImVec2 canvasSize = ImGui::GetContentRegionAvail();
		canvasSize.x = std::max(100.0f, canvasSize.x);
		canvasSize.y = std::max(100.0f, canvasSize.y);
		const ImVec2 canvasEnd(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y);

		ImDrawList* draw = ImGui::GetWindowDrawList();
		draw->AddRectFilled(canvasPos, canvasEnd, IM_COL32(34, 37, 42, 255));
		draw->AddRect(canvasPos, canvasEnd, IM_COL32(70, 75, 84, 255));

		ImGui::InvisibleButton("##AnimGraphCanvas", canvasSize,
			ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
		const bool canvasHovered = ImGui::IsItemHovered();
		const ImGuiIO& io = ImGui::GetIO();
		const ImVec2 mouse = io.MousePos;

		// 从资产浏览器拖入 AnimationClip，在松开位置自动创建并绑定该 clip 的状态节点
		bool dropPreviewActive = false;
		std::string dropClipPreview;
		if (ImGui::BeginDragDropTarget())
		{
			if (const auto* payload = ImGui::AcceptDragDropPayload(
					"ASSET_GUID",
					ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
			{
				const char* guidData = static_cast<const char*>(payload->Data);
				auto dropped = (guidData && *guidData && database)
					? database->GetAssetMetaByGuid(AssetGUID(guidData)) : nullptr;
				if (dropped && dropped->type == AssetType::AnimationClip)
				{
					dropClipPreview = dropped->name;
					if (payload->IsDelivery())
					{
						const float wx = (mouse.x - canvasPos.x - s_pan.x) / s_zoom;
						const float wy = (mouse.y - canvasPos.y - s_pan.y) / s_zoom;
						AddStateFromClip(dropped.get(), wx, wy);
					}
					else
					{
						dropPreviewActive = true;
					}
				}
			}
			ImGui::EndDragDropTarget();
		}

		// 滚轮以鼠标位置为锚点缩放画布
		if (canvasHovered && std::fabs(io.MouseWheel) > 1e-5f)
		{
			const float oldZoom = s_zoom;
			s_zoom = std::clamp(s_zoom * std::pow(1.12f, io.MouseWheel), kZoomMin, kZoomMax);
			const ImVec2 mouseInCanvas(mouse.x - canvasPos.x, mouse.y - canvasPos.y);
			const float ratio = s_zoom / oldZoom;
			s_pan.x = mouseInCanvas.x - (mouseInCanvas.x - s_pan.x) * ratio;
			s_pan.y = mouseInCanvas.y - (mouseInCanvas.y - s_pan.y) * ratio;
		}

		// 中键或 Alt+左键平移画布
		if (canvasHovered && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)
			|| (io.KeyAlt && ImGui::IsMouseDragging(ImGuiMouseButton_Left))))
		{
			s_pan.x += io.MouseDelta.x;
			s_pan.y += io.MouseDelta.y;
		}

		draw->PushClipRect(canvasPos, canvasEnd, true);

		// 背景网格
		constexpr float kGrid = 32.0f;
		const float grid = kGrid * s_zoom;
		const float ox = std::fmod(s_pan.x, grid);
		const float oy = std::fmod(s_pan.y, grid);
		for (float x = ox; x < canvasSize.x; x += grid)
			draw->AddLine(ImVec2(canvasPos.x + x, canvasPos.y), ImVec2(canvasPos.x + x, canvasEnd.y), IM_COL32(52, 56, 64, 140));
		for (float y = oy; y < canvasSize.y; y += grid)
			draw->AddLine(ImVec2(canvasPos.x, canvasPos.y + y), ImVec2(canvasEnd.x, canvasPos.y + y), IM_COL32(52, 56, 64, 140));

		const auto nodeRect = [&](uint32_t idx) -> std::pair<ImVec2, ImVec2>
			{
				const auto& s = s_draft.states[idx];
				const ImVec2 pMin(canvasPos.x + s_pan.x + s.editorPosX * s_zoom,
					canvasPos.y + s_pan.y + s.editorPosY * s_zoom);
				return { pMin, ImVec2(pMin.x + kNodeWidth * s_zoom, pMin.y + kNodeHeight * s_zoom) };
			};
		const auto nodeCenter = [&](uint32_t idx) -> ImVec2
			{
				const auto [pMin, pMax] = nodeRect(idx);
				return ImVec2((pMin.x + pMax.x) * 0.5f, (pMin.y + pMax.y) * 0.5f);
			};

		// 1) 绘制迁移箭头（先画线，节点盖在上面）
		int hoveredTransition = -1;
		for (int i = 0; i < static_cast<int>(s_draft.transitions.size()); ++i)
		{
			const auto& tr = s_draft.transitions[i];
			if (tr.from >= s_draft.states.size() || tr.to >= s_draft.states.size())
				continue;
			ImVec2 a = nodeCenter(tr.from);
			ImVec2 b = nodeCenter(tr.to);
			ImVec2 d(b.x - a.x, b.y - a.y);
			float len = std::hypot(d.x, d.y);
			if (len < 1.0f) continue;
			ImVec2 dir(d.x / len, d.y / len);
			ImVec2 perp(-dir.y, dir.x);

			// 双向连线轻微错开
			const float perpOffset = 8.0f * s_zoom;
			a.x += perp.x * perpOffset; a.y += perp.y * perpOffset;
			b.x += perp.x * perpOffset; b.y += perp.y * perpOffset;

			// 把箭头收回到目标节点边缘附近
			const float edgePad = 38.0f * s_zoom;
			const ImVec2 start(a.x + dir.x * edgePad, a.y + dir.y * edgePad);
			const ImVec2 end(b.x - dir.x * edgePad, b.y - dir.y * edgePad);
			const ImVec2 mid((start.x + end.x) * 0.5f, (start.y + end.y) * 0.5f);

			const bool isSelected = (i == s_selectedTransition);
			if (canvasHovered && DistPointToSegment(mouse, start, end) < 8.0f)
				hoveredTransition = i;

			const ImU32 lineCol = isSelected
				? IM_COL32(255, 200, 75, 255)
				: (hoveredTransition == i ? IM_COL32(140, 210, 255, 255) : IM_COL32(180, 190, 205, 220));
			draw->AddLine(start, end, lineCol, isSelected ? 3.0f : 2.0f);

			// 箭头三角形
			const float arrowLen = 10.0f;
			const float arrowW = 5.5f;
			const ImVec2 tip = mid;
			const ImVec2 p1(tip.x - dir.x * arrowLen + perp.x * arrowW, tip.y - dir.y * arrowLen + perp.y * arrowW);
			const ImVec2 p2(tip.x - dir.x * arrowLen - perp.x * arrowW, tip.y - dir.y * arrowLen - perp.y * arrowW);
			draw->AddTriangleFilled(tip, p1, p2, lineCol);
		}

		// 正在拉线预览
		if (s_connectingFrom >= 0 && s_connectingFrom < static_cast<int>(s_draft.states.size()))
		{
			draw->AddLine(nodeCenter(static_cast<uint32_t>(s_connectingFrom)), mouse, IM_COL32(255, 210, 80, 220), 2.5f);
		}

		// 2) 绘制状态节点与交互
		int clickedNode = -1;
		int rightClickedNode = -1;
		const bool rightClicked = canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
		const float titleSize = 13.0f * s_zoom;
		const float subSize = 11.0f * s_zoom;
		for (int i = 0; i < static_cast<int>(s_draft.states.size()); ++i)
		{
			auto& st = s_draft.states[i];
			const auto [pMin, pMax] = nodeRect(static_cast<uint32_t>(i));
			const bool isDefault = (static_cast<uint32_t>(i) == s_draft.defaultState);
			const bool isSelected = (i == s_selectedState);
			const bool isHovered = canvasHovered && mouse.x >= pMin.x && mouse.x <= pMax.x && mouse.y >= pMin.y && mouse.y <= pMax.y;

			if (isHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt)
				clickedNode = i;
			if (isHovered && rightClicked)
				rightClickedNode = i;

			const ImU32 bgCol = isDefault ? IM_COL32(78, 56, 36, 255) : IM_COL32(48, 54, 64, 255);
			const ImU32 barCol = isDefault ? IM_COL32(235, 145, 50, 255) : IM_COL32(85, 145, 225, 255);
			const ImU32 borderCol = isSelected ? IM_COL32(255, 215, 95, 255) : (isHovered ? IM_COL32(160, 195, 235, 255) : IM_COL32(95, 102, 114, 255));

			draw->AddRectFilled(pMin, pMax, bgCol, 6.0f * s_zoom);
			draw->AddRectFilled(pMin, ImVec2(pMax.x, pMin.y + 6.0f * s_zoom), barCol, 6.0f * s_zoom, ImDrawFlags_RoundCornersTop);
			draw->AddRect(pMin, pMax, borderCol, 6.0f * s_zoom, 0, (isSelected ? 2.5f : 1.2f) * s_zoom);

			const std::string title = st.name.empty() ? "(Unnamed)" : st.name;
			draw->AddText(nullptr, titleSize, ImVec2(pMin.x + 10.0f * s_zoom, pMin.y + 12.0f * s_zoom), IM_COL32(240, 243, 248, 255), title.c_str());

			std::string clipText = "No Clip";
			if (!st.clipGuid.empty())
			{
				auto clipMeta = database ? database->GetAssetMetaByGuid(st.clipGuid) : nullptr;
				clipText = clipMeta ? clipMeta->name : "Missing Clip";
			}
			draw->AddText(nullptr, subSize, ImVec2(pMin.x + 10.0f * s_zoom, pMin.y + 36.0f * s_zoom),
				st.clipGuid.empty() ? IM_COL32(150, 156, 166, 220) : IM_COL32(165, 215, 175, 255),
				clipText.c_str());

			if (isDefault)
				draw->AddText(nullptr, subSize, ImVec2(pMax.x - 42.0f * s_zoom, pMin.y + 13.0f * s_zoom), IM_COL32(255, 195, 110, 255), "Entry");
		}

		// 处理点击/拖拽状态
		if (clickedNode >= 0)
		{
			if (s_connectingFrom >= 0)
			{
				AddTransition(static_cast<uint32_t>(s_connectingFrom), static_cast<uint32_t>(clickedNode));
				s_connectingFrom = -1;
			}
			else
			{
				s_selectedState = clickedNode;
				s_selectedTransition = -1;
				s_draggingNode = clickedNode;
				const auto [pMin, pMax] = nodeRect(static_cast<uint32_t>(clickedNode));
				s_dragOffset = ImVec2((mouse.x - pMin.x) / s_zoom, (mouse.y - pMin.y) / s_zoom);
			}
		}
		else if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt)
		{
			if (hoveredTransition >= 0)
			{
				s_selectedTransition = hoveredTransition;
				s_selectedState = -1;
				s_connectingFrom = -1;
			}
			else
			{
				s_selectedState = -1;
				s_selectedTransition = -1;
				s_connectingFrom = -1;
			}
		}

		if (s_draggingNode >= 0)
		{
			if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && s_draggingNode < static_cast<int>(s_draft.states.size()))
			{
			auto& st = s_draft.states[s_draggingNode];
			const float nx = (mouse.x - canvasPos.x - s_pan.x) / s_zoom - s_dragOffset.x;
			const float ny = (mouse.y - canvasPos.y - s_pan.y) / s_zoom - s_dragOffset.y;
				if (std::fabs(nx - st.editorPosX) > 0.01f || std::fabs(ny - st.editorPosY) > 0.01f)
				{
					st.editorPosX = nx;
					st.editorPosY = ny;
					s_dirty = true;
				}
			}
			else
			{
				s_draggingNode = -1;
			}
		}

		// 拖入 clip 时的落点预览
		if (dropPreviewActive)
		{
			const ImVec2 ghostMin(mouse.x - kNodeWidth * 0.5f * s_zoom, mouse.y - kNodeHeight * 0.5f * s_zoom);
			const ImVec2 ghostMax(mouse.x + kNodeWidth * 0.5f * s_zoom, mouse.y + kNodeHeight * 0.5f * s_zoom);
			draw->AddRectFilled(ghostMin, ghostMax, IM_COL32(60, 115, 78, 150), 6.0f * s_zoom);
			draw->AddRect(ghostMin, ghostMax, IM_COL32(130, 225, 155, 255), 6.0f * s_zoom, 0, 2.0f * s_zoom);
			const std::string hint = std::format("+ {}", dropClipPreview);
			draw->AddText(nullptr, 13.0f * s_zoom,
				ImVec2(ghostMin.x + 10.0f * s_zoom, ghostMin.y + 20.0f * s_zoom),
				IM_COL32(235, 250, 238, 255), hint.c_str());
		}

		draw->PopClipRect();

		// 3) 右键上下文菜单
		if (rightClicked)
		{
			s_contextNode = rightClickedNode;
			s_contextTransition = (rightClickedNode < 0) ? hoveredTransition : -1;
			s_contextWorldPos = ImVec2((mouse.x - canvasPos.x - s_pan.x) / s_zoom,
				(mouse.y - canvasPos.y - s_pan.y) / s_zoom);
			ImGui::OpenPopup("##AnimGraphContext");
		}
		if (ImGui::BeginPopup("##AnimGraphContext"))
		{
			if (s_contextNode >= 0 && s_contextNode < static_cast<int>(s_draft.states.size()))
			{
				if (ImGui::MenuItem("创建连线"))
				{
					s_connectingFrom = s_contextNode;
					s_selectedState = s_contextNode;
					s_selectedTransition = -1;
				}
				if (ImGui::MenuItem("设为入口"))
				{
					s_draft.defaultState = static_cast<uint32_t>(s_contextNode);
					s_dirty = true;
				}
				ImGui::Separator();
				if (ImGui::MenuItem("删除状态"))
					RemoveState(s_contextNode);
			}
			else if (s_contextTransition >= 0 && s_contextTransition < static_cast<int>(s_draft.transitions.size()))
			{
				if (ImGui::MenuItem("删除此迁移"))
				{
					s_draft.transitions.erase(s_draft.transitions.begin() + s_contextTransition);
					s_selectedTransition = -1;
					s_dirty = true;
				}
			}
			else
			{
				if (ImGui::MenuItem("新建状态"))
					AddStateAt(s_contextWorldPos.x, s_contextWorldPos.y);
				if (ImGui::MenuItem("重置视图"))
				{
					s_zoom = 1.0f;
					s_pan = ImVec2(40.0f, 40.0f);
				}
			}
			ImGui::EndPopup();
		}
	}

	void DrawStateInspector(AssetDatabase* database)
	{
		if (s_selectedState < 0 || s_selectedState >= static_cast<int>(s_draft.states.size()))
			return;

		auto& st = s_draft.states[s_selectedState];
		ImGui::Text("State #%d", s_selectedState);
		ImGui::Separator();

		char nameBuf[128] = {};
		CopyTextToBuf(nameBuf, sizeof(nameBuf), st.name);
		if (ImGui::InputText("Name", nameBuf, sizeof(nameBuf)))
		{
			st.name = nameBuf;
			s_draft.ResolveIndices();
			s_dirty = true;
		}

		// AnimationClip 拖拽槽 + 清除按钮
		auto clipMeta = (!st.clipGuid.empty() && database) ? database->GetAssetMetaByGuid(st.clipGuid) : nullptr;
		const std::string clipLabel = st.clipGuid.empty()
			? "未指定（拖入 AnimationClip）"
			: (clipMeta ? clipMeta->name : std::format("Missing ({})", st.clipGuid));
		const float clearW = ImGui::CalcTextSize("清除").x + ImGui::GetStyle().FramePadding.x * 2.0f;
		const float slotW = std::max(80.0f, ImGui::GetContentRegionAvail().x - clearW - ImGui::GetStyle().ItemSpacing.x);

		ImGui::TextUnformatted("AnimationClip");
		ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		ImGui::Button(std::format("{}##ClipSlot", clipLabel).c_str(), ImVec2(slotW, 0.0f));
		ImGui::PopStyleVar(2);
		if (ImGui::IsItemHovered())
		{
			if (clipMeta)
				ImGui::SetTooltip("%s\n拖入 AnimationClip 资产替换", clipMeta->path.c_str());
			else
				ImGui::SetTooltip("从资产浏览器拖入 AnimationClip 资产");
		}
		if (ImGui::BeginDragDropTarget())
		{
			if (const auto* payload = ImGui::AcceptDragDropPayload("ASSET_GUID"))
			{
				const char* guidData = static_cast<const char*>(payload->Data);
				auto dropped = (guidData && *guidData && database) ? database->GetAssetMetaByGuid(AssetGUID(guidData)) : nullptr;
				if (dropped && dropped->type == AssetType::AnimationClip)
				{
					st.clipGuid = dropped->guid;
					s_dirty = true;
				}
			}
			ImGui::EndDragDropTarget();
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(st.clipGuid.empty());
		if (ImGui::Button("清除##ClearClip", ImVec2(clearW, 0.0f)))
		{
			st.clipGuid.clear();
			s_dirty = true;
		}
		ImGui::EndDisabled();

		if (ImGui::DragFloat("Speed", &st.speed, 0.05f, 0.0f, 10.0f))
			s_dirty = true;
		if (ImGui::InputInt("Loop Count (0=循环)", &st.loopCount))
		{
			st.loopCount = std::max(0, st.loopCount);
			s_dirty = true;
		}

		ImGui::Separator();
		if (static_cast<uint32_t>(s_selectedState) == s_draft.defaultState)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.35f, 1.0f), "当前为默认入口状态 (Entry)");
		}
		else if (ImGui::Button("设为默认入口 (Entry)"))
		{
			s_draft.defaultState = static_cast<uint32_t>(s_selectedState);
			s_dirty = true;
		}

		ImGui::SeparatorText("Outgoing Transitions");
		for (int i = 0; i < static_cast<int>(s_draft.transitions.size()); ++i)
		{
			const auto& tr = s_draft.transitions[i];
			if (tr.from != static_cast<uint32_t>(s_selectedState))
				continue;
			const std::string toName = tr.to < s_draft.states.size() ? s_draft.states[tr.to].name : "?";
			if (ImGui::Selectable(std::format("-> {} ({:.0f}ms)##out_{}", toName, tr.durationMs, i).c_str()))
			{
				s_selectedTransition = i;
				s_selectedState = -1;
			}
		}
	}

	void DrawTransitionInspector()
	{
		if (s_selectedTransition < 0 || s_selectedTransition >= static_cast<int>(s_draft.transitions.size()))
			return;

		auto& tr = s_draft.transitions[s_selectedTransition];
		ImGui::Text("Transition #%d", s_selectedTransition);
		ImGui::Separator();

		const auto stateName = [](uint32_t idx) -> const char*
			{
				return idx < s_draft.states.size() ? s_draft.states[idx].name.c_str() : "?";
			};

		if (ImGui::BeginCombo("From", stateName(tr.from)))
		{
			for (uint32_t i = 0; i < s_draft.states.size(); ++i)
			{
				if (ImGui::Selectable(stateName(i), tr.from == i))
				{
					tr.from = i;
					s_dirty = true;
				}
			}
			ImGui::EndCombo();
		}
		if (ImGui::BeginCombo("To", stateName(tr.to)))
		{
			for (uint32_t i = 0; i < s_draft.states.size(); ++i)
			{
				if (ImGui::Selectable(stateName(i), tr.to == i))
				{
					tr.to = i;
					s_dirty = true;
				}
			}
			ImGui::EndCombo();
		}

		if (ImGui::DragFloat("Duration (ms)", &tr.durationMs, 5.0f, 0.0f, 5000.0f))
			s_dirty = true;

		int curveIdx = static_cast<int>(tr.curve);
		if (ImGui::Combo("Ease Curve", &curveIdx, "Linear\0SmoothStep\0"))
		{
			tr.curve = static_cast<AnimEaseCurve>(curveIdx);
			s_dirty = true;
		}

		int poseModeIdx = static_cast<int>(tr.fromPoseMode);
		if (ImGui::Combo("From Pose Mode", &poseModeIdx, "Freeze\0Inertial\0StandardBlend\0"))
		{
			tr.fromPoseMode = static_cast<AnimFromPoseMode>(poseModeIdx);
			s_dirty = true;
		}

		int timePolicyIdx = static_cast<int>(tr.timePolicy);
		if (ImGui::Combo("Time Policy", &timePolicyIdx, "Resume\0Restart\0PhaseAlign\0"))
		{
			tr.timePolicy = static_cast<AnimTimePolicy>(timePolicyIdx);
			s_dirty = true;
		}

		if (ImGui::Checkbox("Can Interrupt", &tr.canInterrupt))
			s_dirty = true;
		if (ImGui::InputInt("Priority", &tr.priority))
			s_dirty = true;

		if (ImGui::Checkbox("Has Exit Time", &tr.hasExitTime))
			s_dirty = true;
		if (tr.hasExitTime)
		{
			// 滑块拖动 + 右侧数值框直接输入，二者统一钳制在 [0, 1]
			if (ImGui::SliderFloat("Exit Time", &tr.exitTime, 0.0f, 1.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp))
				s_dirty = true;
			ImGui::SameLine();
			ImGui::SetNextItemWidth(90.0f);
			if (ImGui::InputFloat("##ExitTimeInput", &tr.exitTime, 0.01f, 0.1f, "%.3f", ImGuiInputTextFlags_CharsDecimal))
			{
				tr.exitTime = std::clamp(tr.exitTime, 0.0f, 1.0f);
				s_dirty = true;
			}
		}

		ImGui::SeparatorText("Conditions (AND)");
		if (ImGui::Button("+ 添加条件"))
		{
			AnimCondition c;
			if (!s_draft.params.empty())
			{
				c.paramName = s_draft.params[0].name;
				NormalizeConditionForParam(c, &s_draft.params[0]);
			}
			tr.conditions.push_back(std::move(c));
			s_draft.ResolveIndices();
			s_dirty = true;
		}

		int removeCond = -1;
		for (int i = 0; i < static_cast<int>(tr.conditions.size()); ++i)
		{
			auto& c = tr.conditions[i];
			ImGui::PushID(i);

			if (ImGui::BeginCombo("##CondParam", c.paramName.empty() ? "(选参数)" : c.paramName.c_str()))
			{
				for (const auto& p : s_draft.params)
				{
					if (ImGui::Selectable(p.name.c_str(), c.paramName == p.name))
					{
						c.paramName = p.name;
						NormalizeConditionForParam(c, &p);
						s_draft.ResolveIndices();
						s_dirty = true;
					}
				}
				ImGui::EndCombo();
			}

			const AnimationGraphParam* condParam = FindParam(c.paramName);
			if (condParam && condParam->type == AnimParamType::Bool)
			{
				// Bool 参数只提供 True / False，底层仍编码为 Equal + 1/0，与运行时和已有资产兼容
				int boolIdx = (c.threshold >= 0.5f) ? 0 : 1;
				ImGui::SetNextItemWidth(100.0f);
				if (ImGui::Combo("##CondOp", &boolIdx, "True\0False\0"))
				{
					c.op = AnimConditionOp::Equal;
					c.threshold = (boolIdx == 0) ? 1.0f : 0.0f;
					s_dirty = true;
				}
			}
			else if (condParam && condParam->type == AnimParamType::Trigger)
			{
				int dummy = 0;
				ImGui::SetNextItemWidth(100.0f);
				ImGui::BeginDisabled();
				ImGui::Combo("##CondOp", &dummy, "Triggered\0");
				ImGui::EndDisabled();
			}
			else
			{
				int opIdx = (c.op == AnimConditionOp::Triggered)
					? static_cast<int>(AnimConditionOp::Greater)
					: static_cast<int>(c.op);
				ImGui::SetNextItemWidth(100.0f);
				if (ImGui::Combo("##CondOp", &opIdx, "<\0<=\0>\0>=\0==\0!=\0"))
				{
					c.op = static_cast<AnimConditionOp>(opIdx);
					s_dirty = true;
				}
				ImGui::SameLine();
				ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 28.0f);
				if (condParam && condParam->type == AnimParamType::Int)
				{
					int v = static_cast<int>(std::lround(c.threshold));
					if (ImGui::DragInt("##CondVal", &v, 0.5f))
					{
						c.threshold = static_cast<float>(v);
						s_dirty = true;
					}
				}
				else if (ImGui::DragFloat("##CondVal", &c.threshold, 0.05f))
				{
					s_dirty = true;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("X##DelCond", ImVec2(22.0f, 0.0f)))
				removeCond = i;

			ImGui::PopID();
		}
		if (removeCond >= 0)
		{
			tr.conditions.erase(tr.conditions.begin() + removeCond);
			s_dirty = true;
		}

		ImGui::Separator();
		if (ImGui::Button("删除此迁移"))
		{
			s_draft.transitions.erase(s_draft.transitions.begin() + s_selectedTransition);
			s_selectedTransition = -1;
			s_dirty = true;
		}
	}
}

void AnimationGraphEditor::Open(const AssetGUID& guid)
{
	if (guid.empty())
		return;
	if (s_openGuid != guid)
	{
		s_openGuid = guid;
		s_loaded = false;
		s_dirty = false;
		s_confirmClose = false;
		s_saveError.clear();
		s_selectedState = -1;
		s_selectedTransition = -1;
		s_connectingFrom = -1;
		s_draggingNode = -1;
		s_pan = ImVec2(40.0f, 40.0f);
		s_zoom = 1.0f;
	}
	s_open = true;
}

void AnimationGraphEditor::Draw(ProjectManager* projectManager)
{
	if (!s_open || s_openGuid.empty() || !projectManager)
		return;

	auto database = projectManager->GetDatabase();
	auto meta = database ? database->GetAssetMetaByGuid(s_openGuid) : nullptr;
	if (!meta || meta->type != AssetType::AnimationGraph)
	{
		s_open = false;
		s_openGuid.clear();
		return;
	}

	auto asset = std::dynamic_pointer_cast<AnimationGraphAsset>(projectManager->LoadAsset(meta->guid));
	if (!asset)
		return;

	if (!s_loaded)
	{
		s_origin = asset->GetGraph();
		s_draft = s_origin;
		s_loaded = true;
		s_dirty = false;
	}

	auto saveEditor = [&]() -> bool
		{
			s_draft.ResolveIndices();
			asset->SetGraph(s_draft);
			if (!projectManager->SaveAsset(meta->guid))
			{
				s_saveError = "动画状态机资产保存失败";
				return false;
			}
			s_saveError.clear();
			s_origin = s_draft;
			s_dirty = false;
			return true;
		};
	auto closeEditor = [&]()
		{
			s_open = false;
			s_openGuid.clear();
			s_loaded = false;
			s_dirty = false;
			s_confirmClose = false;
			s_draft = s_origin;
		};

	ImGui::SetNextWindowSize(ImVec2(1180.0f, 680.0f), ImGuiCond_FirstUseEver);
	bool open = true;
	if (!ImGui::Begin(std::format("Animation Graph Editor: {}###AnimationGraphEditor", meta->name).c_str(),
		&open, UnsavedChangesPopup::WithDirtyFlag(ImGuiWindowFlags_NoDocking, s_dirty)))
	{
		if (!open)
		{
			if (!s_dirty)
				closeEditor();
			else
				s_confirmClose = true;
		}
		const bool requestClose = s_confirmClose;
		s_confirmClose = false;
		if (UnsavedChangesPopup::Draw("AnimationGraphEditorUnsavedClose", meta->name, requestClose,
			saveEditor, [&]() { s_draft = s_origin; s_dirty = false; }))
			closeEditor();
		ImGui::End();
		return;
	}

	// 点标题栏 X 时 ImGui 会把 open 置 false，但 Begin 本帧仍返回 true，必须在这里检测
	if (!open)
	{
		if (s_dirty)
			s_confirmClose = true;
		else
			closeEditor();
	}

	// Delete 快捷键：删除当前选中的状态或迁移（文本输入 / 弹窗打开时不拦截）
	const ImGuiIO& io = ImGui::GetIO();
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)
		&& !io.WantTextInput
		&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)
		&& ImGui::IsKeyPressed(ImGuiKey_Delete))
	{
		if (s_selectedState >= 0 && s_selectedState < static_cast<int>(s_draft.states.size()))
		{
			RemoveState(s_selectedState);
		}
		else if (s_selectedTransition >= 0 && s_selectedTransition < static_cast<int>(s_draft.transitions.size()))
		{
			s_draft.transitions.erase(s_draft.transitions.begin() + s_selectedTransition);
			s_selectedTransition = -1;
			s_dirty = true;
		}
	}

	const float footerHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y;
	ImGui::BeginChild("AnimGraphEditorBody", ImVec2(0.0f, -footerHeight), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

	if (ImGui::BeginTable("AnimGraphLayout", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Params", ImGuiTableColumnFlags_WidthFixed, 220.0f);
		ImGui::TableSetupColumn("Canvas", ImGuiTableColumnFlags_WidthStretch, 1.0f);
		ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthFixed, 300.0f);

		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::BeginChild("AnimGraphParams", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None);
		DrawParamsPanel();
		ImGui::EndChild();

		ImGui::TableSetColumnIndex(1);
		DrawCanvas(database.get());

		ImGui::TableSetColumnIndex(2);
		ImGui::BeginChild("AnimGraphInspector", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None);
		if (s_selectedState >= 0)
			DrawStateInspector(database.get());
		else if (s_selectedTransition >= 0)
			DrawTransitionInspector();
		else
			ImGui::TextDisabled("从资产浏览器拖入 AnimationClip 可直接建节点。\n\n点击画布中的状态节点或迁移连线\n查看并编辑属性。\n\n滚轮：缩放画布\n中键 / Alt+左键：平移画布\n右键：快捷菜单\nDelete：删除选中\nEsc：取消连线");
		ImGui::EndChild();

		ImGui::EndTable();
	}

	ImGui::EndChild();

	// ---- 底栏：Save / Restore / 状态提示 ----
	ImGui::Separator();
	ImGui::BeginChild("AnimGraphFooter", ImVec2(0.0f, footerHeight), ImGuiChildFlags_None);
	ImGui::BeginDisabled(!s_dirty);
	const bool doSave = ImGui::Button("Save");
	ImGui::SameLine();
	const bool doRestore = ImGui::Button("Restore");
	ImGui::EndDisabled();

	if (doSave)
		saveEditor();
	if (doRestore)
	{
		s_draft = s_origin;
		s_dirty = false;
		s_saveError.clear();
		s_selectedState = -1;
		s_selectedTransition = -1;
		s_connectingFrom = -1;
	}

	ImGui::SameLine();
	if (!s_saveError.empty())
		ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", s_saveError.c_str());
	else if (s_dirty)
		ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.3f, 1.0f), "\xe2\x97\x8f 有未保存的修改");
	else
		ImGui::TextDisabled("已保存");

	const float pathW = ImGui::CalcTextSize(meta->path.c_str()).x;
	ImGui::SameLine(std::max(0.0f, ImGui::GetWindowWidth() - pathW - 12.0f));
	ImGui::TextDisabled("%s", meta->path.c_str());
	ImGui::EndChild();

	const bool requestClose = s_confirmClose;
	s_confirmClose = false;
	if (UnsavedChangesPopup::Draw("AnimationGraphEditorUnsavedClose", meta->name, requestClose,
		saveEditor, [&]() { s_draft = s_origin; s_dirty = false; }))
	{
		closeEditor();
	}
	ImGui::End();
}
