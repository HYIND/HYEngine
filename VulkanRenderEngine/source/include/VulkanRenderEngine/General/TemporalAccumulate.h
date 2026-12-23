#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"


class HY_ENGINE_API TemporalAccumulate
{
public:
	// 信号类型（见 Temporal/TemporalAccumulate.comp）
	enum class SignalType : uint32_t
	{
		Default = 0,	// 表面运动矢量重投影（漫反射 GI 等）
		Specular = 1,	// 镜面：输入 alpha 是第一次反弹的命中距离，额外做虚像重投影，需要 metallicRoughnessMap
	};

	struct alignas(16) Params
	{
		uint32_t maxAccumulateCount;
		float depthThreshold = 0.02;
		float positiondistThreshold = 0.05;
		float normalThreshold = 0.988;
		float motionWeightScale = 0.05;
		// 历史裁剪：本帧快速历史 3×3 邻域的 YCoCg 均值 ± γ·σ；<= 0 关闭（见 Temporal/TemporalHistoryClamp.comp）
		float varianceClipGamma = 2.0f;
		// 调试输出（Scene3DRenderOption::DenoiseDebugMode）：0 = 关闭。非 0 时额外把热力图写到 GetDebugTexture()，
		// 正常的累积结果 / 矩照常输出，历史不受影响
		uint32_t debugMode = 0;
		uint32_t signalType = static_cast<uint32_t>(SignalType::Default);
		// 以下只在 Specular 时使用
		float hitDistanceThreshold = 0.0f;		// 命中距离判定的相对容差（shader 里再随粗糙度放宽到 3 倍）；<= 0 关闭（默认，反射内容边缘会闪）
		float virtualRoughnessStart = 0.2f;		// 粗糙度 <= 它：全部用虚像重投影
		float virtualRoughnessEnd = 0.75f;		// 粗糙度 >= 它：全部用表面重投影
		float fastHistoryLength = 6.0f;			// 快速历史（裁剪盒子）最多累积几帧，也是 anti-lag 时历史最多缩到的长度
		uint32_t fastHistoryValid = 0;			// 内部填写（快速历史图有没有有效内容），调用方不用管
		float specularMinAccumulate = 0.0f;		// 镜面信号：最光滑的表面最多累积几帧（粗糙度 0.05 → 0.5 过渡到 maxAccumulateCount）；<= 0 不限制（默认）
		float specularParallaxScale = 1.0f;		// 镜面信号：按视差缩短历史，历史期间允许反射偏移几个波瓣半角；越大越不缩（拖影多），<= 0 关闭
		uint32_t hitMotionValid = 0;			// 内部填写（有没有传 hitMotionMap），调用方不用管
		float antilagStrength = 1.0f;			// 超出裁剪盒子时缩短历史的力度（不进 UBO，给历史裁剪 Pass 的 push constant）

		// 物体 ID（可选，通用模块不强制要求）：以下两项内部填写（看调用方有没有传对应纹理），调用方不用管。
		// 开启后对重投影历史多加一条「物体身份是否相同」的判定，缓解「同法线/同深度但其实是两个不同物体」的误判（鬼影/漏光）。
		uint32_t entityIdValid = 0;				// 当前/历史表面 entityId 贴图是否都给了（见 currentEntityIdMap / prevEntityIdMap）
		uint32_t hitEntityIdValid = 0;			// 镜面虚像历史用的命中物体 entityId 贴图是否都给了（见 hitEntityIdMap / prevHitEntityIdMap）
		// 物体 ID 不匹配时的历史点权重（软判定，不是直接拒绝）：1.0 = 不管身份匹配与否都照收（相当于关闭该判定），
		// 0.0 = 不匹配就完全拒绝（等价于旧的硬判定）。默认给一个非零值，避免单样本命中噪声造成的逐帧硬切变闪烁；
		// 命中物体 ID 本身是「最后一个命中样本覆盖写」，逐帧有噪声，硬判定会被这个噪声直接放大成闪烁
		float entityMismatchWeight = 0.3f;
		// 命中距离的"没打中几何体"哨兵值（配合光追 Pass 的 tMax）：>= 它的命中距离视为"打到了天空"，
		// 求邻域中位数（GetHitDistance）时要排除，否则真实命中距离和这个哨兵值（通常 1000，比真实距离大几个数量级）
		// 混在同一批样本里求中位数，物体和天空交界处会在两者之间剧烈跳变。<= 0 关闭（不排除，旧行为）
		float hitDistanceSentinel = 0.0f;
		// 世界距离不匹配时的历史点权重（软判定，不是直接拒绝）：根因是这项检测只测切向滑动（法线/平面距离测
		// 的是垂直方向，测不出来），对运动矢量的亚像素误差很敏感，哪怕镜头完全静止也会逐帧概率性拒绝，
		// 把 trackHit 从"稳定的历史平均值"硬切成"这一帧充满噪声的 hitDistance"，在镜面场景里直接表现为闪烁。
		// 1.0 = 不管越界与否都照收（相当于关闭该判定），0.0 = 越界就完全拒绝（旧的硬判定）。
		// 越界程度越大权重越低（见 shader 里的 smoothstep 过渡，不是越界一半就全有或全无）
		float positionMismatchWeight = 0.5f;
	};

public:
	TemporalAccumulate(
		const std::string& temporalAccumulateShaderPath = "shader/Temporal/TemporalAccumulate.comp",
		const std::string& historyClampShaderPath = "shader/Temporal/TemporalHistoryClamp.comp");

