#include "vkstdafx.h"
#include "VulkanRenderEngine/Base/StaticMeshLOD.h"

#include "meshoptimizer.h"

#include <algorithm>

namespace
{
	// ── LOD 生成下限约束──
	constexpr size_t kMinSourceTriangles = 64;		// 源低于此不生成 LOD
	constexpr size_t kMinLodTriangles = 32;			// 任何一级的绝对下限，再少轮廓就塌成一根棍
	constexpr float  kMinReduction = 0.85f;			// 一级至少砍掉 15%，否则不占档位

	// 级数按三角形数裁，不一律跑满档位：每级顶点是独立拷贝，默认 4 档
	// （0.75+0.5+0.25+0.125）加起来约是原网格顶点数的 1.625 倍，一个几百面的
	// 小物件做满级纯属浪费。
	size_t ChooseLevelCount(size_t triangleCount)
	{
		if (triangleCount < 500)   return 0;
		if (triangleCount < 2000)  return 2;
		if (triangleCount < 20000) return 3;
		return 4;
	}

	// 从 src（上一级）简到 stepRatio，产出新 mesh 与本次简化误差。
	// 简化不动了（硬边/边界太多）或收益太小就返回 nullptr —— 绝不能 push 一个 error=0
	// 的级，否则 SelectLOD 会把它当成"误差 0 = 完美"，整个场景切到最粗一级。
	std::shared_ptr<StaticMesh> SimplifyOne(const StaticMesh& src, float stepRatio, float& outError)
	{
		outError = 0.0f;

		const std::vector<unsigned int>& srcIndices = src.GetIndices();
		const std::vector<Vertex>& srcVerts = src.GetVertices();

		const size_t srcTriangles = srcIndices.size() / 3;
		if (srcTriangles < kMinSourceTriangles || srcVerts.empty())
			return nullptr;

		// 绝对下限优先于比例：最粗那一级也不能少于 kMinLodTriangles，否则细长物体会
		// 塌成火柴棍。比例小到撞下限时，这一级实际就是 kMinLodTriangles，由下面的
		// 收益判据决定要不要留。
		const size_t targetTriangles = std::max(
			size_t(double(srcTriangles) * double(stepRatio)), kMinLodTriangles);
		if (targetTriangles >= srcTriangles)
			return nullptr;

		// destination 必须能容纳最坏情况 index_count 个元素（不是 targetIndexCount）
		std::vector<unsigned int> lodIndices(srcIndices.size());
		float resultError = 0.0f;

		const size_t lodCount = meshopt_simplify(
			lodIndices.data(), srcIndices.data(), srcIndices.size(),
			&srcVerts[0].Position.x, srcVerts.size(), sizeof(Vertex),
			targetTriangles * 3,			// 直接用三角形数表达，不为对齐再写 -= %3
			1e30f,							// 纯按三角形数简化，不因误差上限提前停
			meshopt_SimplifyErrorAbsolute,	// result_error 直接用世界单位，省掉"乘包围球半径"
			&resultError);

		// 退化到绝对下限以下，或者砍不掉 kMinReduction 那么多：这一级既省不了三角形
		// 又白占一份显存和一个档位，后面的级还得从它再简一次，不如在这里收链。
		if (lodCount < kMinLodTriangles * 3)
			return nullptr;
		if (lodCount >= size_t(double(srcIndices.size()) * double(kMinReduction)))
			return nullptr;

		lodIndices.resize(lodCount);

		// meshopt_simplify 只改索引，顶点数组原样保留。不做 vfetch 压缩的话显存和
		// 顶点着色器开销一点没省，只省了光栅化——"LOD 做了但没效果"最常见的原因。
		std::vector<Vertex> lodVerts(srcVerts.size());
		const size_t lodVertCount = meshopt_optimizeVertexFetch(
			lodVerts.data(), lodIndices.data(), lodCount,
			srcVerts.data(), srcVerts.size(), sizeof(Vertex));
		lodVerts.resize(lodVertCount);

		outError = resultError;
		return std::make_shared<StaticMesh>(lodVerts, lodIndices);
	}
}

