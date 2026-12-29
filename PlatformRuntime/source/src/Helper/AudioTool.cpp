#include "Helper/AudioTool.h"
#include "Net/Helper/Buffer.h"
#include "Helper/Tools.h"
#include <algorithm>

#define fourccRIFF 'FFIR'
#define fourccDATA 'atad'
#define fourccFMT ' tmf'
#define fourccWAVE 'EVAW'
#define fourccXWMA 'AMWX'
#define fourccDPDS 'sdpd'

HRESULT FindChunk(Buffer& buf, DWORD fourcc, DWORD& dwChunkSize, DWORD& dwChunkDataPosition)
{
	dwChunkSize = 0;
	dwChunkDataPosition = 0;

	const uint64_t fileSize = buf.Length();
	if (fileSize < 12)
		return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);

	uint64_t limit = fileSize; // 当前 RIFF 容器末尾（仅在该容器内遍历子块）
	buf.Seek(0);

	DWORD dwChunkType = 0;
	DWORD dwChunkDataSize = 0;

	while (true)
	{
		const uint64_t chunkHeaderPos = buf.Position();
		if (chunkHeaderPos + 8 > limit)
			return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);

		if (buf.Read(&dwChunkType, sizeof(DWORD)) != sizeof(DWORD)
			|| buf.Read(&dwChunkDataSize, sizeof(DWORD)) != sizeof(DWORD))
			return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);

		const uint64_t dataPos = chunkHeaderPos + 8;

		if (dwChunkType == fourccRIFF)
		{
			// RIFF 是容器：其数据开头 4 字节是 Form Type（WAVE / XWMA ...），
			// 其余数据就是内部的子块（fmt / data / LIST ...），不能整块跳过
			if (dwChunkDataSize < sizeof(DWORD) || dataPos + sizeof(DWORD) > limit)
				return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);

			if (fourcc == fourccRIFF)
			{
				dwChunkSize = sizeof(DWORD);
				dwChunkDataPosition = static_cast<DWORD>(dataPos);
				return S_OK;
			}

			// 限制在 RIFF 声明的范围内遍历子块（声明大小异常偏大时以文件实际长度为准）
			limit = std::min<uint64_t>(fileSize, dataPos + dwChunkDataSize);
			const uint64_t next = dataPos + sizeof(DWORD);
			if (next > limit || buf.Seek(next) != next)
				return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
			continue;
		}

		if (dwChunkType == fourcc)
		{
			dwChunkSize = dwChunkDataSize;
			dwChunkDataPosition = static_cast<DWORD>(dataPos);
			return S_OK;
		}

		// 跳过非目标块：RIFF 规范要求奇数长度块后面补 1 字节对齐填充，否则后续块会错位
		const uint64_t next = dataPos + dwChunkDataSize + (dwChunkDataSize & 1u);
		if (next > limit)
			return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
		if (buf.Seek(next) != next)
			return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
	}
}

HRESULT ReadChunkData(Buffer& buf, void* buffer, DWORD buffersize, DWORD bufferoffset)
{
	if (!buffer && buffersize != 0)
		return E_POINTER;
	if (static_cast<uint64_t>(bufferoffset) + buffersize > buf.Length())
		return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
	if (bufferoffset != buf.Seek(bufferoffset))
		return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
	if (buf.Read(buffer, buffersize) != buffersize)
		return HRESULT_FROM_WIN32(ERROR_BAD_FORMAT);
	return S_OK;
}

namespace
{
	// 解析整份 WAV 内存数据：成功时输出格式与 PCM 数据缓冲（outBuffer.pAudioData 由调用方负责 delete[]）
	bool ParseWavBuffer(Buffer& buf, WAVEFORMATEXTENSIBLE& outWfx, XAUDIO2_BUFFER& outBuffer)
	{
		outWfx = {};
		outBuffer = {};

		DWORD chunkSize = 0;
		DWORD chunkPos = 0;

		// RIFF 头 + Form Type 必须是 WAVE
		if (FAILED(FindChunk(buf, fourccRIFF, chunkSize, chunkPos)) || chunkSize < sizeof(DWORD))
			return false;
		DWORD fileType = 0;
		if (FAILED(ReadChunkData(buf, &fileType, sizeof(DWORD), chunkPos)) || fileType != fourccWAVE)
			return false;

		// fmt 块：兼容 16 / 18 / 40 字节（PCM、WAVEFORMATEX、WAVEFORMATEXTENSIBLE）
		// 注意：标准 PCM 的 fmt 块只有 16 字节，sizeof(WAVEFORMATEX) 因含 cbSize 为 18，不能拿它做下限
		constexpr DWORD kMinFmtChunkSize = 16;
		if (FAILED(FindChunk(buf, fourccFMT, chunkSize, chunkPos)) || chunkSize < kMinFmtChunkSize)
			return false;
		WAVEFORMATEXTENSIBLE wfx = {};
		const DWORD wfxSize = std::min<DWORD>(chunkSize, static_cast<DWORD>(sizeof(WAVEFORMATEXTENSIBLE)));
		if (FAILED(ReadChunkData(buf, &wfx, wfxSize, chunkPos)))
			return false;
		if (wfx.Format.wFormatTag == 0 || wfx.Format.nChannels == 0 || wfx.Format.nSamplesPerSec == 0 || wfx.Format.nBlockAlign == 0)
			return false;

		// data 块：只取整帧数据，避免尾部不完整帧导致 XAudio2 拒绝
		if (FAILED(FindChunk(buf, fourccDATA, chunkSize, chunkPos)) || chunkSize < wfx.Format.nBlockAlign)
			return false;
		if (static_cast<uint64_t>(chunkPos) + chunkSize > buf.Length())
			return false;
		BYTE* pDataBuffer = new BYTE[chunkSize];
		if (FAILED(ReadChunkData(buf, pDataBuffer, chunkSize, chunkPos)))
		{
			delete[] pDataBuffer;
			return false;
		}
		
		const DWORD usableBytes = chunkSize - (chunkSize % wfx.Format.nBlockAlign);
		outWfx = wfx;
		outBuffer.AudioBytes = usableBytes;
		outBuffer.pAudioData = pDataBuffer;
		outBuffer.Flags = XAUDIO2_END_OF_STREAM;
		return true;
	}
}

void GetChannelName(DWORD channelMask, std::vector<std::string>& channelName)
{
	channelName.clear();
	if (channelMask & SPEAKER_FRONT_LEFT) channelName.push_back("SPEAKER_FRONT_LEFT");
	if (channelMask & SPEAKER_FRONT_RIGHT)channelName.push_back("SPEAKER_FRONT_RIGHT");
	if (channelMask & SPEAKER_FRONT_CENTER) channelName.push_back("SPEAKER_FRONT_CENTER");
	if (channelMask & SPEAKER_LOW_FREQUENCY) channelName.push_back("SPEAKER_LOW_FREQUENCY");
	if (channelMask & SPEAKER_BACK_LEFT) channelName.push_back("SPEAKER_BACK_LEFT");
	if (channelMask & SPEAKER_BACK_RIGHT) channelName.push_back("SPEAKER_BACK_RIGHT");
	if (channelMask & SPEAKER_FRONT_LEFT_OF_CENTER) channelName.push_back("SPEAKER_FRONT_LEFT_OF_CENTER");
	if (channelMask & SPEAKER_FRONT_RIGHT_OF_CENTER) channelName.push_back("SPEAKER_FRONT_RIGHT_OF_CENTER");
	if (channelMask & SPEAKER_BACK_CENTER)channelName.push_back("SPEAKER_BACK_CENTER");
	if (channelMask & SPEAKER_SIDE_LEFT) channelName.push_back("SPEAKER_SIDE_LEFT");
	if (channelMask & SPEAKER_SIDE_RIGHT)channelName.push_back("SPEAKER_SIDE_RIGHT");
	if (channelMask & SPEAKER_TOP_CENTER) channelName.push_back("SPEAKER_TOP_CENTER");
	if (channelMask & SPEAKER_TOP_FRONT_LEFT)channelName.push_back("SPEAKER_TOP_FRONT_LEFT");
	if (channelMask & SPEAKER_TOP_FRONT_CENTER) channelName.push_back("SPEAKER_TOP_FRONT_CENTER");
	if (channelMask & SPEAKER_TOP_FRONT_RIGHT) channelName.push_back("SPEAKER_TOP_FRONT_RIGHT");
	if (channelMask & SPEAKER_TOP_BACK_LEFT) channelName.push_back("SPEAKER_TOP_BACK_LEFT");
	if (channelMask & SPEAKER_TOP_BACK_CENTER) channelName.push_back("SPEAKER_TOP_BACK_CENTER");
	if (channelMask & SPEAKER_TOP_BACK_RIGHT) channelName.push_back("SPEAKER_TOP_BACK_RIGHT");
}

