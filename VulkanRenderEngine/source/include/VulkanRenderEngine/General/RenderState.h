#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/EffectMaterial.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine/General/RenderItem.h"
#include "VulkanRenderEngine/RenderOption.h"
#include "VulkanRenderEngine/Base/TextureCube.h"
#include "VulkanRenderEngine/Base/DynamicBlock.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "VulkanRenderEngine/General/DDGIVolumeDesc.h"
#include "CommonData/RenderOverlay.h"

struct RenderFrameProfile;	// VulkanRenderEngine/General/RenderProfiler.h
struct EditorFrameSelection;	// VulkanRenderEngine/General/EditorViewport.h
class Texture2D;

struct alignas(16) Plane {
	glm::vec3 normal;
	float distance;

	Plane() = default;
	Plane(const glm::vec3& pointOnPlane, const glm::vec3& n);
	Plane(const glm::vec3& n, float d);
	float getSignedDistanceToPlane(const glm::vec3& point) const;
};

struct alignas(16) Frustum
{
	Plane nearFace;
	Plane farFace;
	Plane rightFace;
	Plane leftFace;
	Plane topFace;
	Plane bottomFace;

	std::array<glm::vec4, 8> corners;

	Frustum() = default;
	Frustum(const glm::mat4& viewProj);

	HY_ENGINE_API bool IsAABBOnFrustum(AABB& aabb);
	HY_ENGINE_API bool IsSphereOnFrustum(const glm::vec3& center, float radius);
	HY_ENGINE_API bool IsPointOnFrustum(const glm::vec3& pos);
	HY_ENGINE_API bool IsIntersectsFrustum(Frustum& other);
};

class DirLight;
class PointLight;
class SpotLight;
class AreaLight;
class AtlasMap;

// 一张 shadow map 对应的绘制数据。
// 按「shadow map」而不是按「光源」挂：一个光源可能对应多张 —— dir 有 N 个级联、point 有 6 面，
// spot/area 各一张。只有按这个粒度分，每张图才能独立选级。
struct ShadowViewDrawData
{
	std::vector<uint8_t> oneSideItemLodLevels;
	std::vector<uint8_t> twoSideItemLodLevels;

	std::vector<IndirectDrawCommand> oneSide;
	std::vector<IndirectDrawCommand> twoSide;

	void Clear()
	{
		oneSideItemLodLevels.clear();
		twoSideItemLodLevels.clear();
		oneSide.clear();
		twoSide.clear();
	}
};

struct DirLightInfo
{
	std::shared_ptr<DirLight> light;
	bool renderCube;
	uint32_t entityId = UINT32_MAX;	// 所属实体，和 Scene3DRenderOption::shadowDebugEntity 比较

	struct cascadeData {
		uint32_t id = 0;					// atlas 子图 id，由 UpdateShadowAtlas 填；0 也可能是有效 id，看分配是否成功
		float cascadePlaneDistance = 0;
		glm::mat4 lightSpaceMatrix = glm::mat4(1.0f);
		float radius = 0;
		glm::vec3 center = glm::vec3(0.0f);

		ShadowViewDrawData shadowDraw;		// 一个级联一张 shadow map
	};
	std::vector<cascadeData> cascades;
};

struct SpotLightInfo
{
	std::shared_ptr<SpotLight> light;
	bool renderCube;

	struct Atlas
	{
		uint32_t id = 0;
	};
	std::shared_ptr<Atlas> atlas;

	ShadowViewDrawData shadowDraw;		// 聚光灯只占一张
};

struct PointLightInfo
{
	std::shared_ptr<PointLight> light;
	bool renderCube;

	struct Atlas
	{
		uint32_t ids[6] = { 0 };
		bool enable[6] = { false };
	};
	std::shared_ptr<Atlas> atlas;

	// 六面立方体阴影，每面一张 shadow map，所以每面独立选级
	std::array<ShadowViewDrawData, 6> shadowDraw;
};

struct AreaLightInfo
{
	std::shared_ptr<AreaLight> light;
	bool renderCube;

