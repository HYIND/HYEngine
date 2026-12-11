#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/LightShadowDepthPass.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/General/AreaLightTextureManager.h"
#include "VulkanRenderEngine/Base/Texture2D.h"

constexpr uint32_t batch_max = 16;

struct alignas(16) DirLightMetaInfo {
	alignas(16) glm::vec3 direction;
	alignas(16) glm::vec3 color;

	float luxIntensity;

	uint32_t castShadow;
	int cascadeFirst;
	int cascadeCount;

	uint32_t volumeLightEnable = 0;
	uint32_t volumeLightEffectByAtmospher = 0;
	float volumetricScatteringIntensity;

	// 阴影距离渐隐区间（相机视空间深度，米）：深度 <= start 完整阴影，>= end 不算阴影，中间渐隐。
	// 阴影距离没有被相机远平面截断时两者都设成极大值，即不渐隐（远平面以外本来就看不到）。
	// 和 lightingssboDef.comp 的 DirLight 对齐：volumetricScatteringIntensity 在 52，这两个在 56 / 60，结构体仍是 64 字节
	float shadowFadeStart = 3.0e38f;
	float shadowFadeEnd = 3.0e38f;

	// 法线偏移（texel），偏移 64；结构体按 16 对齐到 80 字节，和 GLSL std430 一致
	float shadowNormalBias = 1.0f;

	// 阴影调试：这盏灯就是编辑器里选中的那盏（偏移 68，结构体仍是 80 字节）
	uint32_t shadowDebug = 0;
};
static_assert(sizeof(DirLightMetaInfo) == 80);
static_assert(offsetof(DirLightMetaInfo, shadowNormalBias) == 64);
static_assert(offsetof(DirLightMetaInfo, shadowDebug) == 68);

struct alignas(16) DirLightCascadeInfo {
	alignas(16) glm::mat4 lightSpaceMatrix;
	int atlasX;
	int atlasY;
	int atlasWidth;
	int atlasHeight;
};

struct alignas(16) SpotLightMetaInfo {
	alignas(16) glm::vec3 position;
	alignas(16) glm::vec3 color;
	alignas(16) glm::vec3 direction;

	float cdIntensity;

	uint32_t castShadow;
	float cutOff;
	float outerCutOff;

	float radius;

	int atlasX;
	int atlasY;
	int atlasWidth;
	int atlasHeight;

	uint32_t volumeLightEnable = 0;
	uint32_t volumeLightEffectByAtmospher = 0;
	float volumetricScatteringIntensity;

	// 法线偏移（texel），占用 mat4 前原有的 4 字节空隙（偏移 92），结构体大小不变
	float shadowNormalBias = 1.0f;

	alignas(16) glm::mat4 lightSpaceMatrix;
};
static_assert(sizeof(SpotLightMetaInfo) == 160);
static_assert(offsetof(SpotLightMetaInfo, shadowNormalBias) == 92);

// 面光源(LTC):阴影用虚拟聚光灯视锥,字段布局和 SpotLightMetaInfo 的阴影部分(castShadow/atlas.../lightSpaceMatrix)一致
struct alignas(16) AreaLightMetaInfo {
	alignas(16) glm::vec3 position;
	alignas(16) glm::vec3 color;
	alignas(16) glm::vec3 right;	// 单位向量,矩形宽度方向(已含 Transform 旋转)
	alignas(16) glm::vec3 up;		// 单位向量,矩形高度方向

	float cdIntensity;
	float width;
	float height;
	uint32_t twoSided = 0;

	// 纹理面光源:bindless 数组下标,AreaLightTextureManager 分配;没有纹理(纯色光源)时是 BindlessIndexNull
	uint32_t textureIndex = BindlessIndexNull;

	float shadowNormalBias = 1.0f;

	uint32_t castShadow = 0;
	int atlasX = 0;
	int atlasY = 0;
	int atlasWidth = 0;
	int atlasHeight = 0;

	// EVSM 指数 c(阴影图存 e^{c·d}):写入端和读取端必须一致,所以只在这里定义,两边都从 SSBO 拿
	float shadowEvsmExponent = 0.0f;

	alignas(16) glm::mat4 lightSpaceMatrix;
};
// 和 lightingssboDef.comp 的 AreaLight 一一对齐:vec3 在 std430 里只占 12 字节、不补齐,
// 所以 cdIntensity 落在 60 而不是 64,lightSpaceMatrix 前的 8 字节是垫片。改字段顺序时这几个断言会立刻炸
static_assert(sizeof(AreaLightMetaInfo) == 176);
static_assert(offsetof(AreaLightMetaInfo, cdIntensity) == 60);
static_assert(offsetof(AreaLightMetaInfo, textureIndex) == 76);
static_assert(offsetof(AreaLightMetaInfo, shadowNormalBias) == 80);
static_assert(offsetof(AreaLightMetaInfo, castShadow) == 84);
static_assert(offsetof(AreaLightMetaInfo, atlasHeight) == 100);
static_assert(offsetof(AreaLightMetaInfo, shadowEvsmExponent) == 104);
static_assert(offsetof(AreaLightMetaInfo, lightSpaceMatrix) == 112);

// 面光源 EVSM 的写入参数:按视口索引取,和 AMDViewport_AreaLightshadow.fs 的 vec4 props[] 对应
struct alignas(16) AreaLightShadowProp {
	float evsmExponent;
	float padding[3];
};

struct alignas(16) PointLightMetaInfo {
	alignas(16) glm::vec3 position;
	alignas(16) glm::vec3 color;
	alignas(16) glm::vec2 atlasStart[6];
	alignas(16) glm::vec2 atlasSize[6];
	uint32_t castShadow;
	float cdIntensity;
	float radius;

	uint32_t volumeLightEnable = 0;
	uint32_t volumeLightEffectByAtmospher = 0;
	float volumetricScatteringIntensity;

	// 法线偏移（texel），占用结构体末尾原有的空隙（偏移 152），结构体大小不变
	float shadowNormalBias = 1.0f;
};
static_assert(sizeof(PointLightMetaInfo) == 160);
static_assert(offsetof(PointLightMetaInfo, shadowNormalBias) == 152);

// 阴影深度偏移的常量项（× 深度格式的最小可分辨差 r，D32F 下 r ≈ 2^(e-23)），只用来吸收光栅化和 shader 里矩阵运算的浮点误差；
// 真正的偏移靠斜率项（每盏灯的 shadowSlopeBias）和接收端的法线偏移
constexpr float kShadowDepthBiasConstant = 4.0f;

// 点光源 cube 每个面的透视投影近平面，必须和 lightingHelper.comp 的 kPointShadowNearPlane 一致
constexpr float kPointShadowNearPlane = 0.1f;

// ---------------- 面光源 EVSM 参数 ----------------
// 指数 c:阴影图里存 e^{c·d}(d 是 [0,1] 归一化线性深度)。太大 e^{2c} 会撞上 half float 上限(65504,所以 c < 5.5),
// 太小则深度差被压平、切比雪夫上界失去区分度。5.0 是 EVSM 的常规取值(HDRP 的 EVSM Exponent 默认也是这个量级)。
// 这个常量只是「AreaLightData / AreaLight 里同名参数的默认值对照」,运行时一律取 light->GetShadowEvsmExponent(),
// 不再直接用它写 SSBO —— 否则编辑器里调了也不会生效
constexpr float kAreaShadowEvsmExponent = 5.0f;
// 模糊半径:软阴影的「软」全部来自这里(EVSM 不再按遮挡距离算半影),这是唯一还能体现「面积」的地方。
//
// 半径必须以「子图宽度的比例」给,不能按「每米多少 texel」给 —— 之前写成 lightRadiusWorld * 6,
// 隐含假设是 1 米 ≈ 6 texel;实际在 1024 子图、150° 锥角、接收点 2m 处一个 texel 是 2*2*tan75/1024 ≈ 14.6mm,
// 也就是每米约 68 texel。半径被低估了一个数量级,EVSM 的矩几乎没被摊开,切比雪夫的方差全靠 bias 撑着,
// 结果就是退化成硬边 + 跟着阴影图 texel 走的阶梯(这就是上一版画面里看到的样子)。
//
// 改成比例之后有两个附带好处:改 shadowMapSize 观感不变(只改细节量),以及换锥角不会偷偷改软硬度。
constexpr float kAreaShadowBlurUVFraction = 0.02f;		// 半径 1m 的灯 => 子图宽度的 2%
constexpr float kAreaShadowBlurReferenceRadius = 1.0f;	// 上面这个比例的参考灯半径
constexpr float kAreaShadowBlurRadiusMin = 3.0f;
constexpr float kAreaShadowBlurRadiusMax = 48.0f;		// 三角核 2r+1 taps,再大会拖慢(每帧只在子图内跑)
// 模糊次数(H/V 各一遍算一次)。2 次能得到比较接近高斯的核;再多收益很低,因为半径已经带了尺寸信息
constexpr int kAreaShadowBlurIterations = 2;

static bool GetCubeViewPorts(std::array<DynamicViewport, 6>& viewports, const std::shared_ptr<PointLightInfo>& info, const AtlasMap& atlasShadowMap)
{
	if (!info || !info->atlas)
		return false;

	for (int i = 0; i < 6; i++)
	{
		AtlasMap::AtlasRect rect;
		if (!atlasShadowMap.GetSpace(info->atlas->ids[i], rect))
			return false;

		viewports[i].x = rect.x;
		viewports[i].y = rect.y;
		viewports[i].width = rect.width;
		viewports[i].height = rect.height;
	}
	return true;
}

static inline void writePaddingCount(std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, uint32_t count, std::shared_ptr<StorageBlock>& ssbo) {
	glm::ivec4 padding = glm::ivec4(count, 0.f, 0.f, 0.f);
	ssbo->WriteDataAsync(cmd, &padding, sizeof(padding), 0);
};

// 阴影距离最后这一段做渐隐，避免在阴影距离处出现一条硬边
constexpr float kDirShadowFadeRatio = 0.1f;