void GetChannelCount(DWORD channelMask, UINT32& channelCount)
{
	UINT32 dstChannelCount = 0;
	if (channelMask & SPEAKER_FRONT_LEFT) dstChannelCount++;
	if (channelMask & SPEAKER_FRONT_RIGHT) dstChannelCount++;
	if (channelMask & SPEAKER_FRONT_CENTER) dstChannelCount++;
	if (channelMask & SPEAKER_LOW_FREQUENCY) dstChannelCount++;
	if (channelMask & SPEAKER_BACK_LEFT) dstChannelCount++;
	if (channelMask & SPEAKER_BACK_RIGHT) dstChannelCount++;
	if (channelMask & SPEAKER_FRONT_LEFT_OF_CENTER) dstChannelCount++;
	if (channelMask & SPEAKER_FRONT_RIGHT_OF_CENTER) dstChannelCount++;
	if (channelMask & SPEAKER_BACK_CENTER) dstChannelCount++;
	if (channelMask & SPEAKER_SIDE_LEFT) dstChannelCount++;
	if (channelMask & SPEAKER_SIDE_RIGHT) dstChannelCount++;
	if (channelMask & SPEAKER_TOP_CENTER) dstChannelCount++;
	if (channelMask & SPEAKER_TOP_FRONT_LEFT) dstChannelCount++;
	if (channelMask & SPEAKER_TOP_FRONT_CENTER) dstChannelCount++;
	if (channelMask & SPEAKER_TOP_FRONT_RIGHT) dstChannelCount++;
	if (channelMask & SPEAKER_TOP_BACK_LEFT) dstChannelCount++;
	if (channelMask & SPEAKER_TOP_BACK_CENTER) dstChannelCount++;
	if (channelMask & SPEAKER_TOP_BACK_RIGHT) dstChannelCount++;

	channelCount = dstChannelCount;
}

void GetChannelAzimuthsFromWFX(WAVEFORMATEXTENSIBLE& wfx, UINT32& channel, std::vector<float>& azimuths)
{
	// 把角度转换为向前开始顺时针方向的方位角
	static auto AngleToAzimuth = [](float angle)->float
		{
			return fmod((fmod(angle, 360.f) + 360.f), 360.f) / 360.f * X3DAUDIO_PI;
		};


	channel = wfx.Format.nChannels;

	if (channel <= 1)
	{
		azimuths.resize(1, 0.0f);
		return;
	}

	// 先尝试从 WAVEFORMATEXTENSIBLE 获取 mask
	if (wfx.Format.cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX) && wfx.dwChannelMask != 0)
	{
		azimuths.clear();
		if (wfx.dwChannelMask & SPEAKER_FRONT_LEFT) azimuths.push_back(AngleToAzimuth(-45.f));
		if (wfx.dwChannelMask & SPEAKER_FRONT_RIGHT) azimuths.push_back(AngleToAzimuth(45.f));
		if (wfx.dwChannelMask & SPEAKER_FRONT_CENTER) azimuths.push_back(0.f);
		if (wfx.dwChannelMask & SPEAKER_LOW_FREQUENCY) azimuths.push_back(X3DAUDIO_2PI);
		if (wfx.dwChannelMask & SPEAKER_BACK_LEFT) azimuths.push_back(-135.f);
		if (wfx.dwChannelMask & SPEAKER_BACK_RIGHT) azimuths.push_back(135.f);
		if (wfx.dwChannelMask & SPEAKER_FRONT_LEFT_OF_CENTER) azimuths.push_back(AngleToAzimuth(-22.5f));
		if (wfx.dwChannelMask & SPEAKER_FRONT_RIGHT_OF_CENTER) azimuths.push_back(AngleToAzimuth(22.5f));
		if (wfx.dwChannelMask & SPEAKER_BACK_CENTER)  azimuths.push_back(AngleToAzimuth(180.f));
		if (wfx.dwChannelMask & SPEAKER_SIDE_LEFT) azimuths.push_back(AngleToAzimuth(-90.f));
		if (wfx.dwChannelMask & SPEAKER_SIDE_RIGHT) azimuths.push_back(AngleToAzimuth(90.f));
		if (wfx.dwChannelMask & SPEAKER_TOP_CENTER) azimuths.push_back(AngleToAzimuth(0.f));
		if (wfx.dwChannelMask & SPEAKER_TOP_FRONT_LEFT) azimuths.push_back(AngleToAzimuth(-45.f));
		if (wfx.dwChannelMask & SPEAKER_TOP_FRONT_CENTER) azimuths.push_back(AngleToAzimuth(0.f));
		if (wfx.dwChannelMask & SPEAKER_TOP_FRONT_RIGHT) azimuths.push_back(AngleToAzimuth(45.f));
		if (wfx.dwChannelMask & SPEAKER_TOP_BACK_LEFT) azimuths.push_back(AngleToAzimuth(-135.f));
		if (wfx.dwChannelMask & SPEAKER_TOP_BACK_CENTER) azimuths.push_back(AngleToAzimuth(180.f));
		if (wfx.dwChannelMask & SPEAKER_TOP_BACK_RIGHT) azimuths.push_back(AngleToAzimuth(135.f));
	}
	else
	{
		switch (wfx.Format.nChannels)
		{
		case 1:
			azimuths = { 0.0f };
			break;
		case 2:
			//azimuths = { 0.0f, 0.0f }; // 退化为点声源
			azimuths = { AngleToAzimuth(-45.f), AngleToAzimuth(45.f) }; // 保留立体声
			break;
		case 6:
			// 5.1 的默认顺序：C, FL, FR, BL, BR, LFE
			azimuths = { 0.0f, AngleToAzimuth(-45.f), AngleToAzimuth(45.f),
						AngleToAzimuth(-135.f), AngleToAzimuth(135.f), X3DAUDIO_2PI };
			break;
		case 8:
			// 7.1 的默认顺序：C, FL, FR, SL, SR, BL, BR, LFE
			azimuths = { 0.0f, AngleToAzimuth(-45.f), AngleToAzimuth(45.f),
						AngleToAzimuth(-90.f), AngleToAzimuth(90.f),
						AngleToAzimuth(-135.f), AngleToAzimuth(135.f), X3DAUDIO_2PI };
			break;
		default:
			azimuths.resize(wfx.Format.nChannels, 0.0f);
			break;
		}
	}
}