bool StaticMeshLOD::GenerateLevels(const std::shared_ptr<StaticMesh>& source,
	const std::vector<float>& ratiosIn)
{
	// 链生成后不可变：渲染线程会 lock-free 读 _levels。要重建请整体换一个新的
	// StaticMeshLOD，不要原地清空重填。
	if (!source || !_levels.empty())
		return false;

	const size_t srcIndexCount = source->GetIndices().size();
	if (srcIndexCount == 0)
		return false;

	static const std::vector<float> kDefaultRatios{ 0.75f, 0.5f, 0.25f, 0.125f };
	const std::vector<float>& ratios = ratiosIn.empty() ? kDefaultRatios : ratiosIn;

	const size_t maxLevels = std::min(ratios.size(), ChooseLevelCount(srcIndexCount / 3));
	if (maxLevels == 0)
		return false;

	std::shared_ptr<StaticMesh> prev = source;
	float prevRatio = 1.0f;		// 上一级占源 mesh 的实际比例
	float cumError = 0.0f;

	for (size_t i = 0; i < maxLevels; ++i)
	{
		const float targetRatio = std::clamp(ratios[i], 0.01f, 0.95f);

		// ratios 是"占源 mesh 的累积比例"，逐级简化要换算成"相对上一级"的步长
		const float stepRatio = targetRatio / prevRatio;
		// 只防"比例不再下降"（ratiosIn 传了重复值或非递减序列）；"砍得太少"由
		// SimplifyOne 里的 kMinReduction 判，两个检查职责不重叠。
		if (stepRatio >= 0.99f)
			break;

		float stepError = 0.0f;
		std::shared_ptr<StaticMesh> next = SimplifyOne(*prev, stepRatio, stepError);
		// 这一级砍不动就跳过，不能 break 连累后面：温和目标（0.75）常因硬边/边界
		// 被拓扑卡住，而更激进的目标反而砍得动。跳过时 prev / prevRatio 不变，
		// 下一级的 stepRatio 换算自动仍然对。
		if (!next)
			continue;

		// 误差必须累积：LOD2 相对源的总误差 = LOD0→1 + LOD1→2，不是单次简化量。
		// 不累积会让 LOD3 被判成"比实际精细得多"，远处直接糊成一片。
		cumError += stepError;
		_levels.push_back(Level{ next, cumError });

		// 用实际结果而非目标更新，简化没达标时下一级的步长才正确
		prevRatio = float(next->GetIndices().size()) / float(srcIndexCount);
		prev = std::move(next);
	}

	return !_levels.empty();
}

std::shared_ptr<StaticMeshLOD> StaticMeshLOD::Clone() const
{
	if (_levels.empty())
		return nullptr;

	auto other = std::make_shared<StaticMeshLOD>();
	other->_levels.reserve(_levels.size());

	for (const Level& src : _levels)
	{
		Level level;
		level.cumulativeError = src.cumulativeError;
		if (src.mesh)
			level.mesh = src.mesh->Clone();
		other->_levels.push_back(std::move(level));
	}

	return other;
}


std::shared_ptr<StaticMeshLOD> BuildStaticMeshLOD(const std::shared_ptr<StaticMesh>& mesh)
{
	if (!mesh)
		return nullptr;

	auto lod = std::make_shared<StaticMeshLOD>();
	return lod->GenerateLevels(mesh) ? lod : nullptr;
}

float LODScreenErrorPixels(float worldError, float pixelsPerWorldUnit, float distance)
{
	if (worldError <= 0.0f)
		return 0.0f;
	return worldError * pixelsPerWorldUnit / (distance > 1e-4f ? distance : 1e-4f);
}

size_t SelectLOD(const StaticMeshLOD& lod, float pixelsPerWorldUnit, float distance, float errorScale, float thresholdPixels)
{
	for (size_t level = lod.Count(); level > 0; --level)
	{
		const float error = lod.CumulativeError(level) * errorScale;

		// 误差 <= 0 说明这一级没有误差数据（生成失败/漏填）。必须跳过：
		// LODScreenErrorPixels 对非正值返回 0，而 0 <= 阈值恒成立，会被误判成
		// "误差 0 = 完美"，整个场景一下子切到最粗一级。
		if (error <= 0.0f)
			continue;

		if (LODScreenErrorPixels(error, pixelsPerWorldUnit, distance) <= thresholdPixels)
			return level;
	}
	return 0;
}