static void SetupDirLightData(
	std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	std::shared_ptr<StorageBlock>& meta_ssbo,
	std::shared_ptr<StorageBlock>& cascade_ssbo,
	std::shared_ptr<StorageBlock>& cascadeDstances_ssbo,
	const std::vector<std::shared_ptr<DirLightInfo>>& dirLights,
	const std::shared_ptr<AtlasMap>& atlasShadowMap,
	float cameraFarPlane,
	uint32_t shadowDebugEntity
)
{

	uint32_t cascadeOffset = 0;
	std::vector<DirLightMetaInfo> dirLightMetaInfos;
	std::vector<DirLightCascadeInfo> dirLightCascadeInfos;
	std::vector<float> dirLightCascadeDistances;
	for (auto& info : dirLights)
	{
		if (!info || !info->light)
			continue;

		auto& light = info->light;

		DirLightMetaInfo metainfo;
		metainfo.direction = light->GetDirection();
		metainfo.color = light->GetColor();

		metainfo.luxIntensity = light->GetIntensity();

		metainfo.volumeLightEnable = uint32_t(light->GetVolumeLightEnable());
		metainfo.volumeLightEffectByAtmospher = uint32_t(light->GetVolumeLightEffectByAtmospher());
		metainfo.volumetricScatteringIntensity = light->GetVolumetricScatteringIntensity();
		metainfo.shadowNormalBias = light->GetShadowNormalBias();
		// 阴影调试只对选中的那盏方向光生效（RenderLight 不可见的灯根本不会进这个列表）
		metainfo.shadowDebug = (shadowDebugEntity != UINT32_MAX && info->entityId == shadowDebugEntity) ? 1u : 0u;

		metainfo.castShadow = info->light->GetCastShadow() || !info->cascades.empty();
		if (metainfo.castShadow)
		{
			std::vector<DirLightCascadeInfo> cascadeInfos;
			cascadeInfos.reserve(info->cascades.size());
			for (auto& cascade : info->cascades)
			{

				AtlasMap::AtlasRect rect;
				if (!atlasShadowMap->GetSpace(cascade.id, rect))
					continue;

				DirLightCascadeInfo cascadeinfo;
				cascadeinfo.atlasX = rect.x;
				cascadeinfo.atlasY = rect.y;
				cascadeinfo.atlasWidth = rect.width;
				cascadeinfo.atlasHeight = rect.height;
				cascadeinfo.lightSpaceMatrix = cascade.lightSpaceMatrix;

				cascadeInfos.push_back(cascadeinfo);
				dirLightCascadeDistances.push_back(cascade.cascadePlaneDistance);
			}

			metainfo.cascadeFirst = cascadeOffset;
			metainfo.cascadeCount = cascadeInfos.size();

			if (!cascadeInfos.empty())
				dirLightCascadeInfos.append_range(cascadeInfos);

			cascadeOffset += metainfo.cascadeCount;

			// 阴影距离比相机远平面近时，最后一级的远端就是阴影距离：在它前面的 10% 渐隐到无阴影
			if (!info->cascades.empty())
			{
				const float shadowFar = info->cascades.back().cascadePlaneDistance;
				if (shadowFar < cameraFarPlane)
				{
					metainfo.shadowFadeEnd = shadowFar;
					metainfo.shadowFadeStart = shadowFar * (1.0f - kDirShadowFadeRatio);
				}
			}
		}
		else
		{
			metainfo.cascadeFirst = 0;
			metainfo.cascadeCount = 0;
		}

		dirLightMetaInfos.push_back(metainfo);
	}

	meta_ssbo->SetSizeAsync(cmd, 16 + dirLightMetaInfos.size() * sizeof(DirLightMetaInfo));
	writePaddingCount(cmd, dirLightMetaInfos.size(), meta_ssbo);
	meta_ssbo->Barrier(cmd, BufferUsage::TransferWrite);
	meta_ssbo->WriteDataAsync(cmd, dirLightMetaInfos.data(), dirLightMetaInfos.size() * sizeof(DirLightMetaInfo), 16);

	cascade_ssbo->SetSizeAsync(cmd, 16 + dirLightCascadeInfos.size() * sizeof(DirLightCascadeInfo));
	writePaddingCount(cmd, dirLightCascadeInfos.size(), cascade_ssbo);
	cascade_ssbo->Barrier(cmd, BufferUsage::TransferWrite);
	cascade_ssbo->WriteDataAsync(cmd, dirLightCascadeInfos.data(), dirLightCascadeInfos.size() * sizeof(DirLightCascadeInfo), 16);

	cascadeDstances_ssbo->WriteDataAsync(cmd, dirLightCascadeDistances.data(), dirLightCascadeDistances.size() * sizeof(float));
}

static void SetupPointLightData(
	std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	std::shared_ptr<StorageBlock>& meta_ssbo,
	const std::vector<std::shared_ptr<PointLightInfo>>& pointLights,
	const std::shared_ptr<AtlasMap>& atlasShadowMap)
{

	std::vector<PointLightMetaInfo> pointLightMetaInfos;
	for (auto& info : pointLights)
	{
		auto light = info->light;
		bool castShadow = light->GetCastShadow();

		std::array<DynamicViewport, 6> viewports;
		if (castShadow && !GetCubeViewPorts(viewports, info, *atlasShadowMap))
			continue;

		PointLightMetaInfo metainfo;
		metainfo.position = light->GetPosition();
		metainfo.color = light->GetColor();
		metainfo.castShadow = castShadow;
		metainfo.cdIntensity = light->GetIntensity();
		metainfo.radius = light->GetRadius();
		metainfo.volumeLightEnable = uint32_t(light->GetVolumeLightEnable());
		metainfo.volumeLightEffectByAtmospher = uint32_t(light->GetVolumeLightEffectByAtmospher());
		metainfo.volumetricScatteringIntensity = light->GetVolumetricScatteringIntensity();
		metainfo.shadowNormalBias = light->GetShadowNormalBias();
		for (int i = 0; i < 6; i++)
		{
			auto& viewport = viewports[i];
			metainfo.atlasStart[i] = glm::vec2(viewport.x, viewport.y);
			metainfo.atlasSize[i] = glm::vec2(viewport.width, viewport.height);
		}
		pointLightMetaInfos.push_back(metainfo);
	}

	meta_ssbo->SetSizeAsync(cmd, 16 + pointLightMetaInfos.size() * sizeof(PointLightMetaInfo));
	writePaddingCount(cmd, pointLightMetaInfos.size(), meta_ssbo);
	meta_ssbo->Barrier(cmd, BufferUsage::TransferWrite);
	meta_ssbo->WriteDataAsync(cmd, pointLightMetaInfos.data(), pointLightMetaInfos.size() * sizeof(PointLightMetaInfo), 16);
}

static void SetupSpotLightData(
	std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	std::shared_ptr<StorageBlock>& meta_ssbo,
	const std::vector<std::shared_ptr<SpotLightInfo>>& spotLights,
	const std::shared_ptr<AtlasMap>& atlasShadowMap)
{

	std::vector<SpotLightMetaInfo> spotLightMetaInfos;
	for (auto& info : spotLights)
	{
		if (!info || !info->light)
			continue;

		auto light = info->light;
		bool castShadow = light->GetCastShadow();

		AtlasMap::AtlasRect rect;
		if (castShadow && (!info->atlas || !atlasShadowMap->GetSpace(info->atlas->id, rect)))
			continue;

		SpotLightMetaInfo metainfo;
		metainfo.position = light->GetPosition();
		metainfo.color = light->GetColor();
		metainfo.cdIntensity = light->GetIntensity();
		metainfo.castShadow = castShadow;
		metainfo.direction = light->GetDirection();
		metainfo.cutOff = glm::cos(glm::radians(light->GetCutOffAngle()));
		metainfo.outerCutOff = glm::cos(glm::radians(light->GetOuterCutOffAngle()));
		metainfo.lightSpaceMatrix = light->GetLightSpaceMatrix();
		metainfo.radius = light->GetRadius();
		metainfo.volumeLightEnable = uint32_t(light->GetVolumeLightEnable());
		metainfo.volumeLightEffectByAtmospher = uint32_t(light->GetVolumeLightEffectByAtmospher());
		metainfo.volumetricScatteringIntensity = light->GetVolumetricScatteringIntensity();
		metainfo.shadowNormalBias = light->GetShadowNormalBias();
		metainfo.atlasX = rect.x;
		metainfo.atlasY = rect.y;
		metainfo.atlasWidth = rect.width;
		metainfo.atlasHeight = rect.height;

		spotLightMetaInfos.push_back(std::move(metainfo));
	}

	meta_ssbo->SetSizeAsync(cmd, 16 + spotLightMetaInfos.size() * sizeof(SpotLightMetaInfo));
	writePaddingCount(cmd, spotLightMetaInfos.size(), meta_ssbo);
	meta_ssbo->Barrier(cmd, BufferUsage::TransferWrite);
	meta_ssbo->WriteDataAsync(cmd, spotLightMetaInfos.data(), spotLightMetaInfos.size() * sizeof(SpotLightMetaInfo), 16);
}