struct SourceVoiceHandle
{
	IXAudio2SourceVoice* source = nullptr;
	AudioChannelID channelId;
	std::shared_ptr<AudioInfo> audio;
	struct
	{
		WAVEFORMATEXTENSIBLE wfx;
		XAUDIO2_BUFFER buffer;
	}audioData;
	std::function<void(AudioPlayHandle)> onComplateFunc;

	Audio3DParams params;
	uint32_t startSample = 0;
	uint32_t sampleRate = 0;
	uint32_t totalSamples = 0;
	bool looping = false;
	bool paused = false;
	float volume = 1.0f;
	float pitch = 1.0f;
	float rampStartVolume = 1.0f;
	float rampStartPitch = 1.0f;
	float targetVolume = 1.0f;
	float targetPitch = 1.0f;
	std::chrono::steady_clock::time_point lastParameterUpdate = std::chrono::steady_clock::now();
	bool stopAfterParameterRamp = false;
};

namespace
{
	constexpr float kAudioParameterRampSeconds = 0.1f;
}

AudioPlayHandle::AudioPlayHandle()
{
}

AudioPlayHandle::AudioPlayHandle(SourceVoiceID id)
	: id(id)
{
}

AudioPlayHandle::operator bool() const
{
	return !id.empty();
}

bool AudioPlayHandle::operator==(const AudioPlayHandle& other) const
{
	return id == other.id;
}

bool AudioPlayHandle::operator!=(const AudioPlayHandle& other) const
{
	return id != other.id;
}
const SourceVoiceID& AudioPlayHandle::getId() const
{
	return id;
}

AudioInfo::AudioInfo()
	:_wfx{ 0 }, _buffer{}, _valid(false)
{
}

AudioInfo::~AudioInfo()
{
	Cleanup();
}

bool AudioInfo::LoadAudioFromFile(const std::string& filepath)
{
	Cleanup();

	std::wstring w_filepath = Tool::UTF8ToWString(filepath);

	// Open the file
	HANDLE hFile = CreateFile(
		w_filepath.c_str(),
		GENERIC_READ,
		FILE_SHARE_READ,
		NULL,
		OPEN_EXISTING,
		0,
		NULL);

	if (INVALID_HANDLE_VALUE == hFile)
		return false;

	if (INVALID_SET_FILE_POINTER == SetFilePointer(hFile, 0, NULL, FILE_BEGIN))
		return false;

	DWORD dwFileSize = GetFileSize(hFile, NULL);
	if (dwFileSize == INVALID_FILE_SIZE) {
		CloseHandle(hFile);
		return false;
	}

	Buffer filebuffer(dwFileSize);
	HRESULT hr = S_OK;
	DWORD dwRead;
	if (0 == ReadFile(hFile, filebuffer.Data(), dwFileSize, &dwRead, NULL))
		hr = HRESULT_FROM_WIN32(GetLastError());
	CloseHandle(hFile);
	if (FAILED(hr))
		return false;

	WAVEFORMATEXTENSIBLE wfx = {};
	XAUDIO2_BUFFER buffer = {};
	if (!ParseWavBuffer(filebuffer, wfx, buffer))
		return false;

	_wfx = wfx;
	_buffer = buffer;
	_valid = true;
	return true;
}

bool AudioInfo::LoadAudioFromResource(HINSTANCE hinstance, LPCWSTR resourceType, LPCWSTR resourceName)
{
	Cleanup();

	HRSRC hRes = FindResource((HMODULE)hinstance, resourceName, resourceType);
	if (!hRes) return false;

	// 加载资源
	HGLOBAL hData = LoadResource((HMODULE)hinstance, hRes);
	if (!hData) return false;

	// 获取资源大小和指针
	DWORD resourceSize = SizeofResource((HMODULE)hinstance, hRes);
	BYTE* pResourceData = (BYTE*)LockResource(hData);
	if (!pResourceData) return false;

	Buffer filebuffer(resourceSize);
	memcpy(filebuffer.Data(), pResourceData, resourceSize);

	WAVEFORMATEXTENSIBLE wfx = {};
	XAUDIO2_BUFFER buffer = {};
	if (!ParseWavBuffer(filebuffer, wfx, buffer))
		return false;

	_wfx = wfx;
	_buffer = buffer;
	_valid = true;

	//printf("========== WAV 文件格式诊断 ==========\n");
	//printf("wFormatTag: %d %s\n", _wfx.Format.wFormatTag, 
	//	   _wfx.Format.wFormatTag == WAVE_FORMAT_PCM ? "(PCM)" :
	//	   _wfx.Format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT ? "(Float)" :
	//	   _wfx.Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE ? "(Extensible)" : "(Unknown)");
	//printf("nChannels: %d\n", _wfx.Format.nChannels);
	//printf("nSamplesPerSec: %d\n", _wfx.Format.nSamplesPerSec);
	//printf("wBitsPerSample: %d\n", _wfx.Format.wBitsPerSample);
	//printf("cbSize: %d\n", _wfx.Format.cbSize);
	//printf("dwChannelMask: 0x%08X\n", _wfx.dwChannelMask);

	//// 检查是否真的是 WAVEFORMATEXTENSIBLE
	//bool isExtensible = (_wfx.Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE) ||
	//					(_wfx.Format.cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX));

	//printf("是否包含扩展信息: %s\n", isExtensible ? "是" : "否");
	//printf("======================================\n");

	return true;
}

void AudioInfo::Cleanup() {
	_valid = false;
	_wfx = { 0 };
	if (_buffer.pAudioData) {
		delete[] _buffer.pAudioData;
		_buffer.pAudioData = nullptr;
	}
	_buffer = XAUDIO2_BUFFER();
}

bool AudioInfo::Valid() const
{
	return _valid;
}

uint32_t AudioInfo::GetSampleRate() const { return _wfx.Format.nSamplesPerSec; }
uint16_t AudioInfo::GetChannelCount() const { return _wfx.Format.nChannels; }
uint16_t AudioInfo::GetBitsPerSample() const { return _wfx.Format.wBitsPerSample; }
double AudioInfo::GetDurationSeconds() const
{
	return _wfx.Format.nAvgBytesPerSec > 0 ? static_cast<double>(_buffer.AudioBytes) / _wfx.Format.nAvgBytesPerSec : 0.0;
}

AudioDevice::AudioDevice()
	:m_xAudio2{}, m_pXAudio2MasteringVoice{}, m_deviceState{ DeviceState::Failed }
{
	InitVoiceDevice();
}

AudioDevice::~AudioDevice()
{
	CleanUp();
}

