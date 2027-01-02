#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/GlobalConfig.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine\VKCore\VulkanDevice.h"
#include "VulkanRenderEngine\VKWrapper\WrapperGeneral.h"
#include "VulkanRenderEngine/General/ImageLayoutWrapper.h"
#include "Texture2D.h"
#include "Texture3D.h"
#include "TextureCube.h"
#include "DynamicBlock.h"

template<typename T>
concept StringConvertable = !std::is_same_v<T, std::string>
&& requires(const T& value) {
	{ std::to_string(value) } -> std::convertible_to<std::string>;
};

enum class ShaderType {
	Vertex = 0,
	Geometry,
	Fragment,
	Compute,
	RayGen,
	Miss,
	ClosestHit,
	AnyHit,
	Intersection,
	Callable
};

struct BindingPoint;

struct HY_ENGINE_API PipelineConfig {

	struct VariableEntry {
		bool isVariable = false;
		uint32_t maxCount = 0;
	};

	vk::ShaderStageFlags defaultShaderStageFlags;

	// ---------- 从源码编译时可选的动态宏定义 ----------
	std::map<std::string, std::string> defines = {
		{ "HY_OCT_NORMALS", GlobalConfig::OctahedralGBufferNormals ? "1" : "0" }
	};

	template <StringConvertable T>
	void AddDefineMacro(const std::string& name, const T& value) { AddDefineMacro(name, std::to_string(value)); }
	void AddDefineMacro(const std::string& name, const std::string& value = "");
	void RemoveDefineMarco(const std::string& name);

	// ---------- 资源布局 ----------
	std::vector<std::vector<vk::DescriptorSetLayoutBinding>> descriptorSetLayouts;
	std::vector<std::vector<vk::DescriptorBindingFlags>> bindingFlags;
	std::vector<VariableEntry> variableEntrys;
	std::vector<uint32_t> pushConstantSizes;

	PipelineConfig& AddUnifromBuffer(uint32_t binding, uint32_t set = 0);
	PipelineConfig& AddStorageBuffer(uint32_t binding, uint32_t set = 0);

	PipelineConfig& AddUnifromTexture(uint32_t binding, uint32_t set = 0);
	PipelineConfig& AddUnifromTexture(const BindingPoint& point);

	PipelineConfig& AddUnifromBufferArray(uint32_t binding, uint32_t count = 1, uint32_t set = 0);
	PipelineConfig& AddUnifromTextureArray(uint32_t binding, uint32_t count = 1, uint32_t set = 0);

	//可变纹理数组，用来支持bindless纹理，必须放在最后一个binding！同一个set中必须最后添加！
	PipelineConfig& AddUnifromVariableTextureArray(uint32_t binding, uint32_t maxCount = 1, uint32_t set = 0);

	PipelineConfig& AddDescriptor(uint32_t binding,
		vk::DescriptorType type, vk::ShaderStageFlags stageflags,
		uint32_t count = 1, uint32_t set = 0,
		vk::DescriptorBindingFlags flags = vk::DescriptorBindingFlagBits::eUpdateAfterBind | vk::DescriptorBindingFlagBits::ePartiallyBound
	);

	PipelineConfig& AddCameraUnifromDataBinding();
	PipelineConfig& AddBindlessMaterialTextureBinding();
	PipelineConfig& AddShadowBindlessMaterialTextureBinding();
	PipelineConfig& AddLightDataBinding();
	PipelineConfig& AddAnimationDataBinding();

	void AddPushConstant(uint32_t size);	// 添加推送常量范围（自动处理偏移量）
};

struct BindingPoint
{
	uint32_t binding;
	uint32_t set;
	bool operator==(const BindingPoint& other) const {
		return binding == other.binding && set == other.set;
	}
};
namespace std {
	template<>
	struct hash<BindingPoint> {
		size_t operator()(const BindingPoint& bp) const noexcept {
			uint64_t combined = (static_cast<uint64_t>(bp.set) << 32) | bp.binding;
			return std::hash<uint64_t>{}(combined);
		}
	};
}

