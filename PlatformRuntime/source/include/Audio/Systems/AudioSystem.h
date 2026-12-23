#pragma once

#include "EngineExport.h"
#include "ECSCore/System.h"
#include "Helper/AudioTool.h"
#include "Audio/Components/AudioSource.h"
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

class HY_ENGINE_API AudioSystem :public System
{
public:
	explicit AudioSystem(std::shared_ptr<AudioDevice> audioDevice, std::function<std::shared_ptr<AudioInfo>(const std::string&)> audioResolver = {});
	void SetAudioResolver(std::function<std::shared_ptr<AudioInfo>(const std::string&)> audioResolver);

	// 一次性播放（fire-and-forget）：解析 reference 后立即开播，voice 由设备在播放结束时自动回收。
	// reference 支持资产路径或 GUID（resolver 双解析）；适合 UI 音效、消除音效等短促声音。
	// 循环/BGM 请用 AudioSource 组件 + autoplay（audioGuid 同样支持路径或 GUID）。
	bool PlayOneShot(const std::string& reference, AudioChannelID channel = (AudioChannelID)AudioChannelDef::SoundEffects_Channel, float volume = 1.0f, float pitch = 1.0f);
	virtual void onAttach(World& world) override;
	virtual void onDetach() override;

	virtual void postUpdate(float deltaTime);

private:
	void UpdateAudioSource(std::shared_ptr<AudioDevice>& audioDevice, Entity& entity, AudioSource& audioSource);
	void StopAudio(std::shared_ptr<AudioDevice>& audioDevice, AudioSource& audioSource);
	void PlayAudio(std::shared_ptr<AudioDevice>& audioDevice, Entity& entity, AudioSource& audioSource);
	std::shared_ptr<AudioDevice> m_audioDevice;
	std::function<std::shared_ptr<AudioInfo>(const std::string&)> m_audioResolver;

	// one-shot 句柄跟踪：one-shot 的 voice 不挂在任何 AudioSource 组件上，
	// 场景卸载（onDetach）时必须统一停掉，否则音效会播到自然结束才停。
	// tracker 用 shared_ptr 承载：完成回调在 XAudio2 音频线程触发，可能晚于系统销毁，
	// 捕获 shared_ptr 而非 this 避免悬垂。
	struct OneShotTracker
	{
		std::mutex mutex;
		std::vector<AudioPlayHandle> handles;
	};
	std::shared_ptr<OneShotTracker> m_oneShots = std::make_shared<OneShotTracker>();
};

HY_DECLARE_ECS_TYPE(AudioSystem, "hy.engine.system.Audio");