// 面光源(LTC):阴影用虚拟聚光灯视锥,和 SetupSpotLightData 同样筛 castShadow、查 atlas 像素矩形
static void SetupAreaLightData(
	std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	std::shared_ptr<StorageBlock>& meta_ssbo,
	const std::vector<std::shared_ptr<AreaLightInfo>>& areaLights,
	const std::shared_ptr<AtlasMap>& atlasShadowMap)
{
	std::vector<AreaLightMetaInfo> areaLightMetaInfos;
	for (auto& info : areaLights)
	{
		if (!info || !info->light)
			continue;

		auto light = info->light;
		bool castShadow = light->GetCastShadow();

		// atlas 没分到空间(超出图集容量 / 资产还没重建)时不要 continue 把整盏灯丢掉:
		// 丢掉之后连 LTC 光照都没了(比没阴影严重得多),降级成"只照明、不投影"更稳。
		AtlasMap::AtlasRect rect{};
		if (castShadow && (!info->atlas || !atlasShadowMap->GetSpace(info->atlas->id, rect)))
			castShadow = false;

		AreaLightMetaInfo metainfo;
		metainfo.position = light->GetPosition();
		metainfo.color = light->GetColor();
		metainfo.right = light->GetRight();
		metainfo.up = light->GetUp();
		metainfo.cdIntensity = light->GetIntensity();
		metainfo.width = light->GetWidth();
		metainfo.height = light->GetHeight();
		metainfo.twoSided = uint32_t(light->GetTwoSided());
		metainfo.shadowNormalBias = light->GetShadowNormalBias();
		metainfo.castShadow = castShadow;
		metainfo.lightSpaceMatrix = light->GetLightSpaceMatrix();
		// 逐光源取,和下面 PreRecordAreaLight 里写 lightProps 必须是同一个来源,否则半影软硬和深度矩指数会对不上
		metainfo.shadowEvsmExponent = light->GetShadowEvsmExponent();
		metainfo.atlasX = rect.x;
		metainfo.atlasY = rect.y;
		metainfo.atlasWidth = rect.width;
		metainfo.atlasHeight = rect.height;

		if (auto texture = light->GetTexture())
			metainfo.textureIndex = AreaLightTextureManager::Instance()->GetTextureIndex(texture);

		areaLightMetaInfos.push_back(std::move(metainfo));
	}

	meta_ssbo->SetSizeAsync(cmd, 16 + areaLightMetaInfos.size() * sizeof(AreaLightMetaInfo));
	writePaddingCount(cmd, areaLightMetaInfos.size(), meta_ssbo);
	meta_ssbo->Barrier(cmd, BufferUsage::TransferWrite);
	meta_ssbo->WriteDataAsync(cmd, areaLightMetaInfos.data(), areaLightMetaInfos.size() * sizeof(AreaLightMetaInfo), 16);
}

struct CascadeSplit
{
	float nearPlane;
	float farPlane;
	glm::mat4 projection;
};

static std::vector<CascadeSplit> CalculateCascadeSplit(
	float fov,
	float aspect,
	float nearPlane,
	float farPlane,
	uint32_t cascadeCount,
	float lambda = 0.75f // lambda 控制对数 / 均匀混合：0 均匀，1 对数
)
{
	if (cascadeCount <= 0)
		return {};

	lambda = std::clamp(lambda, 0.0f, 1.0f);

	std::vector<CascadeSplit> splits;
	splits.reserve(cascadeCount);

	for (uint32_t i = 0; i < cascadeCount; ++i) {
		float t0 = static_cast<float>(i) / cascadeCount;
		float t1 = static_cast<float>(i + 1) / cascadeCount;

		float logN = nearPlane * std::pow(farPlane / nearPlane, t0);
		float logF = nearPlane * std::pow(farPlane / nearPlane, t1);

		float uniN = nearPlane + (farPlane - nearPlane) * t0;
		float uniF = nearPlane + (farPlane - nearPlane) * t1;

		// 混合
		float n = lambda * logN + (1.0f - lambda) * uniN;
		float f = lambda * logF + (1.0f - lambda) * uniF;

		glm::mat4 proj = vkPerspective(glm::radians(fov), aspect, n, f);
		splits.push_back({ n, f,proj });
	}

	return splits;
}

struct alignas(16) LightProp
{
	glm::vec3 lightPos;
	float farPlane;
};

LightShadowDepthPass::LightShadowDepthPass(
	const std::string& dirLightShadowStaticMeshVertexShaderPath,
	const std::string& dirLightShadowFragmentShaderPath,
	const std::string& pointLightShadowStaticMeshVertexShaderPath,
	const std::string& pointLightShadowFragmentShaderPath,
	const std::string& areaLightShadowFragmentShaderPath,
	const std::string& areaShadowEvsmBlurComputeShaderPath
)
{

	{
		_dirLightShadowDepthStaticMeshShader = std::make_shared<GraphicsPipeline>();

		GraphicsPipelineConfig config;
		config.vertexPath = dirLightShadowStaticMeshVertexShaderPath;
		config.fragmentPath = dirLightShadowFragmentShaderPath;

		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());

		config.SetDepthAttachmentFormat(vk::Format::eD32Sfloat);
		config.SetStencilAttachmentFormat(vk::Format::eUndefined);

		config
			.AddShadowBindlessMaterialTextureBinding()
			.AddUnifromBuffer(3)
			.AddStorageBuffer(4)
			.AddStorageBuffer(5);

		config.AddDynamicState(vk::DynamicState::eCullMode);
		// 斜率深度偏移：画阴影图时硬件按三角形的深度斜率把深度推远，数值每批按灯光参数动态设置
		config.SetDepthBiasEnable(true);
		config.AddDynamicState(vk::DynamicState::eDepthBias);

		if (config.Validate())
			_dirLightShadowDepthStaticMeshShader->Create(config);
	}

	{
		_pointLightShadowDepthStaticMeshShader = std::make_shared<GraphicsPipeline>();

		GraphicsPipelineConfig config;
		config.vertexPath = pointLightShadowStaticMeshVertexShaderPath;
		config.fragmentPath = pointLightShadowFragmentShaderPath;

		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());

		config.SetDepthAttachmentFormat(vk::Format::eD32Sfloat);
		config.SetStencilAttachmentFormat(vk::Format::eUndefined);

		config
			.AddShadowBindlessMaterialTextureBinding()
			.AddUnifromBuffer(3)
			.AddStorageBuffer(4)
			.AddStorageBuffer(5)
			.AddStorageBuffer(6);

		config.AddDynamicState(vk::DynamicState::eCullMode);
		// 点光源也走硬件透视深度（FS 不再写 gl_FragDepth），所以同样可以用硬件斜率深度偏移
		config.SetDepthBiasEnable(true);
		config.AddDynamicState(vk::DynamicState::eDepthBias);

		if (config.Validate())
			_pointLightShadowDepthStaticMeshShader->Create(config);
	}

	{
		// 面光源阴影:顶点着色器直接复用 dir 的那套(都是一张透视矩阵 -> gl_Position),只换 fragment:
		// fragment 除了光栅化深度,还要把 EVSM 的四个矩写进颜色附件。
		// 这就是为什么面光源需要单独的 render pass —— 其它光源的管线没有颜色附件,不能混在同一次 beginRendering 里
		_areaLightShadowDepthStaticMeshShader = std::make_shared<GraphicsPipeline>();

		GraphicsPipelineConfig config;
		config.vertexPath = dirLightShadowStaticMeshVertexShaderPath;
		config.fragmentPath = areaLightShadowFragmentShaderPath;

		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());

		// 矩是「覆盖写」,不能混合:混合会把清屏的 0 掺进 e^{c·d} 里,读取端当成没有几何
		vk::PipelineColorBlendAttachmentState evsmWrite = vk::PipelineColorBlendAttachmentState()
			.setColorWriteMask(vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG
				| vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, evsmWrite);
		config.SetDepthAttachmentFormat(vk::Format::eD32Sfloat);
		config.SetStencilAttachmentFormat(vk::Format::eUndefined);

		config
			.AddShadowBindlessMaterialTextureBinding()
			.AddUnifromBuffer(3)
			.AddStorageBuffer(4)
			.AddStorageBuffer(5)
			.AddStorageBuffer(6);		// 每盏灯的 EVSM 指数

		config.AddDynamicState(vk::DynamicState::eCullMode);
		config.SetDepthBiasEnable(true);
		config.AddDynamicState(vk::DynamicState::eDepthBias);

		if (config.Validate())
			_areaLightShadowDepthStaticMeshShader->Create(config);
	}

	{
		// EVSM 的可分离模糊(H/V 各跑一遍),按子图矩形逐盏灯派发
		_areaShadowEvsmBlurShader = std::make_shared<ComputePipeline>();

		ComputePipelineConfig config;
		config.computePath = areaShadowEvsmBlurComputeShaderPath;

		config
			.AddUnifromBuffer(0)
			.AddUnifromTexture(1)
			.AddStorageImage(2);

		if (config.Validate())
			_areaShadowEvsmBlurShader->Create(config);
	}

	{
		_frustumCullingShader = std::make_shared<ComputePipeline>();

		ComputePipelineConfig config;
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y);
		config.computePath = "shader/lighting/FrustumCulling.comp";

		config
			.AddUnifromBuffer(0)
			.AddStorageBuffer(1)
			.AddStorageBuffer(2)
			.AddStorageBuffer(3);

		if (config.Validate())
			_frustumCullingShader->Create(config);
	}

}

LightShadowDepthPass::~LightShadowDepthPass()
{}

