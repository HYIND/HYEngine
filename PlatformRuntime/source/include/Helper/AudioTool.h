#pragma once

#include "EngineExport.h"
#include <iostream>
#define XAUDIO2_HELPER_FUNCTIONS
#include <xaudio2.h>
#pragma comment(lib, "xaudio2.lib")

#include <vector>
#include "SafeStl.h"
#include "Coroutine.h"
#include <x3daudio.h>
#include <chrono>


struct Audio3DParams
{
	float pitch = 1.0f;
	// 位置/速度
	X3DAUDIO_VECTOR position;
	X3DAUDIO_VECTOR forward;
	X3DAUDIO_VECTOR up;
	X3DAUDIO_VECTOR velocity;

	// 衰减参数
	float minDistance = 1.0f;
	float maxDistance = 100.0f;
	float rolloffFactor = 1.0f;

	// 方向锥
	float innerAngle = X3DAUDIO_2PI;   // 360度 = 全向
	float innerVolume = 1.0f;
	float innerLPF = 0.0f;
	float innerReverb = 0.708f;
	float outerAngle = X3DAUDIO_2PI;
	float outerVolume = 0.708f;
	float outerLPF = 0.25f;
	float outerReverb = 1.0f;

	float occlusionLPF = 1.0f;

	// 是否启用3D
	bool is3D = false;
};

struct AudioListener {
	X3DAUDIO_VECTOR position;
	X3DAUDIO_VECTOR forward;   // 朝向
	X3DAUDIO_VECTOR up;        // 上方向
	X3DAUDIO_VECTOR velocity;
	float dopplerFactor = 1.0f;
};

class AudioInfo;

using SourceVoiceID = std::string;
using AudioChannelID = uint32_t;

enum class AudioChannelDef : AudioChannelID
{
	BGM_Channel = 0,
	SoundEffects_Channel = 1
};

class HY_ENGINE_API AudioPlayHandle
{
public:
	AudioPlayHandle();

	explicit operator bool() const;
	bool operator==(const AudioPlayHandle& other) const;
	bool operator!=(const AudioPlayHandle& other) const;
	const SourceVoiceID& getId() const;
private:
	friend class AudioDevice;
	explicit AudioPlayHandle(SourceVoiceID id);
	SourceVoiceID id;
};
namespace std {
	template<> struct hash<AudioPlayHandle> {
		size_t operator()(const AudioPlayHandle& handle) const {
			return hash<SourceVoiceID>()(handle.getId());
		}
	};
}

enum class DeviceState {
	Normal,
	Recovering,
	Failed
};

struct SourceVoiceHandle;
class HY_ENGINE_API AudioDevice :public IXAudio2VoiceCallback
{
public:
	AudioDevice();
	~AudioDevice();

	AudioPlayHandle PlayAudio(std::shared_ptr<AudioInfo> audio, AudioChannelID = 0, Audio3DParams audio3DParams = {}, bool looping = false, float volume = 1.0f, float pitch = 1.0f, std::function<void(AudioPlayHandle)> complateCallback = nullptr, uint32_t startSample = 0);
	bool StopAudio(const AudioPlayHandle& handle);
	bool UpdateAudioParameters(const AudioPlayHandle& handle, float volume, float pitch, AudioChannelID channel, const Audio3DParams& params);
	bool SetAudioLooping(const AudioPlayHandle& handle, bool looping, AudioPlayHandle& updatedHandle);
	bool PauseAudio(const AudioPlayHandle& handle);
	bool ResumeAudio(const AudioPlayHandle& handle);
	bool IsPlaying(const AudioPlayHandle& handle) const;
	bool IsPaused(const AudioPlayHandle& handle) const;
	double GetPlaybackSeconds(const AudioPlayHandle& handle) const;
	bool SeekAudio(AudioPlayHandle& handle, std::shared_ptr<AudioInfo> audio, double seconds, float volume = 1.0f);

	bool SetMasterVolumn(float volumn);	//0.f-1.f;

	bool AddChannel(AudioChannelID id);
	bool SetChannelVolumn(AudioChannelID id, float volumn);	//0.f-1.f;

	// 新增3D接口
	void SetListener(const AudioListener& listener);
	void SetSource3DParams(const AudioPlayHandle& handle, const Audio3DParams& params);
	void Update3DAudio();  // 每帧调用，更新所有3D音源

private:
	virtual void OnBufferEnd(void*) override;
	virtual void OnVoiceError(void*, HRESULT) override;

	virtual void OnVoiceProcessingPassStart(UINT32) override {}
	virtual void OnVoiceProcessingPassEnd() override {}
	virtual void OnBufferStart(void*) override {}
	virtual void OnLoopEnd(void*) override {}
	virtual void OnStreamEnd() {};

	bool InitVoiceDevice();
	void RestoreVoiceDevice();

	void CleanUp();

	void Calculate3DEffect(std::shared_ptr<SourceVoiceHandle>& sourceVoiceHandle, IXAudio2SubmixVoice* targetVoice);

private:
	IXAudio2* m_xAudio2;
	IXAudio2MasteringVoice* m_pXAudio2MasteringVoice;
	std::atomic<DeviceState> m_deviceState;
	std::atomic<uint64_t> m_voiceIdCounter{ 0 };
	SafeUnorderedMap<AudioPlayHandle, std::shared_ptr<SourceVoiceHandle>, CoroCriticalSectionLock> m_HandleToSourceVoiceHandle;
	SafeUnorderedMap<AudioChannelID, IXAudio2SubmixVoice*, CoroCriticalSectionLock> m_ChannelIDToSubmixVoice;

	X3DAUDIO_HANDLE _x3DInstance;
	DWORD _channelMask = 0;
	AudioListener _listener;
	bool _listenerDirty = true;
};

class HY_ENGINE_API AudioInfo
{
public:
	AudioInfo();
	~AudioInfo();

	bool LoadAudioFromFile(const std::string& filepath);
	bool LoadAudioFromResource(HINSTANCE hinstance, LPCWSTR resourceType, LPCWSTR resourceName);

	void Cleanup();
	bool Valid() const;
	uint32_t GetSampleRate() const;
	uint16_t GetChannelCount() const;
	uint16_t GetBitsPerSample() const;
	double GetDurationSeconds() const;

private:
	WAVEFORMATEXTENSIBLE _wfx = { 0 };
	XAUDIO2_BUFFER _buffer;

	bool _valid;

	friend class AudioDevice;
};