	// 阴影 atlas 槛位(仿 SpotLightInfo::Atlas):面光源阴影用虚拟聚光灯视锥,和 Spot 光同样只占一块矩形区域
	struct Atlas
	{
		uint32_t id = 0;
	};
	std::shared_ptr<Atlas> atlas;

	ShadowViewDrawData shadowDraw;		// 面光源用虚拟聚光灯投影，同样只有一张
};

struct alignas(16) TransAndMaterialIndex
{
	glm::mat4 model;
	uint32_t materialIndex = 0;
	uint32_t entityId = UINT32_MAX;		// 放在 materialIndex 后面的填充里，大小不变（只读 model / materialIndex 的 shader 不用改）
};
static_assert(sizeof(TransAndMaterialIndex) == 80, "TransAndMaterialIndex 的大小变了：读它的 shader（FrustumCulling / 阴影等）数组步长要一起改");

struct alignas(16) GeometryRenderData
{
	alignas(16) glm::mat4 curTransform = glm::mat4(1.0f);
	alignas(16) glm::mat4 prevTransform = glm::mat4(1.0f);
	uint32_t materialIndex = 0;
	// 所属实体（编辑器的实体 ID 缓冲用）。shader 里写 entityId + 1，UINT32_MAX 溢出成 0 = 没有物体。
	// 放在 materialIndex 后面的填充里，大小不变
	uint32_t entityId = UINT32_MAX;
};
static_assert(sizeof(GeometryRenderData) == 144, "GeometryRenderData 的大小变了：geometrypass_*.vs 的 RenderData 要一起改");

struct alignas(16) SkinnedMotionData
{
	uint32_t enabled = 0;			// 1 = 上一帧的蒙皮顶点可用，做重投影；0 = 没有上一帧数据
	uint32_t vertexOffset = 0;		// 本帧顶点区间在本帧蒙皮顶点缓冲里的起始顶点
	uint32_t prevVertexOffset = 0;	// 上一帧顶点区间在上一帧蒙皮顶点缓冲里的起始顶点
	uint32_t vertexCount = 0;		// 顶点数量（本帧与上一帧必须一致才算有效）
};

struct alignas(16) ParticleInstance
{
	alignas(16) glm::vec3 position = glm::vec3(0.0f);						// 世界空间中心
	float extentX = 1.0f;													// billboard 全宽（= transform 的 scale.x）
	float extentY = 1.0f;													// billboard 全高（= transform 的 scale.y）
	float roll = 0.0f;														// billboard 绕视轴旋转（弧度，0 = 与相机对齐）
	uint32_t mask = 0;														// billboard 的片元裁剪：0 None / 1 Disc / 2 SoftDisc
	uint32_t flags = 0;														// bit0 = 有材质，bit1 = mesh 几何
	alignas(16) glm::vec4 color = glm::vec4(1.0f);							// rgb = tint（乘材质 albedo），a = alpha（乘材质 opacity）
	alignas(16) glm::vec3 scale = glm::vec3(1.0f);							// mesh 几何（内置球 / 模型）的缩放
	uint32_t materialIndex = 0xffffffffu;									// 材质 SSBO 下标，0xffffffff = 没有材质
	alignas(16) glm::vec4 rotation = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);		// quat(x, y, z, w)，mesh 几何的朝向
	EffectMaterialSample effect;
};
static_assert(offsetof(ParticleInstance, effect) == 80);
static_assert(sizeof(ParticleInstance) == 128, "ParticleInstance 必须与 shader 的 std430 布局一致");

struct SkinnedVertexBufferState
{
	std::shared_ptr<VertexBufferBlock> buffer;
};

struct HY_ENGINE_API FrameHistoryData
{
	struct SkinnedMeshRange
	{
		uint32_t vertexStart = 0;
		uint32_t vertexCount = 0;
	};

	struct PoseInfo
	{
		uint32_t globalTransformCount = 0;
		std::unordered_map<std::string, SkinnedMeshRange> meshes;
	};

	std::shared_ptr<SkinnedVertexBufferState> skinnedMesh_VertexBuffer = std::make_shared<SkinnedVertexBufferState>();
	std::unordered_map<const VKRenderContext::SkinnedPoseHistory*, PoseInfo> poses;
};