void LightShadowDepthPass::FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	// 不做提前返回：没有灯光时也要把灯光数量 0 上传，并把 state.lights.ssbo_* 交出去。
	// LightingPass、RTR / RTGI、DDGI 都会绑定这些 SSBO 读 dirLightCount 等，指针为空时描述符不会被设置。
	// 没有灯光时下面的 PreRecord* 会直接返回，开销只有几次小的上传。
	auto& selfctx = registry.Get<SelfContext>("context");
	state.lights.shadowAtlas = selfctx.atlas;

	// 面光源的 EVSM 矩图 + 它自己的深度图:两张同尺寸,和主 shadowAtlas 完全解耦。
	// 尺寸在 Execute 里按 areaAtlas 的尺寸 Resize(不是主图的尺寸)。
	// 它们要可线性采样 + 要能当颜色附件 / storage image,所以单独建。
	// 这三张图是 Pass 的成员(不是 SelfContext):后者每帧重建,放里面等于每帧重分配显存
	if (!_areaShadowEvsm)
	{
		TextureConfig evsmConfig;
		evsmConfig.minFilter = vk::Filter::eLinear;
		evsmConfig.magFilter = vk::Filter::eLinear;
		evsmConfig.wrapU = vk::SamplerAddressMode::eClampToEdge;
		evsmConfig.wrapV = vk::SamplerAddressMode::eClampToEdge;
		_areaShadowEvsm = std::make_shared<Texture2D>(16, 16, vk::Format::eR16G16B16A16Sfloat, evsmConfig);
		_areaShadowEvsmTemp = std::make_shared<Texture2D>(16, 16, vk::Format::eR16G16B16A16Sfloat, evsmConfig);

		TextureConfig areaDepthConfig;
		areaDepthConfig.wrapU = vk::SamplerAddressMode::eClampToEdge;
		areaDepthConfig.wrapV = vk::SamplerAddressMode::eClampToEdge;
		areaDepthConfig.minFilter = vk::Filter::eNearest;
		areaDepthConfig.magFilter = vk::Filter::eNearest;
		_areaShadowDepth = std::make_shared<Texture2D>(16, 16, vk::Format::eD32Sfloat, areaDepthConfig);
		_areaEvsmInSampleLayout = false;
	}
	state.lights.areaShadowEvsmAtlas = _areaShadowEvsm;
	selfctx.areaEvsmBlurParams.clear();

	CalculateShadowAtlas(state, *selfctx.atlas, *selfctx.areaAtlas);
	auto cmd = VKCONTEXT->GetCommandBuffer();
	SetupLightingData(selfctx, cmd, state);

	// 阴影不跟随主视图降级：用 PreCalculatePass 额外生成的一份 LOD0 命令。
	// 那份和主视图命令同长度、同顺序、同 firstInstance，所以下面共享的
	// TransformAndMaterialIndices / WorldAABB 两个 SSBO 依然对得上。
	// 本帧没有任何物体用到低模时它是空的，回落到主视图命令（此时两者内容完全一致）。
	const auto& shadowOneSideCommands = state.indirectCommands.staticMesh_OneSideCommand_LOD0.empty()
		? state.indirectCommands.staticMesh_OneSideCommand
		: state.indirectCommands.staticMesh_OneSideCommand_LOD0;
	const auto& shadowTwoSideCommands = state.indirectCommands.staticMesh_TwoSideCommand_LOD0.empty()
		? state.indirectCommands.staticMesh_TwoSideCommand
		: state.indirectCommands.staticMesh_TwoSideCommand_LOD0;

	selfctx.staticOneSideCommandSize = (uint32_t)shadowOneSideCommands.size();
	selfctx.staticTwoSideCommandSize = (uint32_t)shadowTwoSideCommands.size();
	selfctx.skinnedOneSideCommandSize = state.indirectCommands.skinnedMesh_OneSideCommand.size();
	selfctx.skinnedTwoSideCommandSize = state.indirectCommands.skinnedMesh_TwoSideCommand.size();
	selfctx.ssbo_StaticMesh_TransformAndMaterialIndices = state.indirectCommands.ssbo_StaticMesh_TransformAndMaterialIndices;
	selfctx.ssbo_StaticMesh_WorldAABB = state.indirectCommands.ssbo_StaticMesh_WorldAABB;
	selfctx.ssbo_SkinnedMesh_TransformAndMaterialIndices = state.indirectCommands.ssbo_SkinnedMesh_TransformAndMaterialIndices;
	selfctx.skinnedMesh_VertexBuffer = (state.curFrameSkinnedData && state.curFrameSkinnedData->skinnedMesh_VertexBuffer) ? state.curFrameSkinnedData->skinnedMesh_VertexBuffer->buffer : nullptr;

	selfctx.oneSideIndirectCommandBuffer->WriteDataAsync(cmd, shadowOneSideCommands.data(), shadowOneSideCommands.size() * sizeof(IndirectDrawCommand));
	selfctx.twoSideIndirectCommandBuffer->WriteDataAsync(cmd, shadowTwoSideCommands.data(), shadowTwoSideCommands.size() * sizeof(IndirectDrawCommand));
	selfctx.skinnedOneSideIndirectCommandBuffer->WriteDataAsync(cmd, state.indirectCommands.skinnedMesh_OneSideCommand.data(), state.indirectCommands.skinnedMesh_OneSideCommand.size() * sizeof(IndirectDrawCommand));
	selfctx.skinnedTwoSideIndirectCommandBuffer->WriteDataAsync(cmd, state.indirectCommands.skinnedMesh_TwoSideCommand.data(), state.indirectCommands.skinnedMesh_TwoSideCommand.size() * sizeof(IndirectDrawCommand));

	if (cmd->IsRecording())
		cmd->SubmitNowAndWait();

	state.lights.ssbo_dirLightMeta = selfctx.ssbo_dirLightMeta;
	state.lights.ssbo_dirLightCascade = selfctx.ssbo_dirLightCascade;
	state.lights.ssbo_dirLightCascadeDistances = selfctx.ssbo_dirLightCascadeDistances;
	state.lights.ssbo_pointLightMeta = selfctx.ssbo_pointLightMeta;
	state.lights.ssbo_spotLightMeta = selfctx.ssbo_spotLightMeta;
	state.lights.ssbo_areaLightMeta = selfctx.ssbo_areaLightMeta;

	auto& datas = *registry.GetShared<std::vector<PreRecordData>>("PreRecordData");
	PreRecordDirAndSpotLight(datas, selfctx, state);
	PreRecordPointLight(datas, selfctx, state);
	PreRecordAreaLight(datas, selfctx, state);
}