AudioPlayHandle AudioDevice::PlayAudio(std::shared_ptr<AudioInfo> audio, AudioChannelID channelId, Audio3DParams audio3DParams, bool looping, float volume, float pitch, std::function<void(AudioPlayHandle)> complateCallback, uint32_t startSample)
{
	if (m_deviceState != DeviceState::Normal || !audio || !audio->Valid() || !m_xAudio2)
		return AudioPlayHandle();

	HRESULT hr = S_OK;

	if (!m_ChannelIDToSubmixVoice.Exist(channelId))
		AddChannel(channelId);

	//// 一个声音同时输出到多个目标
	//XAUDIO2_SEND_DESCRIPTOR sendDescs[] = {
	//	{0, m_pMusicSubmix},      // 输出到音乐组
	//	{0, m_pReverbSubmix},      // 也输出到混响组
	//	{XAUDIO2_SEND_USEFILTER, m_pMasterVoice} // 也直接输出到主设备（带滤波器）
	//};

	//XAUDIO2_VOICE_SENDS sendList = {
	//	3,              // 3个输出目标
	//	sendDescs       // 数组
	//};


	IXAudio2SubmixVoice* submitvoice = nullptr;
	if (!m_ChannelIDToSubmixVoice.Find(channelId, submitvoice) || !submitvoice)
		return AudioPlayHandle();

	XAUDIO2_SEND_DESCRIPTOR sendDesc = { 0, submitvoice };
	XAUDIO2_VOICE_SENDS sendList = { 1, &sendDesc };

	IXAudio2SourceVoice* voice;
	hr = m_xAudio2->CreateSourceVoice(
		&voice,
		(WAVEFORMATEX*)&audio->_wfx,
		0,
		XAUDIO2_DEFAULT_FREQ_RATIO,
		this,
		&sendList,
		nullptr
	);
	if (FAILED(hr) || !voice)
		return AudioPlayHandle();
	const float sourceVolume = std::clamp(volume, 0.0f, 1.0f);
	if (FAILED(voice->SetVolume(sourceVolume)) || FAILED(voice->SetFrequencyRatio(std::clamp(pitch, XAUDIO2_MIN_FREQ_RATIO, XAUDIO2_MAX_FREQ_RATIO))))
	{
		voice->DestroyVoice();
		return AudioPlayHandle();
	}

	AudioPlayHandle handle{ "__Voice_" + std::to_string(++m_voiceIdCounter) };
	std::shared_ptr<SourceVoiceHandle> sourceVoiceHandle = std::make_shared<SourceVoiceHandle>();

	sourceVoiceHandle->source = voice;
	sourceVoiceHandle->channelId = channelId;
	sourceVoiceHandle->audio = std::move(audio);

	sourceVoiceHandle->audioData.wfx = sourceVoiceHandle->audio->_wfx;
	const uint32_t blockAlign = sourceVoiceHandle->audio->_wfx.Format.nBlockAlign;
	const uint32_t totalSamples = blockAlign ? sourceVoiceHandle->audio->_buffer.AudioBytes / blockAlign : 0;
	startSample = std::min(startSample, totalSamples);
	sourceVoiceHandle->startSample = startSample;
	sourceVoiceHandle->sampleRate = sourceVoiceHandle->audio->_wfx.Format.nSamplesPerSec;
	sourceVoiceHandle->totalSamples = totalSamples;
	sourceVoiceHandle->looping = looping;
	sourceVoiceHandle->volume = std::clamp(volume, 0.0f, 1.0f);
	sourceVoiceHandle->pitch = std::clamp(pitch, XAUDIO2_MIN_FREQ_RATIO, XAUDIO2_MAX_FREQ_RATIO);
	sourceVoiceHandle->rampStartVolume = sourceVoiceHandle->targetVolume = sourceVoiceHandle->volume;
	sourceVoiceHandle->rampStartPitch = sourceVoiceHandle->targetPitch = sourceVoiceHandle->pitch;
	sourceVoiceHandle->lastParameterUpdate = std::chrono::steady_clock::now();
	sourceVoiceHandle->audioData.buffer.PlayBegin = startSample;
	sourceVoiceHandle->audioData.buffer.AudioBytes = sourceVoiceHandle->audio->_buffer.AudioBytes;
	sourceVoiceHandle->audioData.buffer.pAudioData = sourceVoiceHandle->audio->_buffer.pAudioData;
	sourceVoiceHandle->audioData.buffer.Flags = looping ? 0 : sourceVoiceHandle->audio->_buffer.Flags;
	sourceVoiceHandle->audioData.buffer.LoopCount = looping ? XAUDIO2_LOOP_INFINITE : 0;
	if (looping)
	{
		sourceVoiceHandle->audioData.buffer.LoopBegin = startSample;
		sourceVoiceHandle->audioData.buffer.LoopLength = totalSamples - startSample;
	}
	sourceVoiceHandle->audioData.buffer.pContext = new AudioPlayHandle(handle);

	sourceVoiceHandle->onComplateFunc = complateCallback;

	sourceVoiceHandle->params = audio3DParams;

	if (sourceVoiceHandle->params.is3D)
		Calculate3DEffect(sourceVoiceHandle, submitvoice);

	hr = voice->SubmitSourceBuffer(&sourceVoiceHandle->audioData.buffer);
	if (FAILED(hr)) {
		sourceVoiceHandle->source->DestroyVoice();
		sourceVoiceHandle->source = nullptr;
		SAFE_DELETE(sourceVoiceHandle->audioData.buffer.pContext);
		return AudioPlayHandle();
	}

	m_HandleToSourceVoiceHandle.EnsureInsert(handle, sourceVoiceHandle);

	hr = voice->Start(0);
	if (FAILED(hr)) {
		m_HandleToSourceVoiceHandle.Erase(handle);
		sourceVoiceHandle->source->DestroyVoice();
		sourceVoiceHandle->source = nullptr;
		SAFE_DELETE(sourceVoiceHandle->audioData.buffer.pContext);
		return AudioPlayHandle();
	}

	return handle;
}

bool AudioDevice::UpdateAudioParameters(const AudioPlayHandle& handle, float volume, float pitch, AudioChannelID channel, const Audio3DParams& params)
{
	std::shared_ptr<SourceVoiceHandle> voice;
	if (!m_HandleToSourceVoiceHandle.Find(handle, voice) || !voice || !voice->source)
		return false;

	IXAudio2SubmixVoice* targetVoice = nullptr;
	if (!m_ChannelIDToSubmixVoice.Find(channel, targetVoice) || !targetVoice)
		return false;
	const bool channelChanged = channel != voice->channelId;
	const bool spatializationChanged = params.is3D != voice->params.is3D;
	if (channelChanged)
	{
		XAUDIO2_SEND_DESCRIPTOR send = { 0, targetVoice };
		XAUDIO2_VOICE_SENDS sends = { 1, &send };
		if (FAILED(voice->source->SetOutputVoices(&sends)))
			return false;
		voice->channelId = channel;
	}

	voice->params = params;
	voice->rampStartVolume = voice->volume;
	voice->rampStartPitch = voice->pitch;
	voice->targetVolume = std::clamp(volume, 0.0f, 1.0f);
	voice->targetPitch = std::clamp(pitch, XAUDIO2_MIN_FREQ_RATIO, XAUDIO2_MAX_FREQ_RATIO);
	voice->lastParameterUpdate = std::chrono::steady_clock::now();
	voice->stopAfterParameterRamp = false;
	if (!params.is3D && (channelChanged || spatializationChanged))
	{
		XAUDIO2_VOICE_DETAILS targetDetails{};
		targetVoice->GetVoiceDetails(&targetDetails);
		const uint32_t sourceChannels = voice->audioData.wfx.Format.nChannels;
		const uint32_t destinationChannels = targetDetails.InputChannels;
		std::vector<float> matrix(sourceChannels * destinationChannels, 0.0f);
		for (uint32_t channelIndex = 0; channelIndex < std::min(sourceChannels, destinationChannels); ++channelIndex)
			matrix[channelIndex * destinationChannels + channelIndex] = 1.0f;
		voice->source->SetOutputMatrix(targetVoice, sourceChannels, destinationChannels, matrix.data());
		XAUDIO2_FILTER_PARAMETERS filter{};
		filter.Type = LowPassFilter;
		filter.Frequency = 1.0f;
		filter.OneOverQ = 1.0f;
		voice->source->SetFilterParameters(&filter);
	}
	return true;
}