struct RenderState
{
	// 相机参数
	struct CameraParams
	{
		glm::mat4 projection;
		glm::mat4 view;
		glm::vec3 position;
		glm::vec3 direction;
		glm::vec3 directionUp;
		glm::vec3 directionRight;
		float nearPlane = 0.1f;
		float farPlane = 1000.f;
		float fov = 80.f;
		Frustum frustum;

		glm::mat4 firstPersonTransform = glm::mat4(1.0f);
		glm::mat4 prevFirstPersonTransform = glm::mat4(1.0f);
		float firstPersonFov = 0.f;
		float firstPersonScale = 1.f;

		// 本相机启用的渲染叠加层（RenderOverlay 位掩码），与图元 overlayTarget 按位与，非零才画
		RenderOverlay enableOverlay = RenderOverlayDef::AllViews;

		std::shared_ptr<UniformBlock> curUBO;
		std::shared_ptr<UniformBlock> prevUBO;
	} camera;

	// 帧缓冲参数
	struct FramebufferParams {
		uint32_t width;
		uint32_t height;
	} framebuffer;

	// 光照参数
	struct LightParams {
		std::vector<std::shared_ptr<DirLightInfo>> dirLightInfos;
		std::vector<std::shared_ptr<PointLightInfo>> pointLightInfos;
		std::vector<std::shared_ptr<SpotLightInfo>> spotLightInfos;
		std::vector<std::shared_ptr<AreaLightInfo>> areaLightInfos;

		std::shared_ptr<StorageBlock> ssbo_dirLightMeta;
		std::shared_ptr<StorageBlock> ssbo_dirLightCascade;
		std::shared_ptr<StorageBlock> ssbo_dirLightCascadeDistances;
		std::shared_ptr<StorageBlock> ssbo_pointLightMeta;
		std::shared_ptr<StorageBlock> ssbo_spotLightMeta;
		std::shared_ptr<StorageBlock> ssbo_areaLightMeta;

		std::shared_ptr<AtlasMap> shadowAtlas;
		std::shared_ptr<AtlasMap> areaAtlas;
		std::shared_ptr<Texture2D> areaShadowEvsmAtlas;
	} lights;

	// 渲染对象
	struct RenderObjects {
		VKRenderObjectData::SceneStaticRenderData sceneStaticRenderData;
		VKRenderObjectData::SceneSkinnedRenderData sceneSkinnedRenderData;
	} objects;

	// 场景里手动放置的 DDGI 体积（DDGIVolumeComponent），级联体积由渲染器按相机生成
	struct DDGISceneData {
		std::vector<DDGIVolumeDesc> volumes;
	} ddgi;

	struct IndirectCommands {
		std::vector<IndirectDrawCommand> staticMesh_OneSideCommand;
		std::vector<IndirectDrawCommand> staticMesh_TwoSideCommand;

		// 第一人称叠加层：不做 HZB / 遮挡剔除，PreCalculate 直接产出全量 CPU 命令，
		// 各 Pass 上传后 drawIndexedIndirect（一次普通 indirect，不是 IndirectCount）。
		// 静态 FP 用独立几何数据 SSBO（模型矩阵已乘 firstPersonTransform）；蒙皮 FP 共用普通蒙皮的那份。
		std::vector<IndirectDrawCommand> staticMesh_OneSideFPCommand;
		std::vector<IndirectDrawCommand> staticMesh_TwoSideFPCommand;
		std::shared_ptr<StorageBlock> ssbo_StaticMeshFP_GeometryRenderData;

		// 阴影命令不再放在这里：每张 shadow map 一份，挂在对应光源的 Info 结构上
		// （ShadowViewDrawData::oneSide / twoSide），由 PreCalculatePass 直接填好。
		std::shared_ptr<StorageBlock> ssbo_StaticMesh_TransformAndMaterialIndices;
		std::shared_ptr<StorageBlock> ssbo_StaticMesh_WorldAABB;
		std::shared_ptr<StorageBlock> ssbo_StaticMesh_GeometryRenderData;
		std::shared_ptr<StorageBlock> ssbo_StaticMesh_OneSideSourceCommand;
		std::shared_ptr<StorageBlock> ssbo_StaticMesh_TwoSideSourceCommand;
		std::shared_ptr<IndirectBufferBlock> ssbo_StaticMesh_OneSideCompactedCommand;
		std::shared_ptr<IndirectBufferBlock> ssbo_StaticMesh_TwoSideCompactedCommand;
		std::shared_ptr<IndirectBufferBlock> ssbo_StaticMesh_OneSideDrawCount;
		std::shared_ptr<IndirectBufferBlock> ssbo_StaticMesh_TwoSideDrawCount;