void LightShadowDepthPass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{

	auto shadowAtlas = ctx.GetOutput(0);
	if (!shadowAtlas)
		return;

	auto& selfctx = registry.Get<SelfContext>("context");

	auto cmd = cmdCtx.GetCmd();

	glm::u32vec2 size = glm::max(selfctx.atlas->GetSize(), glm::u32vec2(16, 16));
	shadowAtlas->Resize(size.x, size.y);
	shadowAtlas->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);

	// 面光源那一套图按自己的 areaAtlas 尺寸走(通常远小于主图):深度图 + EVSM 矩图 + ping-pong 临时图,
	// 三张同尺寸 —— 它们要么是同一个 framebuffer 的附件,要么要按像素一一对应,尺寸不一致就对不上。
	//
	// 关键:整段只在「这一帧确实有面光源要画」时才做。之前是无条件 Resize + 两次 TransitionLayout,
	// 于是没有面光源的场景每帧也在 barrier 三张图 —— 这是"场景里没有面光源却掉帧"的一半原因,
	// 另一半(更贵的那半)是三张图以前挂在 SelfContext 上、每帧都被重新分配,见成员声明处的注释。
	//
	// 判据用「datas 里有没有 Area 批次」而不是「有没有面光源对象」:
	// 灯都关了 castShadow、或者视锥剔除掉了,都不需要动这套图
	auto& datas = *registry.GetShared<std::vector<PreRecordData>>("PreRecordData");
	bool needAreaShadow = false;
	for (const auto& d : datas)
	{
		if (d.type == PreRecordLightType::Area)
		{
			needAreaShadow = true;
			break;
		}
	}
	glm::u32vec2 areaSize = glm::max(selfctx.areaAtlas->GetSize(), glm::u32vec2(16, 16));
	if (needAreaShadow)
	{
		_areaShadowDepth->Resize(areaSize.x, areaSize.y);
		_areaShadowEvsm->Resize(areaSize.x, areaSize.y);
		_areaShadowEvsmTemp->Resize(areaSize.x, areaSize.y);
		_areaShadowDepth->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
		_areaShadowEvsm->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
		_areaEvsmInSampleLayout = false;
	}
	else if (!_areaEvsmInSampleLayout)
	{
		// 没有面光源、但图还停在「颜色附件」或 UNINITIALIZED:光照 pass 仍然绑着这个 descriptor,
		// 转一次采样布局之后就长期保持,后续无面光源的帧可以完全跳过
		_areaShadowEvsm->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Sample);
		_areaEvsmInSampleLayout = true;
	}

	if (cmd->IsRecording())
		cmd->SubmitToQueue();

	// 图集的尺寸和布局每帧都要设置（后面的 Pass 会把它当输入读），之后没有要画的阴影视口（没有灯光）就结束
	if (datas.empty())
		return;

	DynamicRenderInfo renderInfo;
	renderInfo
		.SetRenderArea(shadowAtlas->GetWidth(), shadowAtlas->GetHeight())
		.AddDepthAttachment(shadowAtlas->GetImageView(vk::ImageAspectFlagBits::eDepth), vk::AttachmentLoadOp::eLoad);

	// 面光源那条通道:自己的深度图 + EVSM 颜色图,尺寸按 areaSize(和主图无关),所以单独一次 beginRendering。
	// 用图的真实尺寸而不是 areaSize:没有面光源的帧这里不会 beginRendering,但要保证万一某帧 frameInfo 被引用时
	// renderArea 和附件尺寸一致(Vulkan 要求所有附件的尺寸 == renderArea)
	DynamicRenderInfo areaRenderInfo;
	areaRenderInfo
		.SetRenderArea(_areaShadowEvsm->GetWidth(), _areaShadowEvsm->GetHeight())
		.AddColorAttachment(_areaShadowEvsm->GetImageView(vk::ImageAspectFlagBits::eColor), vk::AttachmentLoadOp::eLoad)
		.AddDepthAttachment(_areaShadowDepth->GetImageView(vk::ImageAspectFlagBits::eDepth), vk::AttachmentLoadOp::eLoad);

	//processDirAndSpotLight(selfctx, state, cmd, renderInfo);
	//processPointLight(selfctx, state, cmd, renderInfo);

	GraphicsBindingRecord dirLightShadowDepthStaticMeshBinding;
	GraphicsBindingRecord dirLightShadowDepthSkinnedBinding;
	GraphicsBindingRecord pointLightShadowDepthStaticMeshBinding;
	GraphicsBindingRecord pointLightShadowDepthSkinnedBinding;
	GraphicsBindingRecord areaLightShadowDepthStaticMeshBinding;
	GraphicsBindingRecord areaLightShadowDepthSkinnedBinding;

	dirLightShadowDepthStaticMeshBinding.SetStorageBlock(state.indirectCommands.ssbo_StaticMesh_TransformAndMaterialIndices, 5);
	dirLightShadowDepthStaticMeshBinding.SetShadowBindlessMaterialTexture(IndirectDrawManager::Instance()->GetShadowMaterialSSBO(), BindlessTextureManager::Instance());
	dirLightShadowDepthSkinnedBinding.SetStorageBlock(state.indirectCommands.ssbo_SkinnedMesh_TransformAndMaterialIndices, 5);
	dirLightShadowDepthSkinnedBinding.SetShadowBindlessMaterialTexture(IndirectDrawManager::Instance()->GetShadowMaterialSSBO(), BindlessTextureManager::Instance());

	pointLightShadowDepthStaticMeshBinding.SetStorageBlock(state.indirectCommands.ssbo_StaticMesh_TransformAndMaterialIndices, 5);
	pointLightShadowDepthStaticMeshBinding.SetShadowBindlessMaterialTexture(IndirectDrawManager::Instance()->GetShadowMaterialSSBO(), BindlessTextureManager::Instance());
	pointLightShadowDepthSkinnedBinding.SetStorageBlock(state.indirectCommands.ssbo_SkinnedMesh_TransformAndMaterialIndices, 5);
	pointLightShadowDepthSkinnedBinding.SetShadowBindlessMaterialTexture(IndirectDrawManager::Instance()->GetShadowMaterialSSBO(), BindlessTextureManager::Instance());

	areaLightShadowDepthStaticMeshBinding.SetStorageBlock(state.indirectCommands.ssbo_StaticMesh_TransformAndMaterialIndices, 5);
	areaLightShadowDepthStaticMeshBinding.SetShadowBindlessMaterialTexture(IndirectDrawManager::Instance()->GetShadowMaterialSSBO(), BindlessTextureManager::Instance());
	areaLightShadowDepthSkinnedBinding.SetStorageBlock(state.indirectCommands.ssbo_SkinnedMesh_TransformAndMaterialIndices, 5);
	areaLightShadowDepthSkinnedBinding.SetShadowBindlessMaterialTexture(IndirectDrawManager::Instance()->GetShadowMaterialSSBO(), BindlessTextureManager::Instance());

	for (auto& data : datas)
	{
		if (data.type == PreRecordLightType::Dir)
		{
			dirLightShadowDepthStaticMeshBinding.SetStorageBlock(data.ssbo_ShadowMatrices, 4);
			dirLightShadowDepthSkinnedBinding.SetStorageBlock(data.ssbo_ShadowMatrices, 4);

			// 动态状态不跨命令缓冲：每批（每次 SubmitNow 之后）都要重新设置
			cmd->setDepthBias(kShadowDepthBiasConstant, 0.0f, data.slopeBias);

			PreRecordRenderScene(cmd, selfctx, data, renderInfo,
				_dirLightShadowDepthStaticMeshShader,
				dirLightShadowDepthStaticMeshBinding,
				dirLightShadowDepthSkinnedBinding
			);
			if (cmd->IsRecording())
				cmd->SubmitNow();
		}
		else if (data.type == PreRecordLightType::Point)
		{
			pointLightShadowDepthStaticMeshBinding.SetStorageBlock(data.ssbo_ShadowMatrices, 4);
			pointLightShadowDepthStaticMeshBinding.SetStorageBlock(data.ssbo_LightProps, 6);
			pointLightShadowDepthSkinnedBinding.SetStorageBlock(data.ssbo_ShadowMatrices, 4);
			pointLightShadowDepthSkinnedBinding.SetStorageBlock(data.ssbo_LightProps, 6);

			cmd->setDepthBias(kShadowDepthBiasConstant, 0.0f, data.slopeBias);

			PreRecordRenderScene(cmd, selfctx, data, renderInfo,
				_pointLightShadowDepthStaticMeshShader,
				pointLightShadowDepthStaticMeshBinding,
				pointLightShadowDepthSkinnedBinding
			);
			if (cmd->IsRecording())
				cmd->SubmitNow();
		}
		else if (data.type == PreRecordLightType::Area)
		{
			areaLightShadowDepthStaticMeshBinding.SetStorageBlock(data.ssbo_ShadowMatrices, 4);
			areaLightShadowDepthStaticMeshBinding.SetStorageBlock(data.ssbo_LightProps, 6);
			areaLightShadowDepthSkinnedBinding.SetStorageBlock(data.ssbo_ShadowMatrices, 4);
			areaLightShadowDepthSkinnedBinding.SetStorageBlock(data.ssbo_LightProps, 6);

			// 注意:setDepthBias 只影响【深度附件】,不会改变 gl_FragCoord.z,
			// 而面光源 EVSM 的矩是用 gl_FragCoord.z 算的 —— 所以这两个 bias 对面光源的阴影结果无效。
			// 面光源的抗自遮挡偏移在 AMDViewport_AreaLightshadow.fs 里用 dFdx/dFdy 自己算(硬件 bias 到不了那里)
			cmd->setDepthBias(kShadowDepthBiasConstant, 0.0f, data.slopeBias);

			PreRecordRenderScene(cmd, selfctx, data, areaRenderInfo,
				_areaLightShadowDepthStaticMeshShader,
				areaLightShadowDepthStaticMeshBinding,
				areaLightShadowDepthSkinnedBinding,
				true	// 多清一个颜色附件:矩图按子图矩形清 0
			);
			if (cmd->IsRecording())
				cmd->SubmitNow();
		}
	}

	// 所有面光源都画完之后,再按子图矩形做可分离模糊。必须放在绘制之后:模糊读的是完整的矩图
	if (!selfctx.areaEvsmBlurParams.empty())
		DispatchAreaShadowEvsmBlur(selfctx, cmd, _areaShadowEvsm->GetWidth(), _areaShadowEvsm->GetHeight());

	// 无条件转到采样布局(不只是有模糊任务时转):面光源整帧被剔除 / 关掉 castShadow 时,
	// EVSM 图还是 Execute 开头设的颜色附件布局,光照侧若照常采样就是布局不匹配。
	// 转完记下状态,后面没有面光源的帧就能在 Execute 开头整段跳过
	if (!_areaEvsmInSampleLayout)
	{
		_areaShadowEvsm->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Sample);
		_areaEvsmInSampleLayout = true;
	}

}

void LightShadowDepthPass::CalculateShadowAtlas(RenderState& state, AtlasMap& atlas, AtlasMap& areaAtlas)
{
	auto& dirLightInfos = state.lights.dirLightInfos;
	auto& spotLightInfos = state.lights.spotLightInfos;
	auto& pointLightInfos = state.lights.pointLightInfos;
	auto& areaLightInfos = state.lights.areaLightInfos;

	for (auto& info : dirLightInfos)
	{
		if (!info || !info->light || !info->light->GetCastShadow())continue;
		auto& light = info->light;
		uint32_t cascadeLevel = light->GetCascadeLevel();
		uint32_t maxSize = std::max(1u, light->GetShadowMapSize());
		uint32_t halfSize = std::max(1u, maxSize / 2);
		for (uint32_t i = 0; i < cascadeLevel; i++)
		{
			uint32_t size = std::max(halfSize, uint32_t((float(cascadeLevel - i) / float(cascadeLevel)) * maxSize));
			uint32_t id;
			if (atlas.AllocateSpace(size, size, id))
				info->cascades.push_back({ id ,0 });
			else
				break;
		}

		// 阴影距离和相机远平面分开：级联只在 [near, min(far, 阴影距离)] 内切分，
		// 远平面再大也不会把近处级联拉远。超出阴影距离的部分在 shader 里按无阴影处理
		float aspect = fabs(state.camera.projection[1][1] / state.camera.projection[0][0]);
		const float nearPlane = state.camera.nearPlane;
		const float shadowFar = std::max(std::min(state.camera.farPlane, light->GetShadowDistance()), nearPlane * 2.0f);
		auto cascadeSplit = CalculateCascadeSplit(state.camera.fov, aspect, nearPlane, shadowFar,
			info->cascades.size(), light->GetCascadeSplitLambda());

		for (int i = 0; i < cascadeSplit.size(); i++)
		{
			info->cascades[i].lightSpaceMatrix = info->light->GetLightSpaceMatrixWithFrustumCorners(cascadeSplit[i].projection, state.camera.view, &info->cascades[i].center, &info->cascades[i].radius);
			info->cascades[i].cascadePlaneDistance = cascadeSplit[i].farPlane;
		}
	}

	for (auto& info : spotLightInfos)
	{
		if (!info || !info->light || !info->light->GetCastShadow())continue;
		auto& light = info->light;
		uint32_t id;
		if (atlas.AllocateSpace(light->GetShadowMapSize(), light->GetShadowMapSize(), id))
		{
			info->atlas = std::make_shared<SpotLightInfo::Atlas>();
			info->atlas->id = id;
		}
	}

	// 面光源阴影:虚拟聚光灯视锥只占 atlas 里一块矩形区域。
	// 这里分配到 areaAtlas(面光源专用图),不占主图 —— 原因见 SelfContext::areaAtlas 的注释
	for (auto& info : areaLightInfos)
	{
		if (!info || !info->light || !info->light->GetCastShadow())continue;
		auto& light = info->light;
		uint32_t id;
		if (areaAtlas.AllocateSpace(light->GetShadowMapSize(), light->GetShadowMapSize(), id))
		{
			info->atlas = std::make_shared<AreaLightInfo::Atlas>();
			info->atlas->id = id;
		}
	}

	for (auto& info : pointLightInfos)
	{
		if (!info || !info->light || !info->light->GetCastShadow())continue;
		auto& light = info->light;
		uint32_t id;

		info->atlas = std::make_shared<PointLightInfo::Atlas>();
		for (int i = 0; i < 6; i++)
		{
			if (atlas.AllocateSpace(light->GetShadowMapSize(), light->GetShadowMapSize(), info->atlas->ids[i]))
				info->atlas->enable[i] = true;
		}
	}

}

