#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"

// 全屏后处理抗锯齿：读一张已经完成色调映射 / Gamma 编码的 LDR 图像，输出尺寸相同的抗锯齿结果。
// 放在 GlobalPostProcessPass 之后（SceneRenderGraph 之外的后处理段），2D / UI 叠加之前。
class HY_ENGINE_API FxaaPass
{
public:
	enum class Quality : uint32_t {
		Low = 0,		// Console 式固定 tap，便宜
		High = 1,		// PC Quality 版：8 邻域 + 多步边缘搜索 + 子像素抑制
	};

	// 低档 / 高档各用一份独立着色器（fxaa_low.comp / fxaa_high.comp），Draw 时按模式切换管线
	FxaaPass(const std::string& lowShaderPath, const std::string& highShaderPath);

	// colorBuffer / outPut 必须同尺寸，且格式都是 RGBA8（后处理最终画面）。
	// quality 选择 Low / High 管线；两档各自的阈值与 subpix 参数由实现内置。
	void Draw(
		const std::shared_ptr<Texture2D>& outPut,
		const std::shared_ptr<Texture2D>& colorBuffer,
		Quality quality = Quality::Low
	);

	bool IsValid() const { return IsValid(Quality::Low) || IsValid(Quality::High); }
	bool IsValid(Quality quality) const
	{
		return quality == Quality::High ? _highShader.IsValid() : _lowShader.IsValid();
	}

private:
	ComputePipeline _lowShader;
	ComputePipeline _highShader;
};
