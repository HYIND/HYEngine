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

static Audio3DParams Get3DParams(Entity& entity, AudioSource& audioSource)
{
	Audio3DParams params;
	params.pitch = audioSource.pitch;
	if (!audioSource.is3D)
	{

		params.is3D = false;
		return params;
	}

	auto* trans = entity.tryGetComponent<Transform>();
	if (!trans)
	{
		params.is3D = false;
		return params;
	}

	glm::vec3 dir = Tool::GetDirectionFromRotate(trans->rotation);
	glm::vec3 up = GetUpDir(dir);
	params.position = GLMToX3DVector(trans->position);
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
		if (auto* trans = camera.tryGetComponent<Transform>())
		{
			glm::vec3 dir = Tool::GetDirectionFromRotate(trans->rotation);
			glm::vec3 up = GetUpDir(dir);

			AudioListener listener;
			listener.position = GLMToX3DVector(trans->position);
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
	}
	if (audioSource.status->parametersChanged.exchange(false, std::memory_order_relaxed) && audioSource.status->playHandle)
	{
		Audio3DParams params = Get3DParams(entity, audioSource);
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
		Audio3DParams params = Get3DParams(entity, audioSource);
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
	Audio3DParams params = Get3DParams(entity, audioSource);
	audioSource.status->playbackSeconds.store(0.0, std::memory_order_relaxed);
	audioSource.status->durationSeconds.store(audioSource.info->GetDurationSeconds(), std::memory_order_relaxed);
	audioSource.status->playHandle = audioDevice->PlayAudio(audioSource.info, audioSource.channel, params, audioSource.isLooping, audioSource.volume, audioSource.pitch, [status = audioSource.status](AudioPlayHandle handle)->void {
		status->playHandle = AudioPlayHandle();
		status->state = AudioState::Complete;
		status->needsUpdate = true;
		});
}

