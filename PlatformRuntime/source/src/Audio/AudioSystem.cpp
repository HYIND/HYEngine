#include "Audio/Systems/AudioSystem.h"
#include "ECSCore/World.h"
#include "Audio/Components/AudioSource.h"
#include "Components/Transform.h"
#include "Helper/Tools.h"
#include <algorithm>
#include <cmath>

static X3DAUDIO_VECTOR GLMToX3DVector(const glm::vec3& vec)
{
	return X3DAUDIO_VECTOR(vec.x, vec.y, -vec.z);
}

static glm::vec3 GetUpDir(const glm::vec3& dir)
{
	if (glm::abs(dir.y) > 0.9999f)
		return (dir.y > 0) ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
	return glm::vec3(0.0f, 1.0f, 0.0f);
}

static Audio3DParams Get3DParams(World& world, Entity& entity, AudioSource& audioSource)
{
	Audio3DParams params;
	params.pitch = audioSource.pitch;
	if (!audioSource.is3D)
	{

		params.is3D = false;
		return params;
	}

	glm::vec3 position;
	glm::quat rotation;
	glm::vec3 scale;
	if (!world.GetWorldTransformNow(entity, position, rotation, scale))
	{
		params.is3D = false;
		return params;
	}

	glm::vec3 dir = Tool::GetDirectionFromRotate(rotation);
	glm::vec3 up = GetUpDir(dir);
	params.position = GLMToX3DVector(position);
	params.forward = GLMToX3DVector(dir);
	params.up = GLMToX3DVector(up);
	params.velocity = GLMToX3DVector(glm::vec3(0.f));

	params.minDistance = audioSource.minDistance;
	params.maxDistance = audioSource.maxDistance;
	params.rolloffFactor = audioSource.rolloffFactor;

	params.innerVolume = audioSource.innerVolume;
	params.innerAngle = Tool::AngleToRadian(audioSource.innerAngle);
	params.innerLPF = audioSource.innerLPF;
	params.innerReverb = audioSource.innerReverb;
	params.outerVolume = audioSource.outerVolume;
	params.outerAngle = Tool::AngleToRadian(audioSource.outerAngle);
	params.outerLPF = audioSource.outerLPF;
	params.outerReverb = audioSource.outerReverb;

	params.occlusionLPF = audioSource.occlusionLPF;

	params.is3D = true;

	return params;
}

AudioSystem::AudioSystem(std::shared_ptr<AudioDevice> audioDevice, std::function<std::shared_ptr<AudioInfo>(const std::string&)> audioResolver)
	: m_audioDevice(std::move(audioDevice)), m_audioResolver(std::move(audioResolver))
{}

void AudioSystem::SetAudioResolver(std::function<std::shared_ptr<AudioInfo>(const std::string&)> audioResolver)
{
	m_audioResolver = std::move(audioResolver);
}

bool AudioSystem::PlayOneShot(const std::string& reference, AudioChannelID channel, float volume, float pitch)
{
	if (!m_audioDevice || !m_audioResolver || reference.empty())
		return false;
	auto info = m_audioResolver(reference);
	if (!info || !info->Valid())
		return false;
	Audio3DParams params;	// 2D 播放：音效无需空间化
	params.is3D = false;

	// 跟踪句柄：完成回调（XAudio2 线程）负责移除，onDetach 负责兜底停止。
	// 捕获 shared_ptr tracker 而非 this——回调可能晚于系统销毁到达。
	auto tracker = m_oneShots;
	auto handle = m_audioDevice->PlayAudio(info, channel, params, false, volume, pitch,
		[tracker](AudioPlayHandle finished)
		{
			std::lock_guard<std::mutex> lock(tracker->mutex);
			auto& handles = tracker->handles;
			handles.erase(std::remove(handles.begin(), handles.end(), finished), handles.end());
		});
	if (handle)
	{
		std::lock_guard<std::mutex> lock(tracker->mutex);
		tracker->handles.push_back(handle);
	}
	return static_cast<bool>(handle);
}