namespace GeneralBindingPoint
{
	inline constexpr BindingPoint STBNVec2{ .binding = 0, .set = 6 }; // shader/Helper/STBN.comp
	static const BindingPoint Camera_Cur = BindingPoint{ .binding = 0, .set = 1 };
	static const BindingPoint Camera_Prev = BindingPoint{ .binding = 1, .set = 1 };

	static const BindingPoint Material_materials = BindingPoint{ .binding = 0, .set = 2 };
	static const BindingPoint Material_textures = BindingPoint{ .binding = 1, .set = 2 };

	static const BindingPoint Light_DirLightMetaData = BindingPoint{ .binding = 0, .set = 3 };
	static const BindingPoint Light_DirLightCascadeData = BindingPoint{ .binding = 1, .set = 3 };
	static const BindingPoint Light_PointLightMetaData = BindingPoint{ .binding = 2, .set = 3 };
	static const BindingPoint Light_SpotLightMetaData = BindingPoint{ .binding = 3, .set = 3 };
	static const BindingPoint Light_DirLightCascadeDistanceData = BindingPoint{ .binding = 4, .set = 3 };
	static const BindingPoint Light_AreaLightMetaData = BindingPoint{ .binding = 5, .set = 3 };
	static const BindingPoint Light_LTC1 = BindingPoint{ .binding = 6, .set = 3 };	// 面光源 LTC:逆变换矩阵
	static const BindingPoint Light_LTC2 = BindingPoint{ .binding = 7, .set = 3 };	// 面光源 LTC:GGX 范数/菲涅尔/球形视锥裁剪
	// 面光源阴影的 EVSM 矩图(RGBA16F,和 atlasShadow 同尺寸、同子图矩形)
	static const BindingPoint Light_AreaShadowEvsm = BindingPoint{ .binding = 8, .set = 3 };
	// 面光源纹理 bindless 数组。必须是本 set 里编号最大的 binding:可变长描述符数组只能放在最后
	static const BindingPoint Light_AreaLightTextures = BindingPoint{ .binding = 9, .set = 3 };

	static const BindingPoint Animation_MetaData = BindingPoint{ .binding = 0, .set = 4 };
	static const BindingPoint Animation_MatData = BindingPoint{ .binding = 1, .set = 4 };

	static const BindingPoint Animation_PrevMetaData = BindingPoint{ .binding = 2, .set = 4 };
	static const BindingPoint Animation_PrevMatData = BindingPoint{ .binding = 3, .set = 4 };

	static const BindingPoint Shadow_Material_materials = BindingPoint{ .binding = 0, .set = 5 };
	static const BindingPoint Shadow_Material_textures = BindingPoint{ .binding = 1, .set = 5 };
}

class BindingRecord;
struct DescriptorWriteBatch;

class HY_ENGINE_API Pipeline
{
public:
	struct DescriptorSetGroup;
	struct DescriptorSetLayoutData;

private:

	class DescriptorSetGroupPool
	{

	public:
		DescriptorSetGroupPool(uint32_t maxResNum = 256);
		void Clear();
		std::shared_ptr<DescriptorSetGroup> Fetch();
		bool Recycle(std::shared_ptr<DescriptorSetGroup> setGroup);	// 回收

	private:
		std::unordered_set<std::shared_ptr<DescriptorSetGroup>> _iDleList;
		std::unordered_set<std::shared_ptr<DescriptorSetGroup>> _datas;
		uint32_t _maxResNum = 50;
		SpinLock _mutex;
	};
	struct DescriptorSetGroupHolder
	{
		std::weak_ptr<DescriptorSetLayoutData> parent;
		std::shared_ptr<DescriptorSetGroup> data;
		DescriptorSetGroupHolder() {}
		DescriptorSetGroupHolder(std::weak_ptr<DescriptorSetLayoutData> parent, std::shared_ptr<DescriptorSetGroup> data);
		~DescriptorSetGroupHolder();
	};

public:
	struct DescriptorSetGroup {
		VKCore::VulkanDevice* device;
		std::vector<vk::DescriptorSet> sets;

