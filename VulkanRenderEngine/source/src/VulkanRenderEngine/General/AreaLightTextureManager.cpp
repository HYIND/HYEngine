#include "vkstdafx.h"
#include "VulkanRenderEngine/General/AreaLightTextureManager.h"

namespace ReitreRes
{
	// 延迟回收的是槛位,不是贴图指针:在途帧的材质数据里可能还写着这个槛位,
	// 等它们用完再换成占位图;指针映射在 UnregisterTexture 里已经删掉了
	class RetireAreaLightTexture :public VKWrapper::IVKResource
	{
	public:
		RetireAreaLightTexture(BindlessIndex slot)
			:slot(slot)
		{}
		virtual void Destroy() {
			AreaLightTextureManager::Instance()->ReleaseSlot(slot);
		}

	public:
		BindlessIndex slot = BindlessIndexNull;
	};
}

std::shared_ptr<Texture2D> AreaLightTextureManager::_placeholderTexture;

std::shared_ptr<AreaLightTextureManager> AreaLightTextureManager::Instance()
{
	static auto instance = std::shared_ptr<AreaLightTextureManager>(new AreaLightTextureManager());
	return instance;
}

BindlessIndex AreaLightTextureManager::RegisterOrUpdateTexture(const std::shared_ptr<Texture2D>& tex)
{
	if (!tex)
		return BindlessIndexNull;
	return RegisterOrUpdateTexture(tex.get());
}

BindlessIndex AreaLightTextureManager::RegisterOrUpdateTexture(const Texture2D* tex)
{
	// 空贴图没有 image,取描述符会解引用空指针;不注册,面光源那边按"这一槛没有贴图"处理
	if (!tex || tex->IsEmpty())
		return BindlessIndexNull;

	// 换下来的旧描述符直接覆盖:image / view / sampler 释放时自己会走 Retire,在途帧还能用
	BindlessIndex result = BindlessIndexNull;
	{
		LockGuard guard(_mutex);
		if (auto it = _textureEntrys.find(tex); it != _textureEntrys.end())
		{
			const BindlessIndex index = it->second;
			if (_entrys[index].version != tex->GetDescBindEntryVersion())
			{
				auto entry = tex->GetDescBindEntry(vk::ImageAspectFlagBits::eColor);
				if (entry.image && entry.imageView && entry.sampler)
				{
					_entrys[index] = std::move(entry);
					_snapshot.reset();
				}
			}
			result = index;
		}
		else
		{
			// 先置注册标记再取描述符:取完描述符之后贴图再换 sampler / view,就会走 MarkDirty,下一帧再刷新
			tex->_areaLightBindlessRegistered.store(true, std::memory_order_seq_cst);
			TextureDescBindEntry entry = tex->GetDescBindEntry(vk::ImageAspectFlagBits::eColor);
			if (!entry.image || !entry.imageView || !entry.sampler)
				tex->_areaLightBindlessRegistered.store(false, std::memory_order_seq_cst);
			else
			{
				if (_idleSlot.empty())
				{
					result = static_cast<BindlessIndex>(_entrys.size());
					_entrys.push_back(std::move(entry));
				}
				else
				{
					// 空闲槛位里是占位图(ReleaseSlot 换上的),直接覆盖
					result = _idleSlot.front();
					_idleSlot.pop();
					_entrys[result] = std::move(entry);
				}
				_textureEntrys[tex] = result;
				_snapshot.reset();
			}
		}
	}
	return result;
}

BindlessIndex AreaLightTextureManager::GetTextureIndex(const std::shared_ptr<Texture2D>& tex)
{
	if (!tex)
		return BindlessIndexNull;
	return GetTextureIndex(tex.get());
}

BindlessIndex AreaLightTextureManager::GetTextureIndex(const Texture2D* tex)
{
	if (!tex)
		return BindlessIndexNull;

	SharedLockGuard guard(_mutex);
	if (auto it = _textureEntrys.find(tex); it != _textureEntrys.end())
		return it->second;

	return BindlessIndexNull;
}

void AreaLightTextureManager::UnregisterTexture(const std::shared_ptr<Texture2D>& tex)
{
	if (!tex)
		return;
	UnregisterTexture(tex.get());
}

void AreaLightTextureManager::UnregisterTexture(const Texture2D* tex)
{
	if (!tex)
		return;

	// 映射立刻删:这个地址马上可能被新的 Texture2D 复用,不能让新贴图命中旧映射,
	// 也不能让几帧后的延迟回收删掉新贴图的映射
	BindlessIndex index = BindlessIndexNull;
	{
		LockGuard guard(_mutex);
		auto it = _textureEntrys.find(tex);
		if (it == _textureEntrys.end())
			return;
		index = it->second;
		_textureEntrys.erase(it);
	}
	{
		std::lock_guard dirtyGuard(_dirtyMutex);
		_dirtyTextures.erase(tex);
	}

	// 槛位里的描述符(持有旧的 image / view / sampler)留到在途帧用完再换掉,照常回收槛位
	VKCONTEXT->Retire(new ReitreRes::RetireAreaLightTexture(index));
}

std::vector<TextureDescBindEntry> AreaLightTextureManager::GetTextureDescBindEntrys() const
{
	SharedLockGuard guard(_mutex);
	return _entrys;
}