		// 半透明 OIT 的 GPU 压缩绘制：和不透明的 ssbo_StaticMesh_* 同一套机制（全局源命令、
		// 全局 AABB/GeometryRenderData、压缩输出、原子计数），只是数据源是半透明列表。
		// Sorted 模式完全不用这一组（Sorted 走 CPU 回读 + 全局排序逐物体绘制，见 sortedTransparentCullItems）
		std::vector<IndirectDrawCommand> transparentMesh_OneSideCommand;
		std::vector<IndirectDrawCommand> transparentMesh_TwoSideCommand;

		// 静态半透明第一人称叠加层（仅 OIT 路径；Sorted 走 CPU 排序，和其他透明混排）
		std::vector<IndirectDrawCommand> transparentMesh_OneSideFPCommand;
		std::vector<IndirectDrawCommand> transparentMesh_TwoSideFPCommand;
		std::shared_ptr<StorageBlock> ssbo_TransparentMeshFP_GeometryRenderData;

		std::shared_ptr<StorageBlock> ssbo_TransparentMesh_WorldAABB;
		std::shared_ptr<StorageBlock> ssbo_TransparentMesh_GeometryRenderData;
		std::shared_ptr<StorageBlock> ssbo_TransparentMesh_OneSideSourceCommand;
		std::shared_ptr<StorageBlock> ssbo_TransparentMesh_TwoSideSourceCommand;
		std::shared_ptr<IndirectBufferBlock> ssbo_TransparentMesh_OneSideCompactedCommand;
		std::shared_ptr<IndirectBufferBlock> ssbo_TransparentMesh_TwoSideCompactedCommand;
		std::shared_ptr<IndirectBufferBlock> ssbo_TransparentMesh_OneSideDrawCount;
		std::shared_ptr<IndirectBufferBlock> ssbo_TransparentMesh_TwoSideDrawCount;

		std::vector<IndirectDrawCommand> skinnedMesh_OneSideCommand;
		std::vector<IndirectDrawCommand> skinnedMesh_TwoSideCommand;
		std::vector<IndirectDrawCommand> transparentMesh_SkinnedOneSideCommand;
		std::vector<IndirectDrawCommand> transparentMesh_SkinnedTwoSideCommand;

		// 蒙皮第一人称叠加层：命令独立一份，GeometryRenderData / palette / motion 与普通蒙皮共用
		std::vector<IndirectDrawCommand> skinnedMesh_OneSideFPCommand;
		std::vector<IndirectDrawCommand> skinnedMesh_TwoSideFPCommand;
		std::vector<IndirectDrawCommand> transparentMesh_SkinnedOneSideFPCommand;
		std::vector<IndirectDrawCommand> transparentMesh_SkinnedTwoSideFPCommand;
		std::shared_ptr<StorageBlock> skinnedMesh_PaletteBuffer;
		std::shared_ptr<StorageBlock> ssbo_SkinnedMesh_TransformAndMaterialIndices;
		std::shared_ptr<StorageBlock> ssbo_SkinnedMesh_GeometryRenderData;
		std::shared_ptr<StorageBlock> ssbo_SkinnedMesh_MotionData;
	} indirectCommands;   

	// 蒙皮重投影的两帧关系数据：和 FlightSync 的 curframeTimeLine/preFrameTimeLine 一样，
	// 本帧这份在构建 FrameData 时 make_shared，上一帧那份直接取上一帧 state 里的那份
	std::shared_ptr<FrameHistoryData> curFrameSkinnedData;
	std::shared_ptr<FrameHistoryData> preFrameSkinnedData;