bool AudioDevice::SetAudioLooping(const AudioPlayHandle& handle, bool looping, AudioPlayHandle& updatedHandle)
{
	std::shared_ptr<SourceVoiceHandle> voice;
	if (!m_HandleToSourceVoiceHandle.Find(handle, voice) || !voice || !voice->source || voice->looping == looping)
		return false;

	XAUDIO2_VOICE_STATE state{};
	voice->source->GetState(&state);
	uint32_t currentSample = voice->startSample + static_cast<uint32_t>(state.SamplesPlayed);
	if (voice->looping && voice->totalSamples > voice->startSample)
		currentSample = voice->startSample + static_cast<uint32_t>(state.SamplesPlayed % (voice->totalSamples - voice->startSample));
	else
		currentSample = std::min(currentSample, voice->totalSamples);
	const bool wasPaused = voice->paused;
	if (currentSample >= voice->totalSamples)
		currentSample = looping && voice->totalSamples > 0 ? 0 : voice->totalSamples;
	auto audio = voice->audio;
	const AudioChannelID channel = voice->channelId;
	const Audio3DParams params = voice->params;
	const float volume = voice->targetVolume;
	const float pitch = voice->targetPitch;
	auto callback = voice->onComplateFunc;
	updatedHandle = PlayAudio(std::move(audio), channel, params, looping, 0.0f, pitch, std::move(callback), currentSample);
	if (!updatedHandle)
		return false;
	std::shared_ptr<SourceVoiceHandle> updatedVoice;
	if (!m_HandleToSourceVoiceHandle.Find(updatedHandle, updatedVoice) || !updatedVoice || !updatedVoice->source)
	{
		StopAudio(updatedHandle);
		return false;
	}
	updatedVoice->targetVolume = std::clamp(volume, 0.0f, 1.0f);
	updatedVoice->lastParameterUpdate = std::chrono::steady_clock::now();
	if (wasPaused)
	{
		PauseAudio(updatedHandle);
		voice->onComplateFunc = nullptr;
		StopAudio(handle);
	}
	else
	{
		voice->rampStartVolume = voice->volume;
		voice->rampStartPitch = voice->pitch;
		voice->targetVolume = 0.0f;
		voice->lastParameterUpdate = std::chrono::steady_clock::now();
		voice->stopAfterParameterRamp = true;
		voice->onComplateFunc = nullptr;
	}
	return true;
}

bool AudioDevice::PauseAudio(const AudioPlayHandle& handle)
{
	std::shared_ptr<SourceVoiceHandle> voice;
	if (!m_HandleToSourceVoiceHandle.Find(handle, voice) || !voice || !voice->source || voice->paused)
		return false;
	if (FAILED(voice->source->Stop()))
		return false;
	voice->paused = true;
	return true;
}

bool AudioDevice::ResumeAudio(const AudioPlayHandle& handle)
{
	std::shared_ptr<SourceVoiceHandle> voice;
	if (!m_HandleToSourceVoiceHandle.Find(handle, voice) || !voice || !voice->source || !voice->paused)
		return false;
	if (FAILED(voice->source->Start(0)))
		return false;
	voice->paused = false;
	voice->rampStartVolume = voice->volume;
	voice->rampStartPitch = voice->pitch;
	voice->lastParameterUpdate = std::chrono::steady_clock::now();
	return true;
}

bool AudioDevice::IsPaused(const AudioPlayHandle& handle) const
{
	std::shared_ptr<SourceVoiceHandle> voice;
	return m_HandleToSourceVoiceHandle.Find(handle, voice) && voice && voice->paused;
}

double AudioDevice::GetPlaybackSeconds(const AudioPlayHandle& handle) const
{
	std::shared_ptr<SourceVoiceHandle> voice;
	if (!m_HandleToSourceVoiceHandle.Find(handle, voice) || !voice || !voice->source || !voice->sampleRate)
		return 0.0;
	XAUDIO2_VOICE_STATE state{};
	voice->source->GetState(&state);
	return static_cast<double>(voice->startSample + state.SamplesPlayed) / voice->sampleRate;
}

bool AudioDevice::SeekAudio(AudioPlayHandle& handle, std::shared_ptr<AudioInfo> audio, double seconds, float volume)
{
	if (!audio || !audio->Valid() || audio->GetSampleRate() == 0 || audio->_wfx.Format.nBlockAlign == 0)
		return false;
	const uint32_t totalSamples = audio->_buffer.AudioBytes / audio->_wfx.Format.nBlockAlign;
	uint32_t sample = static_cast<uint32_t>(std::clamp(seconds, 0.0, audio->GetDurationSeconds()) * audio->GetSampleRate());
	sample = std::min(sample, totalSamples);

	std::shared_ptr<SourceVoiceHandle> oldVoice;
	const AudioPlayHandle oldHandle = handle;
	if (oldHandle)
		m_HandleToSourceVoiceHandle.Find(oldHandle, oldVoice);

	const bool wasPaused = oldVoice && oldVoice->paused;
	const AudioChannelID channel = oldVoice ? oldVoice->channelId : 0;
	const Audio3DParams params = oldVoice ? oldVoice->params : Audio3DParams{};
	const float pitch = oldVoice ? oldVoice->targetPitch : 1.0f;
	const bool looping = oldVoice ? oldVoice->looping : false;
	if (looping && sample >= totalSamples && totalSamples > 0)
		sample = 0;

	// 启动新 voice 时先静音，再与旧 voice 做短交叉淡化，避免从任意波形相位硬切产生爆音。
	AudioPlayHandle newHandle = PlayAudio(audio, channel, params, looping, 0.0f, pitch, nullptr, sample);
	if (!newHandle)
		return false;

	std::shared_ptr<SourceVoiceHandle> newVoice;
	if (!m_HandleToSourceVoiceHandle.Find(newHandle, newVoice) || !newVoice || !newVoice->source)
	{
		StopAudio(newHandle);
		return false;
	}

	const auto now = std::chrono::steady_clock::now();
	newVoice->targetVolume = std::clamp(volume, 0.0f, 1.0f);
	newVoice->rampStartVolume = newVoice->volume;
	newVoice->rampStartPitch = newVoice->pitch;
	newVoice->lastParameterUpdate = now;
	if (wasPaused)
		PauseAudio(newHandle);

	if (oldVoice && oldVoice->source)
	{
		if (wasPaused)
		{
			oldVoice->onComplateFunc = nullptr;
			StopAudio(oldHandle);
		}
		else
		{
			oldVoice->rampStartVolume = oldVoice->volume;
			oldVoice->rampStartPitch = oldVoice->pitch;
			oldVoice->targetVolume = 0.0f;
			oldVoice->lastParameterUpdate = now;
			oldVoice->stopAfterParameterRamp = true;
			oldVoice->onComplateFunc = nullptr;
		}
	}

	handle = newHandle;
	return true;
}

bool AudioDevice::StopAudio(const AudioPlayHandle& playHandle)
{
	if (!m_HandleToSourceVoiceHandle.Exist(playHandle))
		return false;

	std::shared_ptr<SourceVoiceHandle> sourceVoiceHandle;
	{
		auto guard = m_HandleToSourceVoiceHandle.MakeLockGuard();
		if (!m_HandleToSourceVoiceHandle.Find(playHandle, sourceVoiceHandle))
			return false;
		m_HandleToSourceVoiceHandle.Erase(playHandle);
	}

	if (!sourceVoiceHandle || !sourceVoiceHandle->source)
		return false;

	sourceVoiceHandle->source->Stop();
	sourceVoiceHandle->source->DestroyVoice();
	sourceVoiceHandle->source = nullptr;
	SAFE_DELETE(sourceVoiceHandle->audioData.buffer.pContext);
	return true;
}