struct FrustumCullingParams {
	uint32_t commandCount = 0;
	uint32_t commandsPerView = 0;
	uint32_t baseAABBIndex = 0;
	FrustumCullingParams(uint32_t commandCount, uint32_t commandsPerView, uint32_t baseAABBIndex)
		:commandCount(commandCount), commandsPerView(commandsPerView), baseAABBIndex(baseAABBIndex) {}
};

struct DrawParams {
	uint32_t commandsPerView = 0;
};

void LightShadowDepthPass::SetupLightingData(SelfContext& ctx, std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderState& state)
{
	const uint32_t shadowDebugEntity = state.option.shadowDebugMode != Scene3DRenderOption::ShadowDebugMode::Off
		? state.option.shadowDebugEntity : UINT32_MAX;
	SetupDirLightData(cmd, ctx.ssbo_dirLightMeta, ctx.ssbo_dirLightCascade, ctx.ssbo_dirLightCascadeDistances, state.lights.dirLightInfos, ctx.atlas, state.camera.farPlane, shadowDebugEntity);
	SetupPointLightData(cmd, ctx.ssbo_pointLightMeta, state.lights.pointLightInfos, ctx.atlas);
	SetupSpotLightData(cmd, ctx.ssbo_spotLightMeta, state.lights.spotLightInfos, ctx.atlas);
	// 必须传 areaAtlas:面光源的 atlas id 是 areaAtlas 里分配的,拿主图查会找不到 id
	// 进而把 castShadow 降级成 false —— 表现就是"面光源有光照但完全没有阴影"
	SetupAreaLightData(cmd, ctx.ssbo_areaLightMeta, state.lights.areaLightInfos, ctx.areaAtlas);
}

void LightShadowDepthPass::PreRecordDirAndSpotLight(std::vector<PreRecordData>& datas, SelfContext& ctx, RenderState& state)
{
	auto& dirLightsInfo = state.lights.dirLightInfos;
	auto& spotLightsInfo = state.lights.spotLightInfos;

	if (dirLightsInfo.empty() && spotLightsInfo.empty())
		return;

	// 剔除提交后不等 GPU：Execute 第一次提交前 PassFrameCmdContext::Need() 会在同一图形队列上提交一条全局屏障，
	// 它的第一同步范围包含提交顺序更早的所有命令（这里的剔除在 FrameBegin 里提交，一定更早），间接命令的写入对绘制可见。
	// 命令缓冲和临时缓冲释放时都走延迟销毁，GPU 用完之前不会真的销毁
	PreRecordData data(PreRecordLightType::Dir);

	std::vector<bool> shouldCullings;

	data.shadowMatrices.reserve(batch_max);
	data.viewPorts.reserve(batch_max);
	shouldCullings.reserve(batch_max);

	uint32_t count = 0;

	auto render = [&]()->void {
		auto cmd = VKCONTEXT->GetCommandBuffer();

		data.ssbo_ShadowMatrices->WriteDataAsync(cmd, data.shadowMatrices.data(), data.shadowMatrices.size() * sizeof(glm::mat4));

		PreRecordCulling(cmd, ctx, data, shouldCullings);
		cmd->SubmitNow();

		datas.push_back(std::move(data));

		data.shadowMatrices.reserve(batch_max);
		data.viewPorts.reserve(batch_max);
		count = 0;
		shouldCullings.clear();
		};

	// 加一个视口之前调用：斜率偏移和当前批不同就先把当前批提交（depthBias 是每次绘制一个值）
	auto beginView = [&](float slopeBias) {
		if (count > 0 && data.slopeBias != slopeBias)
			render();
		data.slopeBias = slopeBias;
		};

	for (auto& info : dirLightsInfo)
	{
		if (!info || !info->light || info->cascades.empty() || !info->light->GetCastShadow())
			continue;

		const float slopeBias = info->light->GetShadowSlopeBias();

		for (auto& cascade : info->cascades)
		{
			AtlasMap::AtlasRect rect;
			if (!ctx.atlas->GetSpace(cascade.id, rect))
				continue;

			beginView(slopeBias);
			data.shadowMatrices.push_back(cascade.lightSpaceMatrix);
			data.viewPorts.push_back({ rect.width, rect.height, rect.x ,rect.y });
			shouldCullings.push_back(false);

			count++;
			if (count >= batch_max)
				render();
		}
	}

	for (auto& info : spotLightsInfo)
	{
		if (!info || !info->light || !info->atlas || !info->light->GetCastShadow())
			continue;

		auto& light = info->light;

		if (!state.camera.frustum.IsSphereOnFrustum(light->GetPosition(), light->GetRadius()))
			continue;

		auto mat = light->GetLightSpaceMatrix();
		Frustum lightFrustm(mat);
		if (!state.camera.frustum.IsIntersectsFrustum(lightFrustm))
			continue;

		AtlasMap::AtlasRect rect;
		if (!ctx.atlas->GetSpace(info->atlas->id, rect))
			continue;

		beginView(light->GetShadowSlopeBias());
		data.shadowMatrices.push_back(mat);
		data.viewPorts.push_back({ rect.width, rect.height, rect.x ,rect.y });
		shouldCullings.push_back(true);

		count++;
		if (count >= batch_max)
			render();
	}

	if (count > 0)
		render();
}

void LightShadowDepthPass::PreRecordPointLight(std::vector<PreRecordData>& datas, SelfContext& ctx, RenderState& state)
{
	auto& pointLightsInfo = state.lights.pointLightInfos;

	if (pointLightsInfo.empty())
		return;

	// 剔除提交后不等 GPU，原因见 PreRecordDirAndSpotLight
	PreRecordData data(PreRecordLightType::Point);

	std::vector<bool> shouldCullings;
	std::vector<LightProp> lightProps;

	data.shadowMatrices.reserve(batch_max);
	data.viewPorts.reserve(batch_max);
	shouldCullings.resize(batch_max, true);
	lightProps.reserve(batch_max);

	uint32_t count = 0;

	auto render = [&]()->void {
		auto cmd = VKCONTEXT->GetCommandBuffer();

		data.ssbo_ShadowMatrices->WriteDataAsync(cmd, data.shadowMatrices.data(), data.shadowMatrices.size() * sizeof(glm::mat4));
		data.ssbo_LightProps->WriteDataAsync(cmd, lightProps.data(), lightProps.size() * sizeof(LightProp));

		PreRecordCulling(cmd, ctx, data, shouldCullings);
		cmd->SubmitNow();

		datas.push_back(std::move(data));

		data.shadowMatrices.reserve(batch_max);
		data.viewPorts.reserve(batch_max);
		count = 0;
		lightProps.clear();
		};

	auto beginView = [&](float slopeBias) {
		if (count > 0 && data.slopeBias != slopeBias)
			render();
		data.slopeBias = slopeBias;
		};

	for (auto& info : pointLightsInfo)
	{
		if (!info || !info->light || !info->light->GetCastShadow())
			continue;

		std::array<DynamicViewport, 6> viewports;
		if (!GetCubeViewPorts(viewports, info, *ctx.atlas))
			continue;

		auto light = info->light;

		if (!state.camera.frustum.IsSphereOnFrustum(light->GetPosition(), light->GetRadius()))
			continue;

		float shadowMapSize = light->GetShadowMapSize();

		// 近平面和 shader 里按面算参考深度用的是同一个常量
		float near_plane = kPointShadowNearPlane;
		float far_plane = light->GetRadius();
		glm::mat4 shadowProj = vkPerspective(glm::radians(90.0f), 1.0, near_plane, far_plane);
		glm::vec3 lightPos = light->GetPosition();

		std::vector<glm::mat4> shadowTransforms;
		shadowTransforms.push_back(shadowProj *
			glm::lookAt(lightPos, lightPos + glm::vec3(1.0, 0.0, 0.0), glm::vec3(0.0, -1.0, 0.0)));
		shadowTransforms.push_back(shadowProj *
			glm::lookAt(lightPos, lightPos + glm::vec3(-1.0, 0.0, 0.0), glm::vec3(0.0, -1.0, 0.0)));
		shadowTransforms.push_back(shadowProj *
			glm::lookAt(lightPos, lightPos + glm::vec3(0.0, 1.0, 0.0), glm::vec3(0.0, 0.0, 1.0)));
		shadowTransforms.push_back(shadowProj *
			glm::lookAt(lightPos, lightPos + glm::vec3(0.0, -1.0, 0.0), glm::vec3(0.0, 0.0, -1.0)));
		shadowTransforms.push_back(shadowProj *
			glm::lookAt(lightPos, lightPos + glm::vec3(0.0, 0.0, 1.0), glm::vec3(0.0, -1.0, 0.0)));
		shadowTransforms.push_back(shadowProj *
			glm::lookAt(lightPos, lightPos + glm::vec3(0.0, 0.0, -1.0), glm::vec3(0.0, -1.0, 0.0)));

		for (int face = 0; face < 6; face++)
		{
			Frustum faceFrustm(shadowTransforms[face]);
			if (!state.camera.frustum.IsIntersectsFrustum(faceFrustm))
				continue;

			beginView(light->GetShadowSlopeBias());
			data.shadowMatrices.push_back(shadowTransforms[face]);
			lightProps.push_back({ lightPos ,far_plane });
			data.viewPorts.push_back(viewports[face]);

			count++;
			if (count >= batch_max)
				render();
		}
	}

	if (count > 0)
		render();
}