		// 这组 set 上次给贴图数组 binding 写了什么：下次拿到这组时内容一样就不重写。
		// 一组 set 从 Fetch 到 Recycle 只有一次 Bind 在用，读写不用加锁
		struct ArrayWriteRecord
		{
			uint32_t set = 0;
			uint32_t binding = 0;
			uint64_t version = 0;					// 写入时快照的版本；0 = 内容不可信（下次必须整段写）
			std::vector<vk::ImageLayout> layouts;	// 每个元素写进去时的布局
		};
		std::vector<ArrayWriteRecord> arrayWriteRecords;	// 一般就 1~2 项，线性查
		ArrayWriteRecord& GetArrayWriteRecord(uint32_t set, uint32_t binding);

		DescriptorSetGroup(VKCore::VulkanDevice* device, const std::vector<vk::DescriptorSet>& sets);
		~DescriptorSetGroup();
	};

	struct DescriptorSetLayoutData :public std::enable_shared_from_this<DescriptorSetLayoutData>
	{
		VKCore::VulkanDevice* device;
		std::vector<vk::DescriptorSetLayout> setLayouts;
		DescriptorSetGroupPool setGroupPool;

		struct SetLayoutInfo {
			bool isNullSet = false;
			bool isVariable = false;
			uint32_t variableCount = 0;
		};
		std::vector<SetLayoutInfo> setLayoutInfos;

		DescriptorSetLayoutData(VKCore::VulkanDevice* device, const std::vector<vk::DescriptorSetLayout>& setLayouts);
		~DescriptorSetLayoutData();
		bool GetDescriptorSetGroup(DescriptorSetGroupHolder& holder);
	};

public:
	Pipeline() = default;
	virtual ~Pipeline();

	// 禁止拷贝，允许移动
	Pipeline(const Pipeline&) = delete;
	Pipeline& operator=(const Pipeline&) = delete;
	Pipeline(Pipeline&& other) noexcept;
	Pipeline& operator=(Pipeline&& other) noexcept;

	// ---------- 绑定 ----------
	virtual void Bind(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, BindingRecord& bindingRecord);

	// ---------- Getter ----------
	vk::Pipeline GetHandle() const;
	vk::PipelineLayout GetLayout() const;
	const std::vector<vk::DescriptorSetLayout>& GetDescriptorSetLayout() const;
	VKCore::VulkanDevice* GetDevice() const;
	bool IsValid() const;

	static std::tuple<std::vector<uint32_t>, bool> ReadSPIRVFromSourcePath(const std::string& path, ShaderType type, const std::map<std::string, std::string>& defines = {});
	static std::tuple<std::vector<uint32_t>, bool> ReadSPIRVFromSourceCode(const std::string& sourceCode, ShaderType type, const std::map<std::string, std::string>& defines = {});
	static std::tuple<std::vector<uint32_t>, bool> ReadSPIRVBinaryPath(const std::string& path);

	virtual void Release();

public:
	// 推送常量
	void SetPushConstants(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, const void* data, uint32_t size, uint32_t offset = 0);

protected:
	// ---------- 工具函数 ----------
	vk::Result CreateShaderModule(const std::vector<uint32_t>& code, vk::ShaderModule& outModule);
	vk::Result CreatePipelineLayout(const PipelineConfig& config);
	vk::Result CreateDescriptorSetLayout(const std::vector<std::vector<vk::DescriptorSetLayoutBinding>>& bindings, const std::vector<std::vector<vk::DescriptorBindingFlags>>& bindingFlags, std::vector<vk::DescriptorSetLayout>& outLayouts);
	vk::Result CreateDescriptorSets(const std::vector<std::vector<vk::DescriptorBindingFlags>>& bindingFlags, const std::vector<PipelineConfig::VariableEntry>& variableEntrys);

protected:
	// ---------- 成员变量 ----------
	VKCore::VulkanDevice* m_device = nullptr;
	vk::Pipeline m_pipeline = VK_NULL_HANDLE;
	vk::PipelineLayout m_layout = VK_NULL_HANDLE;
	std::shared_ptr<DescriptorSetLayoutData> m_descriptorSetLayouts;
	vk::PipelineBindPoint m_bindPoint;
	ImageLayout::BindStage m_bindStage;
	std::string m_debugName;
};