void AudioSystem::onAttach(World& world)
{
	auto audioDevice = m_audioDevice;
	m_world->Subscribe<AudioSystem, EntityDestroyedEvent>(
		[audioDevice = std::move(audioDevice)](const EntityDestroyedEvent& event)-> void
		{
			if (event.entity.hasComponent<AudioSource>())
			{
				if (auto device = audioDevice)
				{
					auto& audioSource = event.entity.getComponent<AudioSource>();
					device->StopAudio(audioSource.status->playHandle);
					audioSource.status->playHandle = AudioPlayHandle();
				}
			}
		}
	);
}

void AudioSystem::onDetach()
{
	if (!m_audioDevice || !m_world)
		return;
	for (auto [entity, audioSource] : m_world->getViewWith<AudioSource>())
		StopAudio(m_audioDevice, audioSource);

	// one-shot voice 不挂组件，上面那轮遍历够不到——统一停掉。
	// 手动 Stop 后完成回调不会再触发（设备端已擦除句柄），所以残留条目在这里清空即可
	{
		std::lock_guard<std::mutex> lock(m_oneShots->mutex);
		for (const auto& handle : m_oneShots->handles)
			m_audioDevice->StopAudio(handle);
		m_oneShots->handles.clear();
	}
}

void AudioSystem::postUpdate(float deltaTime)
{
	auto device = m_audioDevice;
	if (!device)
		return;

	auto entities = m_world->getViewWith<AudioSource>();

	if (m_world->HasMainCameraEntity())
	{
		auto camera = m_world->GetMainCameraEntity();
		glm::vec3 cameraPosition;
		glm::quat cameraRotation;
		glm::vec3 cameraScale;
		if (m_world->GetWorldTransformNow(camera, cameraPosition, cameraRotation, cameraScale))
		{
			glm::vec3 dir = Tool::GetDirectionFromRotate(cameraRotation);
			glm::vec3 up = GetUpDir(dir);

			AudioListener listener;
			listener.position = GLMToX3DVector(cameraPosition);
			listener.forward = GLMToX3DVector(dir);
			listener.up = GLMToX3DVector(up);
			listener.velocity = GLMToX3DVector(glm::vec3(0.f));

			device->SetListener(listener);
		}
	}

	for (auto [entity, audioSource] : entities)
		UpdateAudioSource(device, entity, audioSource);

	device->Update3DAudio();
}

