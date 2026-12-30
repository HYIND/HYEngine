#pragma once

#include "imgui.h"

#include <functional>
#include <string>

// 资产编辑器关闭前「是否保存」确认弹窗的共用实现。
// 各编辑器点窗口 X 时若存在未保存改动，不立即关闭，而是保持窗口打开并弹出这个 modal：
//   保存   -> 调用 onSave()，成功才返回 true（调用方再真正关闭）
//   不保存 -> 调用 onDiscard() 丢弃未保存改动，返回 true
//   取消   -> 返回 false，窗口继续打开
namespace UnsavedChangesPopup
{
	// 有未保存改动时在标题旁显示圆点；docking 标签下点击 X 也不会被直接假定关闭
	inline ImGuiWindowFlags WithDirtyFlag(ImGuiWindowFlags flags, bool dirty)
	{
		return dirty ? (flags | ImGuiWindowFlags_UnsavedDocument) : flags;
	}

	// 在每个编辑器窗口的 ImGui::End() 之前调用，popupId 必须是该编辑器专用 ID。
	// requestClose 只应在「本帧检测到点击关闭且 dirty」的那一帧为 true，调用方随后清零。
	// 返回 true 表示用户已确认关闭（保存成功或选择不保存），由调用方执行真正的关闭清理。
	inline bool Draw(const char* popupId, const std::string& assetName,
		bool requestClose,
		const std::function<bool()>& onSave,
		const std::function<void()>& onDiscard)
	{
		if (requestClose)
			ImGui::OpenPopup(popupId);

		bool confirmed = false;
		if (ImGui::BeginPopupModal(popupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("%s 有未保存的修改，是否保存？", assetName.c_str());
			ImGui::Separator();
			if (ImGui::Button("保存", ImVec2(88.0f, 0.0f)))
			{
				if (onSave())
				{
					ImGui::CloseCurrentPopup();
					confirmed = true;
				}
			}
			ImGui::SameLine();
			if (ImGui::Button("不保存", ImVec2(88.0f, 0.0f)))
			{
				onDiscard();
				ImGui::CloseCurrentPopup();
				confirmed = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("取消", ImVec2(88.0f, 0.0f)))
				ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
		}
		return confirmed;
	}
}