std::shared_ptr<const TextureArraySnapshot> AreaLightTextureManager::GetSnapshot() const
{
	{
		SharedLockGuard guard(_mutex);
		if (_snapshot)
			return _snapshot;
	}

	// 表变过:重建一份。几个线程同时发现为空时只有第一个真的建
	LockGuard guard(_mutex);
	if (!_snapshot)
	{
		auto snapshot = std::make_shared<TextureArraySnapshot>();
		snapshot->version = NextTextureArraySnapshotVersion();
		snapshot->entries = _entrys;
		_snapshot = std::move(snapshot);
	}
	return _snapshot;
}

void AreaLightTextureManager::MarkDirty(const Texture2D* tex)
{
	if (!tex)
		return;
	std::lock_guard guard(_dirtyMutex);
	_dirtyTextures.insert(tex);
}

uint32_t AreaLightTextureManager::RefreshChangedTextures()
{
	// 先把脏集合换出来再刷新:刷新期间又有贴图变了,会进新的集合,下一帧再刷
	std::unordered_set<const Texture2D*> dirty;
	{
		std::lock_guard guard(_dirtyMutex);
		if (_dirtyTextures.empty())
			return 0;
		dirty.swap(_dirtyTextures);
	}

	uint32_t refreshed = 0;
	LockGuard guard(_mutex);
	for (const Texture2D* tex : dirty)
	{
		// 还在映射表里才有意义碰:Texture2D 析构时第一件事就是在写锁里删掉自己的映射
		auto it = _textureEntrys.find(tex);
		if (it == _textureEntrys.end())
			continue;
		const BindlessIndex index = it->second;
		if (index >= _entrys.size() || _entrys[index].version == tex->GetDescBindEntryVersion())
			continue;
		auto entry = tex->GetDescBindEntry(vk::ImageAspectFlagBits::eColor);
		if (!entry.image || !entry.imageView || !entry.sampler)
			continue;
		_entrys[index] = std::move(entry);
		++refreshed;
	}
	if (refreshed > 0)
		_snapshot.reset();
	return refreshed;
}

// 空闲槛位里放的占位图:1x1 透明黑,上传后固定成只读布局
std::shared_ptr<Texture2D> AreaLightTextureManager::CreatePlaceholderTexture()
{
	TextureConfig config;
	config.minFilter = vk::Filter::eNearest;
	config.magFilter = vk::Filter::eNearest;
	auto texture = std::make_shared<Texture2D>(1u, 1u, vk::Format::eR8G8B8A8Unorm, config, 1u);
	if (!texture || texture->IsEmpty())
		return nullptr;

	uint8_t pixel[4] = { 0, 0, 0, 0 };
	texture->UpdateTextureData(pixel);
	if (!texture->MakeSampledImmutable())
		std::cerr << "[ AreaLightTextureManager ] WARNING: 占位图切只读失败,空闲槛位每次绑定都会走布局记录\n";
	return texture;
}

void AreaLightTextureManager::ReleaseSlot(BindlessIndex index)
{
	// 占位图的上传、切只读都会等 GPU:在锁外建,免得拿着写锁等,挡住各 Pass 的 Bind
	std::shared_ptr<Texture2D> placeholder;
	{
		SharedLockGuard guard(_mutex);
		placeholder = _placeholderTexture;
	}
	if (!placeholder && !VKCONTEXT->IsShutdown())
		placeholder = CreatePlaceholderTexture();

	std::shared_ptr<Texture2D> duplicate;	// 别的线程抢先建好了:多建的这张在锁外放掉(声明在锁之前,析构在锁之后)
	LockGuard guard(_mutex);
	if (!_placeholderTexture)
		_placeholderTexture = placeholder;
	else if (placeholder != _placeholderTexture)
		duplicate = std::move(placeholder);

	if (index >= _entrys.size())
		return;

	// 占位图建不出来(设备已经关了等):槛位里留着旧描述符(对象仍然有效,只是晚些释放),照常回收槛位
	if (_placeholderTexture)
	{
		_entrys[index] = _placeholderTexture->GetDescBindEntry(vk::ImageAspectFlagBits::eColor);
		_snapshot.reset();
	}
	_idleSlot.push(index);
}

AreaLightTextureManager::AreaLightTextureManager() {
	_aspect = vk::ImageAspectFlagBits::eColor;
	// 单例一直活到进程退出:设备销毁前由 VKContext 回调释放它持有的描述符和占位图
	VKCONTEXT->AddShutdownCallback([this] { Release(); });
}

void AreaLightTextureManager::Release()
{
	{
		std::lock_guard dirtyGuard(_dirtyMutex);
		_dirtyTextures.clear();
	}

	std::vector<TextureDescBindEntry> entries;
	std::shared_ptr<Texture2D> placeholder;
	std::shared_ptr<const TextureArraySnapshot> snapshot;
	{
		LockGuard guard(_mutex);
		snapshot = std::move(_snapshot);
		for (const auto& [tex, index] : _textureEntrys)
			tex->_areaLightBindlessRegistered.store(false, std::memory_order_seq_cst);
		_textureEntrys.clear();
		entries.swap(_entrys);
		std::queue<uint32_t>().swap(_idleSlot);
		placeholder = std::move(_placeholderTexture);
	}
	// 锁外放掉:image / view / sampler 释放时会走 Retire;占位图析构时还会回调 UnregisterTexture
	entries.clear();
	snapshot.reset();
	placeholder.reset();
}