	void Execute(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		const std::shared_ptr<Texture2D>& originImage,
		const std::shared_ptr<Texture2D>& positionMap,
		const std::shared_ptr<Texture2D>& normalMap,
		const std::shared_ptr<Texture2D>& depthMap,
		const std::shared_ptr<Texture2D>& motionVectorMap,
		const std::shared_ptr<Texture2D>& prevPositionMap,
		const std::shared_ptr<Texture2D>& prevNormalMap,
		const std::shared_ptr<Texture2D>& prevDepthMap,
		const std::shared_ptr<Texture2D>& outputColorImage,
		const std::shared_ptr<Texture2D>& outputMomentImage,
		const std::shared_ptr<Texture2D>& historyColorImage,
		const std::shared_ptr<Texture2D>& historyMomentImage,
		const Params& params,
		std::shared_ptr<UniformBlock>& curCameraUBO,
		std::shared_ptr<UniformBlock>& prevCameraUBO,
		const std::shared_ptr<Texture2D>& metallicRoughnessMap = nullptr,	// Specular 时读粗糙度；其他信号可以不给
		const std::shared_ptr<Texture2D>& hitMotionMap = nullptr,	// Specular：第一次反弹命中点的世界空间运动，没有就按静止处理
		// 以下四项均可选，不给（nullptr）时完全不影响现有行为——通用模块不强制要求物体 ID。
		const std::shared_ptr<Texture2D>& currentEntityIdMap = nullptr,	// 当前帧表面物体 ID（R32_UINT，通常是 gEntityId），与 prevEntityIdMap 同时给才生效
		const std::shared_ptr<Texture2D>& prevEntityIdMap = nullptr,		// 上一帧表面物体 ID（R32_UINT），与 currentEntityIdMap 同时给才生效
		const std::shared_ptr<Texture2D>& hitEntityIdMap = nullptr,		// 仅镜面信号：本帧命中物体 ID（R32_UINT，命中分辨率），与 prevHitEntityIdMap 同时给才生效
		const std::shared_ptr<Texture2D>& prevHitEntityIdMap = nullptr	// 仅镜面信号：上一帧命中物体 ID（R32_UINT），与 hitEntityIdMap 同时给才生效
	);

	// 上一次 Execute 的调试热力图（与输出同尺寸，RGBA16F）；那一次 debugMode 为 0 时返回空
	std::shared_ptr<Texture2D> GetDebugTexture() const;

private:
	ComputePipeline _pipeline;
	ComputePipeline _clampPipeline;		// 历史裁剪（用本帧快速历史的邻域，必须在累积之后单独一次 dispatch）
	std::shared_ptr<Texture2D> _debugTexture;		// 按需创建：开调试时按输出尺寸建，关调试后保留（下次直接复用）
	std::shared_ptr<Texture2D> _dummyDebugTexture;	// 不调试时绑定的 1×1 占位（shader 不会写它）
	std::shared_ptr<Texture2D> _dummyEntityIdTexture;	// 物体 ID 贴图未提供时绑定的 1×1 占位（R32_UINT，shader 不会写它，只在 valid 标志为 0 时被绑定但不读）
	// 快速历史（裁剪盒子的中心）：两张乒乓，按输出尺寸按需重建；_fastValid = 上一次写的那张有有效内容
	std::shared_ptr<Texture2D> _fastHistory[2];
	uint32_t _fastWriteIndex = 0;
	bool _fastValid = false;
	bool _debugWritten = false;
};