class HY_ENGINE_API BindingRecord
{

public:
	struct UniformBlockEntry
	{
		std::shared_ptr<UniformBlock> block;
		std::shared_ptr<VKWrapper::VmaBuffer> buffer;
	};

	struct StorageBlockEntry
	{
		std::shared_ptr<StorageBlock> block;
		std::shared_ptr<VKWrapper::VmaBuffer> buffer;
	};

	struct UniformTextureEntry
	{
		std::shared_ptr<Texture2D> texture;
		vk::ImageAspectFlags aspect;
		TextureDescBindEntry descEntry;
	};

	struct UniformTextureCubeEntry
	{
		std::shared_ptr<TextureCube> texture;
		vk::ImageAspectFlags aspect;
		TextureDescBindEntry descEntry;
	};

	struct UniformTextureArrayEntry
	{
		std::shared_ptr<ITextureArrayProvider> provider;
		std::shared_ptr<const TextureArraySnapshot> snapshot;	// 上次 Bind 用的快照（持有里面的 view / sampler）
	};

	struct StorageImageEntry
	{
		std::shared_ptr<Texture2D> texture;
		vk::ImageAspectFlags aspect;
		TextureDescBindEntry descEntry;
		uint32_t baseLevel = 0;
		uint32_t levelCount = UINT32_MAX;
	};

	struct StorageImageArrayEntry
	{
		std::vector<StorageImageEntry> entrys;
	};

	struct StorageImage2DArrayEntry
	{
		std::shared_ptr<Texture2DArray> image2DArray;
		vk::ImageAspectFlags aspect;
		TextureDescBindEntry descEntry;
		uint32_t baseLevel = 0;
		uint32_t levelCount = UINT32_MAX;
	};

	struct StorageImageCubeEntry
	{
		std::shared_ptr<TextureCube> imageCube;
		vk::ImageAspectFlags aspect;
		TextureDescBindEntry descEntry;
	};

	struct AccelerationStructureEntry
	{
		vk::AccelerationStructureKHR handle;
	};

	struct UniformTexture3DEntry
	{
		std::shared_ptr<Texture3D> texture;
		vk::ImageAspectFlags aspect;
		TextureDescBindEntry descEntry;
	};

	struct UniformTexture2DArrayEntry
	{
		std::shared_ptr<Texture2DArray> texture;
		vk::ImageAspectFlags aspect;
		TextureDescBindEntry descEntry;
	};

	struct StorageImage3DEntry
	{
		std::shared_ptr<Texture3D> texture;
		vk::ImageAspectFlags aspect;
		TextureDescBindEntry descEntry;
		uint32_t baseLevel = 0;
		uint32_t levelCount = UINT32_MAX;
	};

	struct BindingEntry
	{
		enum class DataType {
			UniformBlock = 0, StorageBlock,
			UniformTex, UniformTexCube, UniformTexArray,
			StorageImage, StorageImageArray, StorageImage2DArray, StorageImageCube,
			AccelerationStructure,
			UniformTex3D, StorageImage3D, UniformTex2DArray
		};
		DataType type;
		std::variant<
			UniformBlockEntry, StorageBlockEntry,
			UniformTextureEntry, UniformTextureCubeEntry, UniformTextureArrayEntry,
			StorageImageEntry, StorageImageArrayEntry, StorageImage2DArrayEntry, StorageImageCubeEntry,
			AccelerationStructureEntry,
			UniformTexture3DEntry, StorageImage3DEntry, UniformTexture2DArrayEntry>
			data;
	};

public:
	BindingRecord() = default;

public:
	// UBO、SSBO关联，以下方法仅记录绑定关系，不执行cmd，需调用Bind生效最新的配置

