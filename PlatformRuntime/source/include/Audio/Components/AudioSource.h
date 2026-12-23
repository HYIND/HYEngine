#pragma once

#include "EngineExport.h"
#include "ECSCore/IComponent.h"
#include "Helper/AudioTool.h"
#include <atomic>
#include <utility>

enum class AudioState {
	Stopped,    // 停止
	Playing,    // 播放中
	Complete	// 已完成
};

struct AudioStatusProxy {
	AudioState state = AudioState::Stopped;
	AudioPlayHandle playHandle;
	bool needsUpdate = false;
	std::atomic<bool> audioChanged{ false };
	std::atomic<bool> loopChanged{ false };
	std::atomic<bool> parametersChanged{ false };
	std::atomic<double> playbackSeconds{ 0.0 };
	std::atomic<double> durationSeconds{ 0.0 };
	// autoplay 一次性触发标记：只在主线程（AudioSystem::postUpdate）读写，不需要原子。
	// 手动 Stop 后不再自动重播；更换资产时由 AudioSystem 重置，新资产重新自动开播。
	bool autoplayDone = false;
};

struct HY_ENGINE_API AudioSource : public IComponent
{
	// ========== 音频属性 ==========
	std::string audioGuid;	// 音频资产引用：资产路径或 GUID 均可（AudioSystem 的 resolver 双解析）
	std::shared_ptr<AudioInfo> info;
	bool isLooping = false;
	bool autoplay = false;	// 场景加载后资产就绪即自动播放（BGM 场景用）
	AudioChannelID channel = (AudioChannelID)AudioChannelDef::SoundEffects_Channel;

	float volume = 1.0f;
	float pitch = 1.0f;
	bool is3D = true;

	// ========== 3D参数 ==========
	float minDistance = 1.0f;
	float maxDistance = 100.f;     // 用于距离曲线缩放
	float rolloffFactor = 1.0f;

	// 方向锥
	float innerAngle = 360.f;   // 360度 = 全向
	float innerVolume = 1.0f;	// 内锥音量
	float innerLPF = 0.0f;		// 内锥低通滤波，使声音变沉闷
	float innerReverb = 0.708f;	// 内锥混响
	float outerAngle = 360.f;
	float outerVolume = 0.708f;
	float outerLPF = 0.25f;
	float outerReverb = 1.0f;

	// ========== 遮挡 ==========
	float occlusionLPF = 1.0f;      // 1.0=无遮挡, 0.0=完全遮挡

	// ========== 音频状态 ==========
	std::shared_ptr<AudioStatusProxy> status = std::make_shared<AudioStatusProxy>();

	AudioSource() {}
	AudioSource(std::shared_ptr<AudioInfo> audioinfo) :info(audioinfo) {}

	AudioSource(const AudioSource& other) { CopyFrom(other); }
	AudioSource(AudioSource&& other) noexcept { MoveFrom(other); }
	AudioSource& operator=(const AudioSource& other)
	{
		if (this != &other)
			CopyFrom(other);
		return *this;
	}
	AudioSource& operator=(AudioSource&& other) noexcept
	{
		if (this != &other)
			MoveFrom(other);
		return *this;
	}

	void Play() { status->state = AudioState::Playing; status->needsUpdate = true; }
	void Stop() { status->state = AudioState::Stopped; status->needsUpdate = true; }
	bool IsPlaying() const { return status->state == AudioState::Playing; }

private:
	void MoveFrom(AudioSource& other) noexcept
	{
		audioGuid = std::move(other.audioGuid);
		info = std::move(other.info);
		isLooping = other.isLooping;
		autoplay = other.autoplay;
		channel = other.channel;

		volume = other.volume;
		pitch = other.pitch;
		is3D = other.is3D;

		minDistance = other.minDistance;
		maxDistance = other.maxDistance;
		rolloffFactor = other.rolloffFactor;

		innerAngle = other.innerAngle;
		innerVolume = other.innerVolume;
		innerLPF = other.innerLPF;
		innerReverb = other.innerReverb;
		outerAngle = other.outerAngle;
		outerVolume = other.outerVolume;
		outerLPF = other.outerLPF;
		outerReverb = other.outerReverb;
		occlusionLPF = other.occlusionLPF;

		status = std::move(other.status);
	}

	void CopyFrom(const AudioSource& other)
	{
		audioGuid = other.audioGuid;
		info = other.info;
		isLooping = other.isLooping;
		autoplay = other.autoplay;
		channel = other.channel;

		volume = other.volume;
		pitch = other.pitch;
		is3D = other.is3D;

		minDistance = other.minDistance;
		maxDistance = other.maxDistance;
		rolloffFactor = other.rolloffFactor;

		innerAngle = other.innerAngle;
		innerVolume = other.innerVolume;
		innerLPF = other.innerLPF;
		innerReverb = other.innerReverb;
		outerAngle = other.outerAngle;
		outerVolume = other.outerVolume;
		outerLPF = other.outerLPF;
		outerReverb = other.outerReverb;
		occlusionLPF = other.occlusionLPF;

		// 复制出的实体应是"同配置、未播放"：状态回到 Stopped，
		// 不继承 playHandle / needsUpdate / 三个变更标志，只带过来资产时长。
		status = std::make_shared<AudioStatusProxy>();
		const double duration = other.status
			? other.status->durationSeconds.load(std::memory_order_relaxed)
			: 0.0;
		status->durationSeconds.store(duration, std::memory_order_relaxed);
	}
};

HY_DECLARE_ECS_TYPE(AudioSource, "hy.engine.component.AudioSource");
