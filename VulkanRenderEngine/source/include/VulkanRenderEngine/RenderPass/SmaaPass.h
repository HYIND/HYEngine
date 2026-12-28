#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"

// SMAA 1x 全屏后处理抗锯齿（3 个 compute pass）：
//   1) Luma 边缘检测：读 LDR 颜色 -> edgesTex（RG，内部持有）
//   2) 混合权重计算：读 edgesTex + AreaTex / SearchTex LUT -> blendTex（RGBA，内部持有）
//   3) 邻域混合：读 blendTex + LDR 颜色 -> 抗锯齿后的画面
// 放在 GlobalPostProcessPass 之后（SceneRenderGraph 之外的后处理段），2D / UI 叠加之前。
// 输入 / 输出都是已完成色调映射 + Gamma 编码的 RGBA8 LDR 图（非 sRGB 视图）。
// 三个 pass 录进同一个命令缓冲，末尾只提交一次；
// 四个纹理（含 LUT）均懒加载：首次 Draw 时创建，之后仅当未初始化或尺寸不一致时重建。
class HY_ENGINE_API SmaaPass
{
public:
	SmaaPass(
		const std::string& edgeDetectionShaderPath,
		const std::string& blendingWeightShaderPath,
		const std::string& neighborhoodBlendingShaderPath
	);

	// outPut / colorBuffer 必须同尺寸，且格式都是 RGBA8（后处理最终画面）。
	void Draw(
		const std::shared_ptr<Texture2D>& outPut,
		const std::shared_ptr<Texture2D>& colorBuffer
	);

	bool IsValid() const;

private:
	void EnsureTextures(uint32_t width, uint32_t height);

	ComputePipeline _edgeDetectionShader;
	ComputePipeline _blendingWeightShader;
	ComputePipeline _neighborhoodBlendingShader;

	// 官方 AreaTex.h / SearchTex.h 内嵌字节上传的静态 LUT，首次 Draw 时创建并上传
	std::shared_ptr<Texture2D> _areaTex;	// 160x560 RG8
	std::shared_ptr<Texture2D> _searchTex;	// 64x16 R8

	// 单份中间结果，按输出尺寸重建；同一命令缓冲内顺序执行，帧内不会有第二份在途
	std::shared_ptr<Texture2D> _edgesTex;	// RGBA8（只用 RG）
	std::shared_ptr<Texture2D> _blendTex;	// RGBA8
};