void AudioSystem::UpdateAudioSource(std::shared_ptr<AudioDevice>& audioDevice, Entity& entity, AudioSource& audioSource)
{
	if (!audioSource.audioGuid.empty() && (!audioSource.info || !audioSource.info->Valid()) && m_audioResolver)
		audioSource.info = m_audioResolver(audioSource.audioGuid);
	// 更换资产属于换播放内容：停掉旧 voice、清空进度，随后由 Playing 分支用新资产从头播放。
	// 只改参数/循环时不走这里，当前播放进度得以保留。
	if (audioSource.status->audioChanged.exchange(false, std::memory_order_relaxed))
	{
		if (audioSource.status->playHandle)
			StopAudio(audioDevice, audioSource);
		// 换了资产重新走一遍 autoplay（BGM 换曲后继续自动播）
		audioSource.status->autoplayDone = false;
	}
	if (audioSource.status->parametersChanged.exchange(false, std::memory_order_relaxed) && audioSource.status->playHandle)
	{
		Audio3DParams params = Get3DParams(*m_world, entity, audioSource);
		audioDevice->UpdateAudioParameters(audioSource.status->playHandle, audioSource.volume, audioSource.pitch, audioSource.channel, params);
	}
	if (audioSource.status->loopChanged.exchange(false, std::memory_order_relaxed))
	{
		if (audioSource.status->playHandle)
		{
			AudioPlayHandle updatedHandle;
			const double previousPosition = audioDevice->GetPlaybackSeconds(audioSource.status->playHandle);
			if (audioDevice->SetAudioLooping(audioSource.status->playHandle, audioSource.isLooping, updatedHandle))
			{
				audioSource.status->playHandle = updatedHandle;
				audioSource.status->playbackSeconds.store(previousPosition, std::memory_order_relaxed);
			}
		}
	}
	if (audioSource.info && audioSource.info->Valid())
		audioSource.status->durationSeconds.store(audioSource.info->GetDurationSeconds(), std::memory_order_relaxed);

	// ===== autoplay：世界开始运行（isRunning）且资产就绪时自动开播（一次性）=====
	// 必须 isRunning：编辑器停止播放会用快照重建编辑世界并跑一帧 world.update，
	// 若不设此门槛，快照里 autoplay=true / autoplayDone=false 的 BGM 会在编辑模式
	// 重新开播且无人能停（XAudio2 voice 启动后自主发声）。手动的 Stop 不受影响。
	// 手动 Stop 后不再自动重播（autoplayDone 已置位）；换资产时由 audioChanged 分支重置。
	// needsUpdate 时先让本帧处理完待决状态（可能是刚下的 Stop），autoplay 顺延到下一帧，避免抢跑
	if (audioSource.autoplay && m_world->isRunning() && !audioSource.status->autoplayDone
		&& !audioSource.status->needsUpdate
		&& audioSource.info && audioSource.info->Valid())
	{
		audioSource.status->autoplayDone = true;
		audioSource.status->state = AudioState::Playing;
		audioSource.status->needsUpdate = true;
	}

	// ===== 处理播放状态变化 =====
	if (audioSource.status->needsUpdate) {
		switch (audioSource.status->state)
		{
		case AudioState::Playing:
			break;
		case AudioState::Stopped:
		{
			if (audioSource.status->playHandle)
				StopAudio(audioDevice, audioSource);
			break;
		}
		case AudioState::Complete:
		{
			if (audioSource.isLooping)
				PlayAudio(audioDevice, entity, audioSource);
			break;
		}
		break;
		}
		audioSource.status->needsUpdate = false;
	}
	if (audioSource.status->state == AudioState::Playing && !audioSource.status->playHandle)
		PlayAudio(audioDevice, entity, audioSource);
	if (audioSource.status->playHandle)
	{
		double playbackSeconds = audioDevice->GetPlaybackSeconds(audioSource.status->playHandle);
		const double durationSeconds = audioSource.status->durationSeconds.load(std::memory_order_relaxed);
		if (audioSource.isLooping && durationSeconds > 0.0)
			playbackSeconds = std::fmod(playbackSeconds, durationSeconds);
		audioSource.status->playbackSeconds.store(std::clamp(playbackSeconds, 0.0, durationSeconds), std::memory_order_relaxed);
	}
	else if (audioSource.status->state == AudioState::Complete)
		audioSource.status->playbackSeconds.store(audioSource.status->durationSeconds.load(std::memory_order_relaxed), std::memory_order_relaxed);
	else if (audioSource.status->state == AudioState::Stopped)
		audioSource.status->playbackSeconds.store(0.0, std::memory_order_relaxed);

	// ===== 2. 计算3D参数 (如果正在播放) =====
	if (audioSource.is3D && audioSource.status->state == AudioState::Playing && audioSource.status->playHandle)
	{
		Audio3DParams params = Get3DParams(*m_world, entity, audioSource);
		audioDevice->SetSource3DParams(audioSource.status->playHandle, params);
	}
}

void AudioSystem::StopAudio(std::shared_ptr<AudioDevice>& audioDevice, AudioSource& audioSource)
{
	audioDevice->StopAudio(audioSource.status->playHandle);
	audioSource.status->playHandle = AudioPlayHandle();
	audioSource.status->playbackSeconds.store(0.0, std::memory_order_relaxed);
}

void AudioSystem::PlayAudio(std::shared_ptr<AudioDevice>& audioDevice, Entity& entity, AudioSource& audioSource)
{
	if (!audioSource.info || !audioSource.info->Valid())
		return;
	Audio3DParams params = Get3DParams(*m_world, entity, audioSource);
	audioSource.status->playbackSeconds.store(0.0, std::memory_order_relaxed);
	audioSource.status->durationSeconds.store(audioSource.info->GetDurationSeconds(), std::memory_order_relaxed);
	audioSource.status->playHandle = audioDevice->PlayAudio(audioSource.info, audioSource.channel, params, audioSource.isLooping, audioSource.volume, audioSource.pitch, [status = audioSource.status](AudioPlayHandle handle)->void {
		status->playHandle = AudioPlayHandle();
		status->state = AudioState::Complete;
		status->needsUpdate = true;
		});
}

