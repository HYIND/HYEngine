#pragma once

#include "EngineExport.h"
#include <algorithm>
#include <memory>
#include <vector>

#include "StaticMesh.h"

// 一个 StaticMesh 的派生低模集合（LOD1..N）。
// 第 0 级永远是源 mesh 本身，不存放在这里 —— 依赖方向是单向的：
// StaticMeshLOD 依赖 StaticMesh 生成，但**不持有它**。
//
// 为什么不持有：LOD 链最终挂在 StaticMeshInfo / StaticMeshAssetInfo 里，而源 mesh 也
// 在那里。若本类再 shared_ptr 指回源，就是 mesh → lod → source(=mesh) 的循环引用，
// shared_ptr 环永远不会析构 → StaticMesh::~StaticMesh() 里的 RetireMesh 永远调不到
// → 间接绘制段永不退休、显存只增不减。这种泄漏要跑很久才看得见，非常难查。
class HY_ENGINE_API StaticMeshLOD
{
public:
	struct Level
	{
		std::shared_ptr<StaticMesh> mesh;
		float cumulativeError = 0.0f;	// 相对源 mesh 的累积简化误差（世界单位）
	};

	StaticMeshLOD() = default;

	size_t Count() const { return _levels.size(); }			// 低模数量，0 = 没有 LOD
	size_t LevelCount() const { return _levels.size() + 1; }	// 含源的级数

	// 取第 level 级低模。level 应 >= 1 —— 0 级就是源，调用方自己手里有，不必绕这一圈。
	// 传 0 或越界都钳到有效范围，绝不返回无效引用。
	// 越界钳到**最粗**一级而不是退回 0：远处物体突然换成最精细的网格，三角形数暴涨，
	// 比不做 LOD 还慢；宁可粗糙也不能掉帧。
	const std::shared_ptr<StaticMesh>& At(size_t level) const
	{
		static const std::shared_ptr<StaticMesh> kEmpty;
		const size_t n = _levels.size();
		if (n == 0)
			return kEmpty;
		if (level == 0)
			level = 1;
		if (level > n)
			level = n;
		return _levels[level - 1].mesh;
	}

	float CumulativeError(size_t level) const
	{
		if (level == 0 || _levels.empty())
			return 0.0f;
		if (level > _levels.size())
			level = _levels.size();
		return _levels[level - 1].cumulativeError;
	}

	// 逐级简化生成低模（LOD1..N），内部用 meshoptimizer。源从参数进来，用完不留。
	// ratios = 各级**占源 mesh 的累积三角形比例**，必须递减；传空用默认
	// {0.5, 0.25, 0.125, 0.06}。级数还会按三角形数上限裁剪（小物件少做几级）。
	// 生成是 O(n log n)，10 万面约 30ms —— 只能在加载/离线阶段调，不要放帧里。
	// 链生成后不可变（渲染线程 lock-free 读），重复调用直接返回 false。
	bool GenerateLevels(const std::shared_ptr<StaticMesh>& source,
		const std::vector<float>& ratios = {});
	std::shared_ptr<StaticMeshLOD> Clone() const;

private:
	std::vector<Level> _levels;
};

// 从一个 mesh 建整条 LOD 链。面数太少、简化失败、或链为空时返回 nullptr（= 没有 LOD）。
// 唯一的生成入口。调用方（资产加载）自己决定何时建、建不建；AddMesh 这类数据装载接口
// 不做兜底，传 nullptr 就是真的没有 LOD。
HY_ENGINE_API std::shared_ptr<StaticMeshLOD> BuildStaticMeshLOD(const std::shared_ptr<StaticMesh>& mesh);

// ── 选级 ──
// 屏幕空间误差：世界空间误差 worldError（米）在距离 distance 处投影到屏幕上的像素数。
// pixelsPerWorldUnit = screenHeight / (2 * tan(fovY * 0.5))，每帧算一次即可。
// 这样选级的依据是"人眼能不能看出差别"，而不是"距离多少米"——同一距离上，一栋楼和
// 一只杯子该用的精度差了好几个数量级，距离阈值没法同时满足；换分辨率/改 FOV 也不用重调。
HY_ENGINE_API float LODScreenErrorPixels(float worldError, float pixelsPerWorldUnit, float distance);

// 按 SSE 选级：从最粗一级往前找，第一个误差不超过阈值的级就用它。
// 全都超过阈值（= 足够近，粗糙轮廓看得出来了）时返回 0，即源 mesh。
// errorScale：LOD 误差是在 mesh 局部空间算的，而 distance 是世界空间。模型被缩放过
// 时两者尺度不一致（放大 10 倍 → 实际误差也放大 10 倍），由调用方传入世界缩放。
HY_ENGINE_API size_t SelectLOD(const StaticMeshLOD& lod, float pixelsPerWorldUnit, float distance,
	float errorScale = 1.0f, float thresholdPixels = 1.5f);