void LightShadowDepthPass::PreRecordAreaLight(std::vector<PreRecordData>& datas, SelfContext& ctx, RenderState& state)
{
	auto& areaLightsInfo = state.lights.areaLightInfos;

	if (areaLightsInfo.empty())
		return;

	// 剔除提交后不等 GPU，原因见 PreRecordDirAndSpotLight
	PreRecordData data(PreRecordLightType::Area);

	std::vector<bool> shouldCullings;
	std::vector<AreaLightShadowProp> lightProps;

	data.shadowMatrices.reserve(batch_max);
	data.viewPorts.reserve(batch_max);
	shouldCullings.reserve(batch_max);
	lightProps.reserve(batch_max);

	uint32_t count = 0;

	auto render = [&]()->void {
		auto cmd = VKCONTEXT->GetCommandBuffer();

		data.ssbo_ShadowMatrices->WriteDataAsync(cmd, data.shadowMatrices.data(), data.shadowMatrices.size() * sizeof(glm::mat4));
		data.ssbo_LightProps->WriteDataAsync(cmd, lightProps.data(), lightProps.size() * sizeof(AreaLightShadowProp));

		PreRecordCulling(cmd, ctx, data, shouldCullings);
		cmd->SubmitNow();

		datas.push_back(std::move(data));

		data.shadowMatrices.reserve(batch_max);
		data.viewPorts.reserve(batch_max);
		count = 0;
		lightProps.clear();
		shouldCullings.clear();
		};

	auto beginView = [&](float slopeBias) {
		if (count > 0 && data.slopeBias != slopeBias)
			render();
		data.slopeBias = slopeBias;
		};

	for (auto& info : areaLightsInfo)
	{
		if (!info || !info->light || !info->atlas || !info->light->GetCastShadow())
			continue;

		auto& light = info->light;

		if (!state.camera.frustum.IsSphereOnFrustum(light->GetPosition(), light->GetRadius()))
			continue;

		auto mat = light->GetLightSpaceMatrix();
		Frustum lightFrustm(mat);
		if (!state.camera.frustum.IsIntersectsFrustum(lightFrustm))
			continue;

		AtlasMap::AtlasRect rect;
		// 查 areaAtlas(面光源专用图),不是主 shadowAtlas:两套图各维护自己的 id;
		// shader 侧 atlasSize 从 textureSize(AreaShadowEvsm) 取,所以 rect 换坐标系不用改 shader
		if (!ctx.areaAtlas->GetSpace(info->atlas->id, rect))
			continue;

		beginView(light->GetShadowSlopeBias());
		data.shadowMatrices.push_back(mat);
		data.viewPorts.push_back({ rect.width, rect.height, rect.x ,rect.y });
		shouldCullings.push_back(true);
		lightProps.push_back({ light->GetShadowEvsmExponent(), {0.0f, 0.0f, 0.0f} });

		// 模糊半径跟着光源几何尺寸走:灯越大,EVSM 的「软」就越宽。
		// 不用物理半影公式 —— EVSM 的软硬本来就只由这里的模糊宽度决定(HDRP 同样是手动调 Blur Passes)。
		// 换算见 kAreaShadowBlurUVFraction 的注释:按子图宽度的比例,而不是按"每米 texel"。
		// shadowPenumbraScale 是美术侧的倍率(1.0 = 默认换算),乘在最后,仍然受 RadiusMax 的性能护栏夹住
		if (ctx.areaEvsmBlurParams.size() < 64)
		{
			const float lightRadiusWorld = 0.5f * glm::length(glm::vec2(light->GetWidth(), light->GetHeight()));
			const float sizeFactor = glm::clamp(lightRadiusWorld / kAreaShadowBlurReferenceRadius, 0.5f, 2.5f);
			AreaEvsmBlurParam blur;
			blur.rect = rect;
			blur.radius = glm::clamp(kAreaShadowBlurUVFraction * float(rect.width) * sizeFactor * light->GetShadowPenumbraScale(),
				kAreaShadowBlurRadiusMin, kAreaShadowBlurRadiusMax);
			ctx.areaEvsmBlurParams.push_back(blur);
		}

		count++;
		if (count >= batch_max)
			render();
	}

	if (count > 0)
		render();
}

void LightShadowDepthPass::PreRecordCulling(
	const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	SelfContext& ctx,
	PreRecordData& data,
	std::vector<bool>& shouldCullings
)
{
	auto& shadowMatrices = data.shadowMatrices;
	if (shadowMatrices.empty())
		return;

	bool renderStaticMesh = ctx.staticOneSideCommandSize > 0 || ctx.staticTwoSideCommandSize > 0;

	const uint32_t fustumWorksize = GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y;

	static bool skipCulling = false;
	static bool skipRender = false;
	static bool skipAll = false;

	if (skipAll)
		return;

	if (false)
	{
		skipCulling = true;
		skipRender = true;
	}

	if (renderStaticMesh)
	{
		std::shared_ptr<IndirectBufferBlock>& staticOneSideInidrectCommands = data.staticOneSideInidrectCommands;
		std::shared_ptr<IndirectBufferBlock>& staticTwoSideInidrectCommands = data.staticTwoSideInidrectCommands;

		auto ssbo_Frustums = std::make_shared<StorageBlock>(shadowMatrices.size() * sizeof(Frustum));
		std::vector<Frustum> frustums;
		frustums.reserve(shadowMatrices.size());
		for (auto& mat : shadowMatrices)
			frustums.push_back(std::move(Frustum(mat)));
		ssbo_Frustums->WriteDataAsync(cmd, frustums.data(), frustums.size() * sizeof(Frustum));
		ssbo_Frustums->Barrier(cmd, BufferUsage::TransferWrite);

		if (ctx.staticOneSideCommandSize > 0)
		{
			staticOneSideInidrectCommands = std::make_shared<IndirectBufferBlock>(shadowMatrices.size() * ctx.staticOneSideCommandSize * sizeof(IndirectDrawCommand));

			FrustumCullingParams params(shadowMatrices.size() * ctx.staticOneSideCommandSize, ctx.staticOneSideCommandSize, 0);
			auto paramsUBO = std::make_shared<UniformBlock>(sizeof(FrustumCullingParams));
			paramsUBO->WriteDataAsync(cmd, &params, sizeof(params));
			paramsUBO->Barrier(cmd, BufferUsage::TransferWrite);

			for (uint32_t i = 0; i < shadowMatrices.size(); i++)
			{
				DynamicBlock::MemCopyAsync(cmd,
					ctx.oneSideIndirectCommandBuffer,
					staticOneSideInidrectCommands,
					ctx.staticOneSideCommandSize * sizeof(IndirectDrawCommand),
					0,
					i * ctx.staticOneSideCommandSize * sizeof(IndirectDrawCommand)
				);
			}

			if (!skipCulling)
			{
				staticOneSideInidrectCommands->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageWrite);

				ComputeBindingRecord fustumCullingBinding;
				fustumCullingBinding.SetUniformBlock(paramsUBO, 0);
				fustumCullingBinding.SetStorageBlock(staticOneSideInidrectCommands, 1);
				fustumCullingBinding.SetStorageBlock(ctx.ssbo_StaticMesh_WorldAABB, 2);
				fustumCullingBinding.SetStorageBlock(ssbo_Frustums, 3);

				_frustumCullingShader->Bind(cmd, fustumCullingBinding);
				cmd->dispatch((params.commandCount + fustumWorksize - 1) / fustumWorksize, 1, 1);
				// 剔除写完 → 绘制读间接命令。Execute 前的全局屏障也覆盖这一依赖，这里显式写上，不依赖它
				staticOneSideInidrectCommands->Barrier(cmd, BufferUsage::StorageWrite, BufferUsage::IndirectRead);
			}
			else
				staticOneSideInidrectCommands->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);

		}
		if (ctx.staticTwoSideCommandSize > 0)
		{
			staticTwoSideInidrectCommands = std::make_shared<IndirectBufferBlock>(shadowMatrices.size() * ctx.staticTwoSideCommandSize * sizeof(IndirectDrawCommand));

			FrustumCullingParams params(shadowMatrices.size() * ctx.staticTwoSideCommandSize, ctx.staticTwoSideCommandSize, ctx.staticOneSideCommandSize);
			auto paramsUBO = std::make_shared<UniformBlock>(sizeof(FrustumCullingParams));
			paramsUBO->WriteDataAsync(cmd, &params, sizeof(params));
			paramsUBO->Barrier(cmd, BufferUsage::TransferWrite);

			for (uint32_t i = 0; i < shadowMatrices.size(); i++)
			{
				DynamicBlock::MemCopyAsync(cmd,
					ctx.twoSideIndirectCommandBuffer,
					staticTwoSideInidrectCommands,
					ctx.staticTwoSideCommandSize * sizeof(IndirectDrawCommand),
					0,
					i * ctx.staticTwoSideCommandSize * sizeof(IndirectDrawCommand)
				);
			}

			if (!skipCulling)
			{
				staticTwoSideInidrectCommands->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageWrite);

				ComputeBindingRecord fustumCullingBinding;
				fustumCullingBinding.SetUniformBlock(paramsUBO, 0);
				fustumCullingBinding.SetStorageBlock(staticTwoSideInidrectCommands, 1);
				fustumCullingBinding.SetStorageBlock(ctx.ssbo_StaticMesh_WorldAABB, 2);
				fustumCullingBinding.SetStorageBlock(ssbo_Frustums, 3);

				_frustumCullingShader->Bind(cmd, fustumCullingBinding);
				cmd->dispatch((params.commandCount + fustumWorksize - 1) / fustumWorksize, 1, 1);
				staticTwoSideInidrectCommands->Barrier(cmd, BufferUsage::StorageWrite, BufferUsage::IndirectRead);
			}
			else
				staticTwoSideInidrectCommands->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
		}
	}

	if (ctx.skinnedOneSideCommandSize > 0)
	{
		const uint32_t commandBytes = ctx.skinnedOneSideCommandSize * sizeof(IndirectDrawCommand);
		data.skinnedOneSideIndirectCommands = std::make_shared<IndirectBufferBlock>(shadowMatrices.size() * commandBytes);
		for (uint32_t viewIndex = 0; viewIndex < shadowMatrices.size(); ++viewIndex)
		{
			DynamicBlock::MemCopyAsync(cmd,
				ctx.skinnedOneSideIndirectCommandBuffer,
				data.skinnedOneSideIndirectCommands,
				commandBytes,
				0,
				viewIndex * commandBytes);
		}
		data.skinnedOneSideIndirectCommands->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
	}

	if (ctx.skinnedTwoSideCommandSize > 0)
	{
		const uint32_t commandBytes = ctx.skinnedTwoSideCommandSize * sizeof(IndirectDrawCommand);
		data.skinnedTwoSideIndirectCommands = std::make_shared<IndirectBufferBlock>(shadowMatrices.size() * commandBytes);
		for (uint32_t viewIndex = 0; viewIndex < shadowMatrices.size(); ++viewIndex)
		{
			DynamicBlock::MemCopyAsync(cmd,
				ctx.skinnedTwoSideIndirectCommandBuffer,
				data.skinnedTwoSideIndirectCommands,
				commandBytes,
				0,
				viewIndex * commandBytes);
		}
		data.skinnedTwoSideIndirectCommands->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
	}
}