bool AudioDevice::IsPlaying(const AudioPlayHandle& handle) const
{
	std::shared_ptr<SourceVoiceHandle> sourceVoiceHandle;
	if (!m_HandleToSourceVoiceHandle.Find(handle, sourceVoiceHandle))
		return false;

	if (!sourceVoiceHandle || !sourceVoiceHandle->source)
		return false;

	XAUDIO2_VOICE_STATE state;
	sourceVoiceHandle->source->GetState(&state);

	return !sourceVoiceHandle->paused && state.BuffersQueued > 0;
}

bool AudioDevice::SetMasterVolumn(float volumn)
{
	if (!m_pXAudio2MasteringVoice)
		return false;

	volumn = std::clamp(volumn, 0.f, 1.f);
	m_pXAudio2MasteringVoice->SetVolume(volumn);
	return true;
}

void AudioDevice::OnBufferEnd(void* context)
{
	if (!context) return;

	AudioPlayHandle* playHandle = static_cast<AudioPlayHandle*>(context);

	bool needclose = false;
	std::shared_ptr<SourceVoiceHandle> sourceVoiceHandle;
	{
		auto guard = m_HandleToSourceVoiceHandle.MakeLockGuard();
		if (!m_HandleToSourceVoiceHandle.Find(*playHandle, sourceVoiceHandle))
			return;

		if (!sourceVoiceHandle || !sourceVoiceHandle->source)
		{
			m_HandleToSourceVoiceHandle.Erase(*playHandle);
			return;
		}

		XAUDIO2_VOICE_STATE state;
		sourceVoiceHandle->source->GetState(&state);
		needclose = state.BuffersQueued == 0;
		if (needclose)
			m_HandleToSourceVoiceHandle.Erase(*playHandle);
	}

	if (sourceVoiceHandle)
	{
		if (needclose) 	// 播放完成
		{
			const AudioPlayHandle completedHandle = *playHandle;
			sourceVoiceHandle->source->Stop();
			sourceVoiceHandle->source->DestroyVoice();
			sourceVoiceHandle->source = nullptr;
			SAFE_DELETE(sourceVoiceHandle->audioData.buffer.pContext);
			if (sourceVoiceHandle->onComplateFunc)
			{
				try
				{
					sourceVoiceHandle->onComplateFunc(completedHandle);
				}
				catch (const std::exception&)
				{
				}
			}
		}
	}
}

void AudioDevice::OnVoiceError(void* context, HRESULT Error)
{
	if (!context) return;

	bool needrestore = Error == XAUDIO2_E_DEVICE_INVALIDATED;
	bool needclose = !needrestore;

	AudioPlayHandle* playHandle = static_cast<AudioPlayHandle*>(context);

	std::shared_ptr<SourceVoiceHandle> sourceVoiceHandle;
	{
		auto guard = m_HandleToSourceVoiceHandle.MakeLockGuard();
		if (!m_HandleToSourceVoiceHandle.Find(*playHandle, sourceVoiceHandle))
			return;

		if (!sourceVoiceHandle || !sourceVoiceHandle->source)
		{
			m_HandleToSourceVoiceHandle.Erase(*playHandle);
			return;
		}
		if (needclose)
			m_HandleToSourceVoiceHandle.Erase(*playHandle);
	}

	if (sourceVoiceHandle)
	{
		if (needclose)
		{
			sourceVoiceHandle->source->Stop();
			sourceVoiceHandle->source->DestroyVoice();
			sourceVoiceHandle->source = nullptr;
			SAFE_DELETE(sourceVoiceHandle->audioData.buffer.pContext);
			if (sourceVoiceHandle->onComplateFunc)
			{
				try
				{
					sourceVoiceHandle->onComplateFunc(*playHandle);
				}
				catch (const std::exception&)
				{
				}
			}
		}

		if (needrestore)
			RestoreVoiceDevice();
	}
}

bool AudioDevice::AddChannel(AudioChannelID id)
{
	if (m_ChannelIDToSubmixVoice.Exist(id))
		return false;

	auto guard = m_ChannelIDToSubmixVoice.MakeLockGuard();
	if (m_ChannelIDToSubmixVoice.Exist(id))
		return false;

	if (!m_xAudio2 || !m_pXAudio2MasteringVoice)
		return false;

	// 获取主音频格式
	XAUDIO2_VOICE_DETAILS targetDetails;
	m_pXAudio2MasteringVoice->GetVoiceDetails((XAUDIO2_VOICE_DETAILS*)&targetDetails);

	IXAudio2SubmixVoice* submitVoice = nullptr;
	HRESULT hr = m_xAudio2->CreateSubmixVoice(&submitVoice, targetDetails.InputChannels, targetDetails.InputSampleRate);

	//IXAudio2SubmixVoice* submitVoice = nullptr;
	//HRESULT hr = m_xAudio2->CreateSubmixVoice(&submitVoice, 2, 44100);
	if (FAILED(hr))
		return false;

	m_ChannelIDToSubmixVoice.EnsureInsert(id, submitVoice);
	return true;
}

bool AudioDevice::SetChannelVolumn(AudioChannelID id, float volumn)
{
	if (!m_ChannelIDToSubmixVoice.Exist(id))
		return AddChannel(id);

	auto guard = m_ChannelIDToSubmixVoice.MakeLockGuard();
	IXAudio2SubmixVoice* submitvoice = nullptr;
	if (!m_ChannelIDToSubmixVoice.Find(id, submitvoice) || !submitvoice)
		return false;

	volumn = std::clamp(volumn, 0.f, 1.f);
	submitvoice->SetVolume(volumn);
	return true;
}

void AudioDevice::SetListener(const AudioListener& listener)
{
	_listener = listener;
	_listenerDirty = true;
}

void AudioDevice::SetSource3DParams(const AudioPlayHandle& handle, const Audio3DParams& params)
{
	std::shared_ptr<SourceVoiceHandle> sourceVoiceHandle;
	if (!m_HandleToSourceVoiceHandle.Find(handle, sourceVoiceHandle) || !sourceVoiceHandle)
		return;

	sourceVoiceHandle->params = params;
}

void AudioDevice::Update3DAudio()
{
	if (m_deviceState != DeviceState::Normal) return;

	std::vector<AudioPlayHandle> voicesToStop;

	m_HandleToSourceVoiceHandle.EnsureCall(
		[&](std::unordered_map<AudioPlayHandle, std::shared_ptr<SourceVoiceHandle>>& map)->void
		{
			const auto now = std::chrono::steady_clock::now();
			for (auto& [handle, sourceVoiceHandle] : map)
			{
				if (!sourceVoiceHandle || !sourceVoiceHandle->source) continue;
				if (sourceVoiceHandle->paused) continue;

				const float elapsed = std::chrono::duration<float>(now - sourceVoiceHandle->lastParameterUpdate).count();
				const float t = std::clamp(elapsed / kAudioParameterRampSeconds, 0.0f, 1.0f);
				const float newVolume = sourceVoiceHandle->rampStartVolume + (sourceVoiceHandle->targetVolume - sourceVoiceHandle->rampStartVolume) * t;
				const float newPitch = sourceVoiceHandle->rampStartPitch + (sourceVoiceHandle->targetPitch - sourceVoiceHandle->rampStartPitch) * t;
				if (std::abs(newVolume - sourceVoiceHandle->volume) > 1e-4f)
					sourceVoiceHandle->source->SetVolume(newVolume);
				sourceVoiceHandle->volume = newVolume;
				sourceVoiceHandle->pitch = newPitch;

				if (sourceVoiceHandle->stopAfterParameterRamp && t >= 1.0f)
				{
					voicesToStop.push_back(handle);
					continue;
				}
				if (!sourceVoiceHandle->params.is3D)
				{
					const float frequencyRatio = std::clamp(sourceVoiceHandle->pitch, XAUDIO2_MIN_FREQ_RATIO, XAUDIO2_MAX_FREQ_RATIO);
					sourceVoiceHandle->source->SetFrequencyRatio(frequencyRatio);
					continue;
				}

				IXAudio2SubmixVoice* targetVoice = nullptr;
				if (!m_ChannelIDToSubmixVoice.Find(sourceVoiceHandle->channelId, targetVoice) || !targetVoice)
					continue;

				sourceVoiceHandle->params.pitch = sourceVoiceHandle->pitch;
				Calculate3DEffect(sourceVoiceHandle, targetVoice);
			}
		}
	);
	for (const auto& handle : voicesToStop)
		StopAudio(handle);
}

