#pragma once

#include <cstdint>
#include <memory>
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/GlobalConfig.h"

// Renderer-level arbitration for indirect-light modes. Raw option flags remain
// untouched; every pass derives its execution decision from these modes.
enum class EffectiveGIMode : uint8_t
{
	Off,
	SSGI,
	DDGI,
	RTGI,
};

enum class EffectiveReflectionMode : uint8_t
{
	Off,
	SSR,
	RTR,
};

struct IndirectLightingPolicy
{
	EffectiveGIMode effectiveGIMode = EffectiveGIMode::Off;
	EffectiveReflectionMode effectiveReflectionMode = EffectiveReflectionMode::Off;

	bool diffuseIndirectOn = false;
	bool reflectOn = false;
	bool lightingIBLDiffuse = true;
	bool lightingIBLSpecular = true;

	bool RunsRTGI() const { return effectiveGIMode == EffectiveGIMode::RTGI; }
	bool RunsDDGI() const { return effectiveGIMode == EffectiveGIMode::DDGI; }
	bool RunsSSGI() const { return effectiveGIMode == EffectiveGIMode::SSGI; }
	bool RunsRTR() const { return effectiveReflectionMode == EffectiveReflectionMode::RTR; }
	bool RunsSSR() const { return effectiveReflectionMode == EffectiveReflectionMode::SSR; }
};

inline IndirectLightingPolicy GetIndirectLightingPolicy(const RenderState& state)
{
	const auto& flags = state.option.flags;
	IndirectLightingPolicy policy;

	// This renderer provides a software ray-tracing implementation when RTCore
	// is unavailable. DDGI is available when it has at least one configured
	// source volume (manual or cascade); otherwise arbitration falls through.
	const bool ddgiAvailable = state.option.ddgiParams.cascadeEnable || !state.ddgi.volumes.empty();
	if (flags.rayTraceGIOn)
		policy.effectiveGIMode = EffectiveGIMode::RTGI;
	else if (flags.ddgiOn && ddgiAvailable)
		policy.effectiveGIMode = EffectiveGIMode::DDGI;
	else if (flags.ssgiOn)
		policy.effectiveGIMode = EffectiveGIMode::SSGI;

	if (flags.rayTraceReflectOn)
		policy.effectiveReflectionMode = EffectiveReflectionMode::RTR;
	else if (flags.ssrOn)
		policy.effectiveReflectionMode = EffectiveReflectionMode::SSR;

	policy.diffuseIndirectOn = policy.effectiveGIMode != EffectiveGIMode::Off;
	policy.reflectOn = policy.effectiveReflectionMode != EffectiveReflectionMode::Off;
	policy.lightingIBLDiffuse = !policy.diffuseIndirectOn;
	policy.lightingIBLSpecular = !policy.reflectOn;
	return policy;
}

// IBL resources are produced by IBLPreCalculatePass. Consumers share these
// resources so the sky fallback remains consistent across indirect-light paths.
struct IBLResources
{
	std::shared_ptr<TextureCube> diffuse;
	std::shared_ptr<TextureCube> prefilter;
	std::shared_ptr<Texture2D> brdfLUT;
	std::shared_ptr<TextureCube> skyCube;

	bool IBLReady() const
	{
		return diffuse && !diffuse->IsEmpty()
			&& prefilter && !prefilter->IsEmpty()
			&& brdfLUT && !brdfLUT->IsEmpty();
	}
};

inline IBLResources SelectIBLResources(const RenderState& state)
{
	const auto& p = state.iblParams;
	IBLResources res;
	res.diffuse = p.diffuse;
	res.prefilter = p.prefilter;
	res.brdfLUT = p.brdfLUT;
	res.skyCube = p.finalSkyCube;
	return res;
}
