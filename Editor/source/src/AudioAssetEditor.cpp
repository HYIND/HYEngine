#include "AudioAssetEditor.h"
#include "stdafx.h"

#include "EditorApp.h"
#include "Project/AssetObject.h"
#include "Project/ProjectManager.h"
#include "Helper/AudioTool.h"
#include <algorithm>
#include <format>

namespace AudioAssetEditor
{
	namespace
	{
		AssetGUID s_guid;
		AudioPlayHandle s_handle;
		std::shared_ptr<AudioInfo> s_audio;
		bool s_open = false;
		bool s_paused = false;
		bool s_scrubbing = false;
		double s_position = 0.0;
		double s_duration = 0.0;
		AudioDevice* s_device = nullptr;

		void StopPreview()
		{
			if (s_handle && s_device)
				s_device->StopAudio(s_handle);
			s_handle = AudioPlayHandle();
			s_paused = false;
			s_scrubbing = false;
			s_position = 0.0;
		}

		std::string FormatTime(double seconds)
		{
			const auto totalSeconds = static_cast<uint32_t>(std::max(seconds, 0.0));
			return std::format("{:02}:{:02}", totalSeconds / 60, totalSeconds % 60);
		}
	}

	void Stop()
	{
		StopPreview();
		s_audio.reset();
		s_guid.clear();
		s_open = false;
		s_device = nullptr;
	}

	void Open(const AssetGUID& guid)
	{
		if (s_guid != guid)
			StopPreview();
		s_guid = guid;
		s_open = true;
	}

	void Draw(ProjectManager* projectManager)
	{
		if (!s_open || !projectManager)
			return;
		auto database = projectManager->GetDatabase();
		auto meta = database ? database->GetAssetMetaByGuid(s_guid) : nullptr;
		if (!meta || meta->type != AssetType::Audio)
		{
			Stop();
			return;
		}
		auto asset = projectManager->LoadAsset(s_guid);
		s_audio = asset && asset->GetType() == AssetType::Audio ? asset->AsAudio() : nullptr;
		auto* app = EditorApp::Instance();
		auto device = app ? app->Runtime().GetAudioDevice() : nullptr;
		if (!s_audio || !s_audio->Valid() || !device)
		{
			bool open = true;
			ImGui::Begin(std::format("音频属性：{}###AudioAssetEditor", meta->name).c_str(), &open);
			ImGui::TextUnformatted("无法加载 WAV 音频或音频设备不可用。");
			ImGui::End();
			s_open = open;
			if (!open)
				Stop();
			return;
		}
		s_device = device.get();
		s_duration = s_audio->GetDurationSeconds();
		if (s_handle && !s_device->IsPlaying(s_handle) && !s_device->IsPaused(s_handle))
		{
			s_position = s_duration;
			s_handle = AudioPlayHandle();
			s_paused = false;
		}
		if (s_handle && !s_scrubbing)
			s_position = std::clamp(s_device->GetPlaybackSeconds(s_handle), 0.0, s_duration);

		bool open = true;
		ImGui::SetNextWindowSize(ImVec2(520.f, 300.f), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin(std::format("音频属性：{}###AudioAssetEditor", meta->name).c_str(), &open))
		{
			ImGui::End();
			s_open = open;
			if (!open)
				Stop();
			return;
		}

		ImGui::TextUnformatted("音频试听");
		ImGui::SameLine();
		ImGui::TextDisabled("%s", s_paused ? "已暂停" : s_handle ? "播放中" : "已停止");
		if (ImGui::BeginTable("AudioMetadata", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_PadOuterX))
		{
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextDisabled("格式");
			ImGui::TextUnformatted("WAV");
			ImGui::TableSetColumnIndex(1);
			ImGui::TextDisabled("采样率 / 声道数");
			ImGui::Text("%u Hz  |  %u 声道", s_audio->GetSampleRate(), s_audio->GetChannelCount());
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextDisabled("位深");
			ImGui::Text("%u bit", s_audio->GetBitsPerSample());
			ImGui::TableSetColumnIndex(1);
			ImGui::TextDisabled("总时长");
			ImGui::TextUnformatted(FormatTime(s_duration).c_str());
			ImGui::EndTable();
		}
		ImGui::TextDisabled("资产路径");
		ImGui::SameLine();
		ImGui::TextWrapped("%s", meta->path.c_str());
		ImGui::Separator();

		float position = static_cast<float>(s_position);
		ImGui::Text("%s / %s", FormatTime(s_position).c_str(), FormatTime(s_duration).c_str());
		ImGui::SetNextItemWidth(-FLT_MIN);
		const bool positionChanged = ImGui::SliderFloat("##AudioPosition", &position, 0.f, static_cast<float>(std::max(s_duration, 0.001)), "");
		if (positionChanged)
		{
			s_position = position;
			s_scrubbing = ImGui::IsItemActive();
		}
		if (s_handle && s_scrubbing && ImGui::IsItemDeactivatedAfterEdit())
		{
			const bool resumeAfterSeek = !s_paused;
			if (s_device->SeekAudio(s_handle, s_audio, s_position))
			{
				s_paused = false;
				if (!resumeAfterSeek)
				{
					s_device->PauseAudio(s_handle);
					s_paused = true;
				}
			}
			s_scrubbing = false;
		}

		ImGui::SetCursorPosX((ImGui::GetWindowWidth() - 172.f) * 0.5f);
		if (ImGui::Button(s_handle ? (s_paused ? "继续播放" : "暂停") : "播放", ImVec2(104.f, 30.f)))
		{
			if (s_handle)
			{
				if (s_paused)
				{
					s_device->ResumeAudio(s_handle);
					s_paused = false;
				}
				else
				{
					s_position = s_device->GetPlaybackSeconds(s_handle);
					s_device->PauseAudio(s_handle);
					s_paused = true;
				}
			}
			else
			{
				if (s_position >= s_duration)
					s_position = 0.0;
				const uint32_t sample = static_cast<uint32_t>(s_position * s_audio->GetSampleRate());
				s_handle = s_device->PlayAudio(s_audio, 0, {}, false, 1.f, 1.f, nullptr, sample);
				s_paused = false;
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("停止", ImVec2(64.f, 30.f)))
			StopPreview();

		ImGui::End();
		s_open = open;
		if (!open)
			Stop();
	}
}