bool AudioDevice::InitVoiceDevice()
{
	m_deviceState = DeviceState::Failed;

	if (m_xAudio2)
	{
		m_xAudio2->Release();
		m_xAudio2 = nullptr;
	}
	if (m_pXAudio2MasteringVoice)
	{
		m_pXAudio2MasteringVoice->DestroyVoice();
		m_pXAudio2MasteringVoice = nullptr;
	}

	HRESULT hr = S_OK;

	hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	if (FAILED(hr))
		return false;

	hr = ::XAudio2Create(&m_xAudio2, 0, XAUDIO2_DEFAULT_PROCESSOR);
	if (FAILED(hr))
		return false;

	hr = m_xAudio2->CreateMasteringVoice(&m_pXAudio2MasteringVoice);
	if (FAILED(hr))
	{
		if (m_xAudio2)
		{
			m_xAudio2->Release();
			m_xAudio2 = nullptr;
		}
		return false;
	}

	if (!AddChannel(0))
	{
		if (m_xAudio2)
		{
			m_xAudio2->Release();
			m_xAudio2 = nullptr;
		}
		if (m_pXAudio2MasteringVoice)
		{
			m_pXAudio2MasteringVoice->DestroyVoice();
			m_pXAudio2MasteringVoice = nullptr;
		}
		return false;
	}


	hr = m_pXAudio2MasteringVoice->GetChannelMask(&_channelMask);
	if (FAILED(hr))
	{
		if (m_xAudio2)
		{
			m_xAudio2->Release();
			m_xAudio2 = nullptr;
		}
		if (m_pXAudio2MasteringVoice)
		{
			m_pXAudio2MasteringVoice->DestroyVoice();
			m_pXAudio2MasteringVoice = nullptr;
		}
		m_ChannelIDToSubmixVoice.Erase(0);
		return false;
	}

	hr = X3DAudioInitialize(_channelMask, X3DAUDIO_SPEED_OF_SOUND, _x3DInstance);
	if (FAILED(hr))
	{
		if (m_xAudio2)
		{
			m_xAudio2->Release();
			m_xAudio2 = nullptr;
		}
		if (m_pXAudio2MasteringVoice)
		{
			m_pXAudio2MasteringVoice->DestroyVoice();
			m_pXAudio2MasteringVoice = nullptr;
		}
		m_ChannelIDToSubmixVoice.Erase(0);
		_channelMask = 0;
		return false;
	}

	_listener.position = { 0, 0, 0 };
	_listener.forward = { 0, 0, 1 };
	_listener.up = { 0, 1, 0 };
	_listener.velocity = { 0, 0, 0 };

	m_deviceState = DeviceState::Normal;
	return true;
}

void AudioDevice::RestoreVoiceDevice()
{
	// 设备失效处理
	DeviceState expected = DeviceState::Normal;
	if (!m_deviceState.compare_exchange_strong(expected, DeviceState::Recovering))
	{
		return;
	}

	auto guard = m_HandleToSourceVoiceHandle.MakeLockGuard();
	m_HandleToSourceVoiceHandle.EnsureCall(
		[&](std::unordered_map<AudioPlayHandle, std::shared_ptr<SourceVoiceHandle>>& map)->void {
			for (auto& pair : map) {
				if (pair.second->source)
				{
					pair.second->source->Stop();
					pair.second->source->DestroyVoice();
					pair.second->source = nullptr;
				}
			}
		}
	);

	if (InitVoiceDevice())
	{
		int success = 0;
		int failed = 0;

		auto RestoreVoice = [&](std::shared_ptr<SourceVoiceHandle>& sourceVoiceHandle)->bool {
			if (!sourceVoiceHandle || m_deviceState != DeviceState::Normal || !m_xAudio2)
				return false;

			HRESULT hr = S_OK;

			if (!m_ChannelIDToSubmixVoice.Exist(sourceVoiceHandle->channelId))
				AddChannel(sourceVoiceHandle->channelId);

			IXAudio2SubmixVoice* submitvoice = nullptr;
			if (!m_ChannelIDToSubmixVoice.Find(sourceVoiceHandle->channelId, submitvoice) || !submitvoice)
				return false;

			XAUDIO2_SEND_DESCRIPTOR sendDesc = { 0, submitvoice };
			XAUDIO2_VOICE_SENDS sendList = { 1, &sendDesc };

			IXAudio2SourceVoice* newVoice;
			hr = m_xAudio2->CreateSourceVoice(
				&newVoice,
				(WAVEFORMATEX*)&sourceVoiceHandle->audioData.wfx,
				0,
				XAUDIO2_DEFAULT_FREQ_RATIO,
				this,
				&sendList,
				nullptr
			);
			if (FAILED(hr) || !newVoice)
				return false;

			sourceVoiceHandle->source = newVoice;

			hr = newVoice->SubmitSourceBuffer(&sourceVoiceHandle->audioData.buffer);
			if (FAILED(hr)) {
				sourceVoiceHandle->source->DestroyVoice();
				sourceVoiceHandle->source = nullptr;
				SAFE_DELETE(sourceVoiceHandle->audioData.buffer.pContext);
				return false;
			}

			hr = newVoice->Start(0);
			if (FAILED(hr)) {
				sourceVoiceHandle->source->DestroyVoice();
				sourceVoiceHandle->source = nullptr;
				SAFE_DELETE(sourceVoiceHandle->audioData.buffer.pContext);
				return false;
			}

			return true;
			};
		m_HandleToSourceVoiceHandle.EnsureCall(
			[&](std::unordered_map<AudioPlayHandle, std::shared_ptr<SourceVoiceHandle>>& map)->void {
				for (auto& pair : map) {
					if (RestoreVoice(pair.second)) {
						success++;
					}
					else {
						failed++;
					}
				}
			}
		);
	}
}

void AudioDevice::CleanUp()
{
	m_HandleToSourceVoiceHandle.EnsureCall(
		[&](std::unordered_map<AudioPlayHandle, std::shared_ptr<SourceVoiceHandle>>& map)->void {
			for (auto& pair : map) {
				if (pair.second->source)
				{
					pair.second->source->Stop();
					pair.second->source->DestroyVoice();
				}
			}
			map.clear();
		}
	);
	m_ChannelIDToSubmixVoice.EnsureCall(
		[&](std::unordered_map<AudioChannelID, IXAudio2SubmixVoice*>& map)->void {
			for (auto& pair : map) {
				if (pair.second)
				{
					pair.second->DestroyVoice();
					pair.second = nullptr;
				}
			}
			map.clear();
		}
	);

	if (m_pXAudio2MasteringVoice)
	{
		m_pXAudio2MasteringVoice->DestroyVoice();
		m_pXAudio2MasteringVoice = nullptr;
	}
	if (m_xAudio2)
	{
		m_xAudio2->Release();
		m_xAudio2 = nullptr;
	}
}

