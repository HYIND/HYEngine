#include "ParticleEmitterEditor.h"

#include "Project/ProjectManager.h"
#include "Project/AssetDataBase.h"
#include "Project/AssetObject.h"
#include "PropertiesHelper.h"
#include "ParticleEmitterPreview.h"
#include "AssetThumbnails.h"
#include "EditorApp.h"
#include "UnsavedChangesPopup.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace
{
	AssetGUID s_guid;
	bool s_open = false;

	struct Origin
	{
		AssetGUID guid;
		EmitterParams params;
		bool valid = false;
	};
	Origin s_origin;
	bool s_dirty = false;
	bool s_confirmClose = false;
	std::string s_saveError;
}

void ParticleEmitterEditor::Open(const AssetGUID& guid)
{
	if (s_open && s_guid != guid)
		ParticleEmitterPreview::Reset();	// 换了资产，预览世界重开

	const bool isNewSession = !s_open || s_guid != guid;
	s_guid = guid;
	s_open = true;
	if (isNewSession)
	{
		s_origin.valid = false;
		s_dirty = false;
		s_confirmClose = false;
		s_saveError.clear();
	}
}

void ParticleEmitterEditor::Draw(ProjectManager* projectManager)
{
	if (!s_open || !projectManager)
		return;

	auto database = projectManager->GetDatabase();
	auto meta = database ? database->GetAssetMetaByGuid(s_guid) : nullptr;
	if (!meta || meta->type != AssetType::ParticleEmitter)
	{
		s_open = false;
		return;
	}

	auto assetObject = projectManager->LoadAsset(meta->guid);
	auto asset = assetObject ? std::dynamic_pointer_cast<ParticleEmitterAsset>(assetObject) : nullptr;
	if (!asset)
	{
		s_open = false;
		s_origin.valid = false;
		return;
	}

	if (!s_origin.valid || s_origin.guid != meta->guid)
	{
		s_origin.guid = meta->guid;
		s_origin.params.CopyFrom(asset->GetEmitterParams());
		s_origin.valid = true;
		s_dirty = false;
	}

	auto restoreOrigin = [&]()
		{
			if (!s_origin.valid || s_origin.guid != meta->guid)
				return;
			asset->SetEmitterParams(s_origin.params);
			s_dirty = false;
		};

	auto saveEditor = [&]() -> bool
		{
			if (!projectManager->SaveAsset(meta->guid))
			{
				s_saveError = "粒子发射器资产保存失败";
				return false;
			}
			s_saveError.clear();
			s_origin.params.CopyFrom(asset->GetEmitterParams());
			s_dirty = false;
			// 保存后把新参数推给当前场景里已经引用这个资产的实体——和脚本热重载是同一个思路，
			// 不用等重新拖拽才能看到效果。
			if (auto* editorApp = EditorApp::Instance())
				editorApp->Scene().ReloadParticleEmitterAsset(meta->guid, asset->GetEmitterParams());
			return true;
		};
	auto closeEditor = [&]()
		{
			s_open = false;
			s_confirmClose = false;
			s_origin.valid = false;
			ParticleEmitterPreview::Reset();
		};

	bool open = true;
	ImGui::SetNextWindowSize(ImVec2(980.0f, 680.0f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin(std::format("Particle Emitter Editor: {}###ParticleEmitterEditor", meta->name).c_str(),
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
		if (UnsavedChangesPopup::Draw("ParticleEmitterEditorUnsavedClose", meta->name, requestClose,
			saveEditor, [&]() { restoreOrigin(); }))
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

	EmitterParams params = asset->GetEmitterParams();

	const float footerHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2.f;
	ImGui::BeginChild("ParticleEmitterEditorContent", ImVec2(0.f, -footerHeight), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

	const bool wide = ImGui::GetContentRegionAvail().x >= 620.0f;
	if (wide && ImGui::BeginTable("ParticleEmitterEditorLayout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthStretch, 0.42f);
		ImGui::TableSetupColumn("Properties", ImGuiTableColumnFlags_WidthStretch, 0.58f);
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::BeginChild("##PreviewPane", ImVec2(0.f, 0.f));
		{
			const ImVec2 avail = ImGui::GetContentRegionAvail();
			const float side = std::floor(std::clamp(std::min(avail.x, avail.y - 80.0f), 96.0f, 512.0f));
			if (avail.x > side)
				ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::floor((avail.x - side) * 0.5f));
			ParticleEmitterPreview::Draw(params, side);
		}
		ImGui::EndChild();
		ImGui::TableSetColumnIndex(1);
		ImGui::BeginChild("##PropertyPane", ImVec2(0.f, 0.f));
		if (PropertiesHelper::DrawParticleEmitterParams(params, projectManager))
		{
			asset->SetEmitterParams(params);
			s_dirty = true;
		}
		ImGui::EndChild();
		ImGui::EndTable();
	}
	else
	{
		ImGui::BeginChild("##SinglePane", ImVec2(0.f, 0.f));
		const float side = std::floor(std::clamp(ImGui::GetContentRegionAvail().x, 96.0f, 320.0f));
		ParticleEmitterPreview::Draw(params, side);
		ImGui::Spacing();
		if (PropertiesHelper::DrawParticleEmitterParams(params, projectManager))
		{
			asset->SetEmitterParams(params);
			s_dirty = true;
		}
		ImGui::EndChild();
	}

	ImGui::EndChild();

	// ---- 底栏：保存 / 还原 + 未保存提示 + 资产路径 ----
	ImGui::Separator();
	ImGui::BeginChild("ParticleEmitterEditorFooter", ImVec2(0.f, footerHeight), ImGuiChildFlags_None);
	if (open)
	{
		if (!s_dirty)
			ImGui::BeginDisabled();
		const bool save = ImGui::Button("Save");
		ImGui::SameLine();
		const bool restore = ImGui::Button("Restore");
		if (!s_dirty)
			ImGui::EndDisabled();

		if (save)
			saveEditor();
		if (restore)
			restoreOrigin();

		ImGui::SameLine();
		if (!s_saveError.empty())
			ImGui::TextColored(ImVec4(1.f, 0.35f, 0.35f, 1.f), "%s", s_saveError.c_str());
		else if (s_dirty)
			ImGui::TextColored(ImVec4(1.f, 0.78f, 0.3f, 1.f), "\xe2\x97\x8f 有未保存的修改");
		else
			ImGui::TextDisabled("已保存");

		const float pathWidth = ImGui::CalcTextSize(meta->path.c_str()).x;
		ImGui::SameLine();
		const float spare = ImGui::GetContentRegionAvail().x - pathWidth;
		if (spare > 0.0f)
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + spare);
		ImGui::TextDisabled("%s", meta->path.c_str());
	}
	ImGui::EndChild();

	const bool requestClose = s_confirmClose;
	s_confirmClose = false;
	if (UnsavedChangesPopup::Draw("ParticleEmitterEditorUnsavedClose", meta->name, requestClose,
		saveEditor, [&]() { restoreOrigin(); }))
	{
		closeEditor();
	}
	ImGui::End();
}
