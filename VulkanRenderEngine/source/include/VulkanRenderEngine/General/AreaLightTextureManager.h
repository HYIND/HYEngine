#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "CriticalSectionLock.h"

#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <queue>

// 面光源纹理专属的 bindless 管理器,和材质纹理(BindlessTextureManager)完全独立、互不干扰:
// - 不共享索引空间,材质数量变化不会影响面光源纹理槛位规划
// - 面光源纹理数量规模和材质数量规模天然不同,分开管理语义更清晰
// 接口和实现都照抄 BindlessTextureManager(IndirectDrawManager.h/.cpp)的模式,
// 只是服务对象换成面光源纹理,挂在 Light 的 binding 组下(Light_AreaLightTextures),
// 不走材质那边的 Material_textures / Shadow_Material_textures。
class HY_ENGINE_API AreaLightTextureManager : public ITextureArrayProvider
{
	static std::shared_ptr<Texture2D> _placeholderTexture;

public:
	static std::shared_ptr<AreaLightTextureManager> Instance();

	// 空贴图(IsEmpty,例如原图加载失败)不注册,返回 BindlessIndexNull
	BindlessIndex RegisterOrUpdateTexture(const std::shared_ptr<Texture2D>& tex);
	BindlessIndex RegisterOrUpdateTexture(const Texture2D* tex);
	BindlessIndex GetTextureIndex(const std::shared_ptr<Texture2D>& tex);
	BindlessIndex GetTextureIndex(const Texture2D* tex);
	void UnregisterTexture(const std::shared_ptr<Texture2D>& tex);
	void UnregisterTexture(const Texture2D* tex);

	std::vector<TextureDescBindEntry> GetTextureDescBindEntrys() const;
	// 整张表的快照:表没变就返回同一份(只多一次引用计数),表一变就作废、下次用时重建并换新版本号
	std::shared_ptr<const TextureArraySnapshot> GetSnapshot() const override;

	void MarkDirty(const Texture2D* tex);
	uint32_t RefreshChangedTextures();

public:
	void ReleaseSlot(BindlessIndex index);
	// 设备销毁前(VKContext::Shutdown 回调):清空整张表和占位图
	void Release();

private:
	AreaLightTextureManager();
	static std::shared_ptr<Texture2D> CreatePlaceholderTexture();

private:
	std::vector<TextureDescBindEntry> _entrys;
	std::unordered_map<const Texture2D*, uint32_t> _textureEntrys;

	std::queue<uint32_t> _idleSlot;

	mutable SharedLock _mutex;
	mutable std::shared_ptr<const TextureArraySnapshot> _snapshot;	// 改 _entrys 的地方都在写锁里清掉它

	std::unordered_set<const Texture2D*> _dirtyTextures;
	std::mutex _dirtyMutex;
};