void AudioDevice::Calculate3DEffect(std::shared_ptr<SourceVoiceHandle>& sourceVoiceHandle, IXAudio2SubmixVoice* targetVoice)
{
	if (!sourceVoiceHandle || !targetVoice)
		return;

	// 监听器
	auto listener = _listener;
	X3DAUDIO_LISTENER x3d_listener = { };
	x3d_listener.Position = listener.position;
	x3d_listener.Velocity = listener.velocity;
	x3d_listener.OrientFront = listener.forward;
	x3d_listener.OrientTop = listener.up;
	x3d_listener.pCone = nullptr;

	UINT32 srcChannel = 0;
	std::vector<float> channelAzimuths;
	GetChannelAzimuthsFromWFX(sourceVoiceHandle->audioData.wfx, srcChannel, channelAzimuths);

	// 计算3D参数
	UINT32 destChannel = 0;
	GetChannelCount(_channelMask, destChannel);
	std::vector<float> matrix(srcChannel * destChannel);
	std::vector<float> delayTimes(destChannel, 0.f);

	X3DAUDIO_DSP_SETTINGS dspSettings = { 0 };
	dspSettings.SrcChannelCount = srcChannel;
	dspSettings.DstChannelCount = destChannel;
	dspSettings.pMatrixCoefficients = matrix.data();
	dspSettings.pDelayTimes = delayTimes.data();


	// 准备X3DAudio计算
	X3DAUDIO_EMITTER x3d_emitter = { 0 };
	x3d_emitter.ChannelCount = srcChannel;
	x3d_emitter.ChannelRadius = 1.0f;
	x3d_emitter.pChannelAzimuths = channelAzimuths.data();
	x3d_emitter.OrientFront = sourceVoiceHandle->params.forward;
	x3d_emitter.OrientTop = sourceVoiceHandle->params.up;
	x3d_emitter.Position = sourceVoiceHandle->params.position;
	x3d_emitter.Velocity = sourceVoiceHandle->params.velocity;

	// 距离衰减
	const float minDistance = std::max(sourceVoiceHandle->params.minDistance, 0.001f);
	const float maxDistance = std::max(sourceVoiceHandle->params.maxDistance, minDistance + 0.001f);
	const float rolloff = std::max(sourceVoiceHandle->params.rolloffFactor, 0.0f);
	x3d_emitter.CurveDistanceScaler = maxDistance;
	x3d_emitter.DopplerScaler = 1.0f;

	// 方向锥
	X3DAUDIO_CONE myCone = { 0 };
	myCone.InnerAngle = sourceVoiceHandle->params.innerAngle;
	myCone.InnerVolume = sourceVoiceHandle->params.innerVolume;
	myCone.InnerLPF = sourceVoiceHandle->params.innerLPF;
	myCone.InnerReverb = sourceVoiceHandle->params.innerReverb;
	myCone.OuterAngle = sourceVoiceHandle->params.outerAngle;
	myCone.OuterVolume = sourceVoiceHandle->params.outerVolume;
	myCone.OuterLPF = sourceVoiceHandle->params.outerLPF;
	myCone.OuterReverb = sourceVoiceHandle->params.outerReverb;
	x3d_emitter.pCone = &myCone;
	//x3d_emitter.pCone = nullptr;

	const float minDistanceRatio = std::clamp(minDistance / maxDistance, 0.0001f, 0.9999f);
	const float midDistanceRatio = (minDistanceRatio + 1.0f) * 0.5f;
	X3DAUDIO_DISTANCE_CURVE_POINT volumePoints[] = {
		{0.00f, 1.00f},
		{minDistanceRatio, 1.00f},
		{midDistanceRatio, std::pow(0.5f, rolloff)},
		{1.00f, rolloff > 0.0f ? 0.0f : 1.0f}
	};
	X3DAUDIO_DISTANCE_CURVE volumeCurve = { volumePoints, ARRAYSIZE(volumePoints) };
	x3d_emitter.pVolumeCurve = &volumeCurve;
	X3DAUDIO_DISTANCE_CURVE_POINT lpfPoints[] = { {0.0f, 1.0f}, {1.0f, 0.0f} };
	X3DAUDIO_DISTANCE_CURVE lpfCurve = { lpfPoints, ARRAYSIZE(lpfPoints) };
	x3d_emitter.pLPFDirectCurve = &lpfCurve;
	x3d_emitter.pLPFReverbCurve = &lpfCurve;
	X3DAUDIO_DISTANCE_CURVE_POINT reverbPoints[] = { {0.0f, 0.0f}, {1.0f, 1.0f} };
	X3DAUDIO_DISTANCE_CURVE reverbCurve = { reverbPoints, ARRAYSIZE(reverbPoints) };
	x3d_emitter.pReverbCurve = &reverbCurve;

	X3DAudioCalculate(_x3DInstance, &x3d_listener, &x3d_emitter,
		X3DAUDIO_CALCULATE_MATRIX |
		X3DAUDIO_CALCULATE_DOPPLER |
		X3DAUDIO_CALCULATE_LPF_DIRECT |
		X3DAUDIO_CALCULATE_REVERB,
		&dspSettings);

	// 打印关键信息
	//printf("DopplerFactor: %f\n", dspSettings.DopplerFactor);
	//printf("LPFDirectCoefficient: %f\n", dspSettings.LPFDirectCoefficient);
	//printf("LPFReverbCoefficient: %f\n", dspSettings.LPFReverbCoefficient);
	//std::vector<std::string> channelName;
	//GetChannelName(_channelMask, channelName);
	//std::cout << "MatrixStart ===================\n";
	//for (int i = 0; i < dspSettings.DstChannelCount; i++) {
	//	std::cout << channelName[i] << '\t';
	//	int start = i * dspSettings.SrcChannelCount;
	//	for (int j = 0; j < dspSettings.SrcChannelCount; j++) {
	//		std::cout << matrix[start + j] << '\t';
	//	}
	//	std::cout << "\n";
	//}
	//std::cout << "MatrixEnd ===================\n";

	// 应用结果到XAudio2
	if (targetVoice && dspSettings.DstChannelCount > 0) {
		// 应用矩阵系数
		HRESULT hr = sourceVoiceHandle->source->SetOutputMatrix(
			targetVoice,
			dspSettings.SrcChannelCount,
			dspSettings.DstChannelCount,
			dspSettings.pMatrixCoefficients
		);
		if (FAILED(hr)) {
			//std::cout << std::format("error \n");
		}
	}

	// 应用多普勒效应
	sourceVoiceHandle->source->SetFrequencyRatio(std::clamp(
		sourceVoiceHandle->params.pitch * listener.dopplerFactor * dspSettings.DopplerFactor,
		XAUDIO2_MIN_FREQ_RATIO, XAUDIO2_MAX_FREQ_RATIO));

	// 应用 X3DAudio 距离/方向锥低通及遮挡衰减。
	const float lpf = std::clamp(dspSettings.LPFDirectCoefficient * sourceVoiceHandle->params.occlusionLPF, 0.0f, 1.0f);
	const float sampleRate = static_cast<float>(sourceVoiceHandle->audioData.wfx.Format.nSamplesPerSec);
	const float nyquist = std::max(sampleRate * 0.5f, 20.0f);
	const float cutoffHz = std::clamp(20.0f + (nyquist - 20.0f) * lpf, 20.0f, nyquist);
	XAUDIO2_FILTER_PARAMETERS filterParams{};
	filterParams.Type = LowPassFilter;
	filterParams.Frequency = XAudio2CutoffFrequencyToOnePoleCoefficient(cutoffHz, sampleRate);
	filterParams.OneOverQ = 1.0f;
	sourceVoiceHandle->source->SetFilterParameters(&filterParams);

}
