#include "vkstdafx.h"
#include "VulkanRenderEngine/Base/StaticMeshLOD.h"

#include "meshoptimizer.h"

#include <algorithm>

namespace
{
	// 级数按三角形数裁，不一律 5 级：每级顶点是独立拷贝，5 级加起来约为原 mesh
	// 的 93% 额外显存，一个几百面的小物件做满级纯属浪费。
	size_t ChooseLevelCount(size_t triangleCount)
	{
		if (triangleCount < 500)   return 0;
		if (triangleCount < 2000)  return 2;
		if (triangleCount < 20000) return 3;
		return 4;
	}

	// 从 src 简到 ratio（相对 src 自身的索引数比例），产出新 mesh 与本次简化误差。
	// 简化不动了（硬边/边界太多）或已退化时返回 nullptr —— 绝不能 push 一个 error=0
	// 的级，否则 SelectLOD 会把它当成"误差 0 = 完美"，整个场景切到最粗一级。
	std::shared_ptr<StaticMesh> SimplifyOne(const StaticMesh& src, float stepRatio, float& outError)
	{
		outError = 0.0f;

		const std::vector<unsigned int>& srcIndices = src.GetIndices();
		const std::vector<Vertex>& srcVerts = src.GetVertices();

		if (srcIndices.size() < 36 || srcVerts.empty())		// 少于 12 个三角形不值得简化
			return nullptr;

		size_t targetIndexCount = size_t(float(srcIndices.size()) * stepRatio);
		targetIndexCount -= targetIndexCount % 3;
		if (targetIndexCount < 12)
			return nullptr;

		// destination 必须能容纳最坏情况 index_count 个元素（不是 targetIndexCount）
		std::vector<unsigned int> lodIndices(srcIndices.size());
		float resultError = 0.0f;

		const size_t lodCount = meshopt_simplify(
			lodIndices.data(), srcIndices.data(), srcIndices.size(),
			&srcVerts[0].Position.x, srcVerts.size(), sizeof(Vertex),
			targetIndexCount,
			1e30f,							// 纯按三角形数简化，不因误差上限提前停
			meshopt_SimplifyErrorAbsolute,	// result_error 直接用世界单位，省掉"乘包围球半径"
			&resultError);

		// 没简化动（拓扑约束把折叠全否了），或退化得没法用
		if (lodCount >= size_t(float(srcIndices.size()) * 0.95f) || lodCount < 12)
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

	static const std::vector<float> kDefaultRatios{ 0.5f, 0.25f, 0.125f, 0.06f };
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
		if (stepRatio >= 0.95f)		// 比例没递减，再简化也没意义
			break;

		float stepError = 0.0f;
		std::shared_ptr<StaticMesh> next = SimplifyOne(*prev, stepRatio, stepError);
		if (!next)
			break;					// 这一级做不出来，后续级基于它也无从谈起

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
