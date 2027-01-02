#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "EffectFrameData.h"

// Preserve the emitter asset vocabulary and enum values.
using ParticleBlendMode = EffectBlendMode;
using ParticleFacing = EffectFacing;
using ParticleMask = EffectMask;

enum class ParticleMeshType
{
	Cube = 0,
	Sphere = 1,
	Custom = 2,
};