	// 设置绑定点数据，单个绑定点只能绑定一种类型的数据，已有的绑定点会被替换
	void SetUniformBlock(const std::shared_ptr<UniformBlock>& uniformBlock, uint32_t binding, uint32_t set = 0);
	void SetStorageBlock(const std::shared_ptr<StorageBlock>& storageBlock, uint32_t binding, uint32_t set = 0);
	void SetUniformTexture(const std::shared_ptr<Texture2D>& uniformTex, vk::ImageAspectFlags aspect, uint32_t binding, uint32_t set = 0);
	void SetUniformTextureCube(const std::shared_ptr<TextureCube>& uniformTexCube, vk::ImageAspectFlags aspect, uint32_t binding, uint32_t set = 0);
	void SetUniformTextureArray(const std::shared_ptr<ITextureArrayProvider>& provider, uint32_t binding, uint32_t set = 0);
	void SetUniformTextureArray(const std::vector<std::shared_ptr<Texture2D>>& array, vk::ImageAspectFlags aspect, uint32_t binding, uint32_t set = 0);
	void SetUniformTexture3D(const std::shared_ptr<Texture3D>& uniformTex, vk::ImageAspectFlags aspect, uint32_t binding, uint32_t set = 0);
	void SetUniformTexture2DArray(const std::shared_ptr<Texture2DArray>& uniformTex, vk::ImageAspectFlags aspect, uint32_t binding, uint32_t set = 0);
	void SetStorageImage3D(const std::shared_ptr<Texture3D>& storageImage, vk::ImageAspectFlags aspect, uint32_t binding, uint32_t set = 0);

	// 获取绑定点上的Buffer，绑定点未绑定或者和指定类型不同时，则创建新的Buffer/Texture并绑定
	std::shared_ptr<UniformBlock> GetUniformBlock(uint32_t binding, uint32_t set = 0);
	std::shared_ptr<StorageBlock> GetStorageBlock(uint32_t binding, uint32_t set = 0);

	// 和Get的区别在于不会自动创建
	std::shared_ptr<UniformBlock> FindUniformBlock(uint32_t binding, uint32_t set = 0);
	std::shared_ptr<StorageBlock> FindStorageBlock(uint32_t binding, uint32_t set = 0);
	std::shared_ptr<Texture2D> FindUniformTexture(uint32_t binding, uint32_t set = 0);
	std::shared_ptr<ITextureArrayProvider> FindUniformTextureArray(uint32_t binding, uint32_t set = 0);


	void SetUniformBlock(const std::shared_ptr<UniformBlock>& uniformBlock, const BindingPoint& bp);
	void SetStorageBlock(const std::shared_ptr<StorageBlock>& storageBlock, const BindingPoint& bp);
	void SetUniformTexture(const std::shared_ptr<Texture2D>& uniformTex, vk::ImageAspectFlags aspect, const BindingPoint& bp);
	void SetUniformTextureCube(const std::shared_ptr<TextureCube>& uniformTexCube, vk::ImageAspectFlags aspect, const BindingPoint& bp);
	void SetUniformTextureArray(const std::shared_ptr<ITextureArrayProvider>& provider, const BindingPoint& bp);
	void SetUniformTextureArray(const std::vector<std::shared_ptr<Texture2D>>& array, vk::ImageAspectFlags aspect, const BindingPoint& bp);
	void SetUniformTexture3D(const std::shared_ptr<Texture3D>& uniformTex, vk::ImageAspectFlags aspect, const BindingPoint& bp);
	void SetUniformTexture2DArray(const std::shared_ptr<Texture2DArray>& uniformTex, vk::ImageAspectFlags aspect, const BindingPoint& bp);
	void SetStorageImage3D(const std::shared_ptr<Texture3D>& storageImage, vk::ImageAspectFlags aspect, const BindingPoint& bp);

