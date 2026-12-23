#include "vkstdafx.h"
#include "VulkanRenderEngine/GlobalConfig.h"
#include "VulkanRenderEngine/Base/ModelBase.h"

// GlobalConfig 中的非 constexpr 变量与全局配置表只在 HYEngineCore.dll 里定义一份，
// 头文件用 HY_ENGINE_API extern 声明；exe 和其他 DLL 直接读写同一块内存。
namespace GlobalConfig
{
	uint32_t DDGIProbeCapacity = 65536;
	uint32_t DDGIUpdateBudget = 65536;
	bool RTCoreEnable = false;
	bool RTCoreReorderEnable = false;
	bool VK_DESCRIPTOR_HEAP_Enable = false;
	bool EditorViewportFeatures = false;
	uint32_t Global_WorkSize_X = 8;
	uint32_t Global_WorkSize_Y = 8;
}

std::map<TextureType, TextureConfig> TextureConfigMap =
{
	// ========== 颜色类贴图（必须三线性，开启AF） ==========
	{
		TextureType::Albedo,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eRepeat,
			vk::SamplerAddressMode::eRepeat,
			true,
			true
		}
	},
	{
		TextureType::Emissive,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eRepeat,
			vk::SamplerAddressMode::eRepeat,
			true,
			true
		}
	},
	{
		TextureType::Normal,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eRepeat,
			vk::SamplerAddressMode::eRepeat,
			true,
			false
		}
	},
	{
		TextureType::Roughness,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eRepeat,
			vk::SamplerAddressMode::eRepeat,
			true,
			false
		}
	},
	{
		TextureType::Metallic,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eRepeat,
			vk::SamplerAddressMode::eRepeat,
			true,
			false
		}
	},
	{
		TextureType::MetallicRoughness,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eRepeat,
			vk::SamplerAddressMode::eRepeat,
			true,
			false
		}
	},
	{
		TextureType::AO,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eRepeat,
			vk::SamplerAddressMode::eRepeat,
			false,
			false
		}
	},
	{
		TextureType::Height,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eRepeat,
			vk::SamplerAddressMode::eRepeat,
			false,
			false
		}
	},
	{
		TextureType::Opacity,
		{
			vk::Filter::eLinear,
			vk::Filter::eLinear,
			vk::SamplerAddressMode::eClampToEdge,
			vk::SamplerAddressMode::eClampToEdge,
			false,
			false
		}
	}
};