void LightShadowDepthPass::PreRecordRenderScene(
	const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	SelfContext& ctx,
	PreRecordData& data,
	DynamicRenderInfo& renderInfo,
	std::shared_ptr<GraphicsPipeline>& shader_StaticMesh,
	GraphicsBindingRecord& shader_StaticMesh_Binding,
	GraphicsBindingRecord& shader_SkinnedMesh_Binding,
	bool clearEvsmColor
)
{
	std::shared_ptr<UniformBlock> sideParamsUBO = std::make_shared<UniformBlock>(sizeof(DrawParams));
	std::shared_ptr<UniformBlock> skinnedSideParamsUBO = std::make_shared<UniformBlock>(sizeof(DrawParams));

	auto& viewPorts = data.viewPorts;

	std::vector<vk::ClearRect> clearRects;
	clearRects.reserve(viewPorts.size());
	for (const auto& vp : viewPorts)
	{
		vk::ClearRect rect;
		rect.rect = vk::Rect2D{
			vk::Offset2D{
				static_cast<int32_t>(vp.x),
				static_cast<int32_t>(vp.y)
			},
			vk::Extent2D{
				static_cast<uint32_t>(vp.width),
				static_cast<uint32_t>(vp.height)
			}
		};

		rect.baseArrayLayer = 0;
		rect.layerCount = 1;

		clearRects.push_back(rect);
	}

	static vk::ClearAttachment clearAttachment;
	clearAttachment
		.setAspectMask(vk::ImageAspectFlagBits::eDepth)
		.setClearValue(
			vk::ClearValue{
				vk::ClearDepthStencilValue{1.0f, 0}
			});

	// 面光源的 EVSM 矩图:按子图矩形清 0。0 是「这里没有几何」的约定值(e^{c·d} 恒 >= 1,所以读取端判得出来),
	// 不清的话图集复用旧的子图矩形时会读到上一帧 / 隔壁灯的矩
	static vk::ClearAttachment clearEvsmAttachment;
	clearEvsmAttachment
		.setAspectMask(vk::ImageAspectFlagBits::eColor)
		.setColorAttachment(0)
		.setClearValue(vk::ClearValue{ vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 0.0f } });

	bool hasClear = false;

	auto clearViewports = [&]() {
		cmd->clearAttachments(clearAttachment, clearRects);
		if (clearEvsmColor)
			cmd->clearAttachments(clearEvsmAttachment, clearRects);
		};


	auto manager = IndirectDrawManager::Instance();

	auto renderStaticCommands = [&](uint32_t commandSize, const std::shared_ptr<IndirectBufferBlock>& indirectCommands, vk::CullModeFlags cullMode)
		{
			if (commandSize == 0 || !indirectCommands)
				return;

			DrawParams sideParams{ .commandsPerView = commandSize };
			sideParamsUBO->WriteDataAsync(cmd, &sideParams, sizeof(sideParams));
			sideParamsUBO->Barrier(cmd, BufferUsage::TransferWrite);
			shader_StaticMesh_Binding.SetUniformBlock(sideParamsUBO, 3);
			shader_StaticMesh->Bind(cmd, shader_StaticMesh_Binding);

			cmd->beginRendering(renderInfo);
			cmd->setDynamicViewports(viewPorts);
			cmd->setCullMode(cullMode);

			if (!hasClear)
			{
				clearViewports();
				hasClear = true;
			}

			cmd->bindVertexBuffers(manager->GetVertexBlock());
			cmd->bindIndexBuffer(manager->GetIndexBlock());
			cmd->drawIndexedIndirect(indirectCommands, data.shadowMatrices.size() * commandSize);
			cmd->endRendering();
		};

	if (ctx.staticOneSideCommandSize > 0)
	{
		renderStaticCommands(ctx.staticOneSideCommandSize, data.staticOneSideInidrectCommands, vk::CullModeFlagBits::eNone);
		if (ctx.staticTwoSideCommandSize > 0)
			sideParamsUBO->Barrier(cmd, BufferUsage::UniformRead);
	}

	if (ctx.staticTwoSideCommandSize > 0)
	{
		renderStaticCommands(ctx.staticTwoSideCommandSize, data.staticTwoSideInidrectCommands, vk::CullModeFlagBits::eNone);
	}

	auto renderSkinnedCommands = [&](uint32_t commandSize, const std::shared_ptr<IndirectBufferBlock>& indirectCommands, vk::CullModeFlags cullMode)
		{
			if (commandSize == 0 || !indirectCommands || !ctx.skinnedMesh_VertexBuffer)
				return;

			DrawParams sideParams{ .commandsPerView = commandSize };
			skinnedSideParamsUBO->WriteDataAsync(cmd, &sideParams, sizeof(sideParams));
			skinnedSideParamsUBO->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::UniformRead);
			shader_SkinnedMesh_Binding.SetUniformBlock(skinnedSideParamsUBO, 3);
			shader_StaticMesh->Bind(cmd, shader_SkinnedMesh_Binding);

			cmd->beginRendering(renderInfo);
			cmd->setDynamicViewports(viewPorts);
			cmd->setCullMode(cullMode);
			if (!hasClear)
			{
				clearViewports();
				hasClear = true;
			}

			cmd->bindVertexBuffers(ctx.skinnedMesh_VertexBuffer);
			cmd->bindIndexBuffer(manager->GetIndexBlock());
			cmd->drawIndexedIndirect(indirectCommands, data.shadowMatrices.size() * commandSize);
			cmd->endRendering();
		};

	if (ctx.skinnedOneSideCommandSize > 0)
	{
		renderSkinnedCommands(ctx.skinnedOneSideCommandSize, data.skinnedOneSideIndirectCommands, vk::CullModeFlagBits::eNone);
		if (ctx.skinnedTwoSideCommandSize > 0)
			skinnedSideParamsUBO->Barrier(cmd, BufferUsage::UniformRead, BufferUsage::TransferWrite);
	}
	if (ctx.skinnedTwoSideCommandSize > 0)
		renderSkinnedCommands(ctx.skinnedTwoSideCommandSize, data.skinnedTwoSideIndirectCommands, vk::CullModeFlagBits::eNone);

	// 场景里没有可投影的网格时也要清掉这些阴影视口（loadOp = eLoad），
	// 否则阴影图集保留上一帧的内容，体积光 / 透明物体会采到已删除物体的残影
	if (!hasClear && !clearRects.empty())
	{
		cmd->beginRendering(renderInfo);
		clearViewports();
		cmd->endRendering();
	}
}

// EVSM 的可分离模糊:每盏面光源在自己那块子图里跑 H/V 各 kAreaShadowBlurIterations 遍。
// 不能整张 atlas 一把模糊 —— 图集是共用的,整图模糊会把隔壁灯的矩抹进来。
void LightShadowDepthPass::DispatchAreaShadowEvsmBlur(
	SelfContext& ctx,
	const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	uint32_t atlasWidth,
	uint32_t atlasHeight)
{
	struct BlurParams {
		glm::ivec4 rect;		// x, y, width, height(atlas 像素)
		glm::ivec2 direction;
		int radius;
		int padding;
	};
	// 必须和 AreaShadowEvsmBlur.comp 的 local_size 一致
	constexpr uint32_t kWorkSize = 8;

	if (atlasWidth == 0 || atlasHeight == 0 || !_areaShadowEvsm || !_areaShadowEvsmTemp)
		return;

	auto evsm = _areaShadowEvsm;
	auto temp = _areaShadowEvsmTemp;

	auto dispatchPass = [&](const std::shared_ptr<Texture2D>& src, const std::shared_ptr<Texture2D>& dst,
		const glm::ivec2& direction, const AreaEvsmBlurParam& param)
	{
		BlurParams params;
		params.rect = glm::ivec4(int(param.rect.x), int(param.rect.y), int(param.rect.width), int(param.rect.height));
		params.direction = direction;
		params.radius = int(param.radius + 0.5f);
		params.padding = 0;

		auto paramsUBO = std::make_shared<UniformBlock>(sizeof(BlurParams));
		paramsUBO->WriteDataAsync(cmd, &params, sizeof(params));
		paramsUBO->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::UniformRead);

		// 用 Barrier 而不是 TransitionLayout:同一张图在两个 pass 之间可能布局不变(都是 GENERAL),
		// TransitionLayout 会提前返回,漏掉「写→读」这条执行依赖
		dst->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
		src->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);

		ComputeBindingRecord binding;
		binding.SetUniformBlock(paramsUBO, 0);
		binding.SetUniformTexture(src, vk::ImageAspectFlagBits::eColor, 1);
		binding.SetStorageImage(dst, vk::ImageAspectFlagBits::eColor, 2);

		_areaShadowEvsmBlurShader->Bind(cmd, binding);
		cmd->dispatch((uint32_t(param.rect.width) + kWorkSize - 1) / kWorkSize,
			(uint32_t(param.rect.height) + kWorkSize - 1) / kWorkSize, 1);
	};

	for (int iteration = 0; iteration < kAreaShadowBlurIterations; ++iteration)
	{
		for (auto& param : ctx.areaEvsmBlurParams)
		{
			dispatchPass(evsm, temp, glm::ivec2(1, 0), param);
			dispatchPass(temp, evsm, glm::ivec2(0, 1), param);
		}
	}

	// 交给光照侧采样的布局转换不在这里做:面光源可能整帧都被剔除(blur 不跑),那样这张图会停在
	// 「颜色附件」布局上,LightingPass 采样就是布局不匹配。所以统一放到 Execute 末尾无条件转一次
}