	std::shared_ptr<UniformBlock> GetUniformBlock(const BindingPoint& bp);
	std::shared_ptr<StorageBlock> GetStorageBlock(const BindingPoint& bp);

	std::shared_ptr<UniformBlock> FindUniformBlock(const BindingPoint& bp);
	std::shared_ptr<StorageBlock> FindStorageBlock(const BindingPoint& bp);
	std::shared_ptr<Texture2D> FindUniformTexture(const BindingPoint& bp);
	std::shared_ptr<ITextureArrayProvider> FindUniformTextureArray(const BindingPoint& bp);

public:
	void SetCameraUnifromData(const std::shared_ptr<UniformBlock>& curCmaeraUBO, const std::shared_ptr<UniformBlock>& prevCameraUBO);
	void SetBindlessMaterialTexture(const std::shared_ptr<StorageBlock>& materials, const std::shared_ptr<ITextureArrayProvider>& textures);
	void SetShadowBindlessMaterialTexture(const std::shared_ptr<StorageBlock>& materials, const std::shared_ptr<ITextureArrayProvider>& textures);
	void SetLightStorageData(
		const std::shared_ptr<StorageBlock>& _ssbo_dirLightMeta,
		const std::shared_ptr<StorageBlock>& _ssbo_dirLightCascade,
		const std::shared_ptr<StorageBlock>& _ssbo_pointLightMeta,
		const std::shared_ptr<StorageBlock>& _ssbo_spotLightMeta,
		const std::shared_ptr<StorageBlock>& _ssbo_dirLightCascadeDistances,
		const std::shared_ptr<StorageBlock>& _ssbo_areaLightMeta = nullptr,
		const std::shared_ptr<Texture2D>& _ltc1 = nullptr,
		const std::shared_ptr<Texture2D>& _ltc2 = nullptr,
		// 面光源纹理 bindless 数组:默认传 nullptr 就跳过绑定(没有纹理面光源的场景不用管这个参数)
		const std::shared_ptr<ITextureArrayProvider>& _areaLightTextures = nullptr,
		// 面光源 EVSM 矩图:只要 shader 里 include 了 lightingssboDef.comp 就必须绑定(描述符布局里声明了 binding 8),
		// 传 nullptr 会在绘制时报 "descriptor not written"
		const std::shared_ptr<Texture2D>& _areaShadowEvsm = nullptr
	);

private:
	void BindAllEntry(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage);
	void BindEntry(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, const BindingPoint& point, BindingEntry& entry, DescriptorWriteBatch& batch);
	void BindUniformBlock(UniformBlockEntry& entry, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindStorageBlock(StorageBlockEntry& entry, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindUniformTexture(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, UniformTextureEntry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindUniformTextureArray(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, UniformTextureArrayEntry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindUniformTextureCube(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, UniformTextureCubeEntry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindStorageImage(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, StorageImageEntry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindStorageImageArray(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, StorageImageArrayEntry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindStorageImage2DArray(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, StorageImage2DArrayEntry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindStorageImageCube(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, StorageImageCubeEntry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	template<class Entry>
	void BindSampledTexture(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, Entry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindStorageImage3D(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmdBuffer, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, ImageLayout::BindStage& bindStage, StorageImage3DEntry& entry, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);
	void BindAccelerationStructure(AccelerationStructureEntry& entry, std::shared_ptr<Pipeline::DescriptorSetGroup>& data, uint32_t binding, uint32_t set, DescriptorWriteBatch& batch);

protected:
	std::unordered_map<BindingPoint, BindingEntry> m_bindingData;

	friend Pipeline;
};