	// 独立 IBL 资源：由 IBLPreCalculatePass 统一生产，消费者不关心来源（大气 / 天空盒 / 后续云）。
	// 天空源 Pass 只负责产出自己的 skyCube 并通过 skyCubeRevision 上报变化。
	struct IBLParams {
		std::shared_ptr<TextureCube> diffuse;
		std::shared_ptr<TextureCube> prefilter;
		std::shared_ptr<Texture2D> brdfLUT;
		std::shared_ptr<TextureCube> finalSkyCube;	// 云 + 背景合成后的最终天空 cube，反射 / GI 与 IBL 共用

		// 原始天空（大气 / 天空盒，不含云）的辐照度 cube：云环境项的物理来源 E_sky。
		// 由 SkyIBLDiffusePreCalculatePass 生产，永远有效（无背景时为黑）。
		std::shared_ptr<TextureCube> skyDiffuse;
		uint64_t skyDiffuseRevision = 0;			// skyDiffuse 内容变化时递增，云 cube 据此触发重算
	} iblParams;

	struct SkyBoxParams {
		std::shared_ptr<TextureCube> skyCube;
		uint64_t skyCubeRevision = 0;	// skyCube 内容变化时递增，供 IBLPreCalculatePass 判断 dirty
		bool hasSkyBoxPreData = false;
	} skyboxParams;

	struct SkyAtmosphereParams {
		bool hasSkyAtmospherePreData = false;
		std::shared_ptr<Texture2D> transmittanceLut;
		uint64_t transmittanceRevision = 0;	// transmittanceLut 内容变化时递增（纹理对象复用，指针不变），供云等消费端判断 dirty
		std::shared_ptr<Texture2D> multiScatteringLut;
		std::shared_ptr<Texture2D> skyViewLut;
		std::shared_ptr<TextureCube> skyCube;
		uint64_t skyCubeRevision = 0;	// skyCube 内容变化时递增，供 IBLPreCalculatePass 判断 dirty
	} skyAtmosphereParams;

	// 体积云预计算产物：独立的云 cube，RGB = 云自身单散射 S，A = 透射率 T，不读大气 / 天空盒背景。
	// 与背景的合成（S + T * L_bg）在 IBLPreCalculatePass 里做，产物是 state.iblParams.finalSkyCube。
	struct CloudCubeParams {
		std::shared_ptr<TextureCube> skyCube;
		uint64_t skyCubeRevision = 0;	// 云参数变化时递增
		bool hasCloudPreData = false;
	} cloudCubeParams;

	// 渲染记录，由renderer填入
	struct RenderRecord {
		uint32_t frameIndex = 0;
		int64_t frameStartMicroTimeStamp = 0;		//帧启动时间
		int64_t frameEndMicroTimeStamp = 0;			//帧完成时间
	} renderRecord;

	// 渲染性能统计：只有编辑器打开「渲染性能」窗口时才非空（见 RenderProfiler.h）
	std::shared_ptr<RenderFrameProfile> profile;

	// 编辑器选中显示：帧派发时从 EditorViewportChannel 取的快照（GlobalConfig::EditorViewportFeatures 关闭、
	// 或者没选东西时为空）。选中遮罩 Pass 和描边 Pass 读同一份
	std::shared_ptr<EditorFrameSelection> editorSelection;

	Scene3DRenderOption option;

	// Issuing world, preserved even if the pipeline skips or repeats a frame.
	uint64_t sceneGeneration = 0;
};

class HY_ENGINE_API RenderStateBuilder
{
public:
	RenderStateBuilder& SetCamera(const glm::mat4& proj, const glm::mat4& view,
		const glm::vec3& pos, const glm::vec3& dir, const glm::vec3& dirUp, const glm::vec3& dirRight,
		float nearP, float farP, float fov);
	RenderStateBuilder& SetFirstPerson(const glm::mat4& firstPersonTransform, float firstPersonFov, float firstPersonScale);
	RenderStateBuilder& SetOverlayMask(uint32_t enableOverlay);
	std::shared_ptr<RenderState> Build();

private:
	std::shared_ptr<RenderState> context;
};
