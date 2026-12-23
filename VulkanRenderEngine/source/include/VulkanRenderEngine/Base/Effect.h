#pragma once

#include "EngineExport.h"
#include <memory>

enum class EffectType { Particle = 0, LaserBeam = 1 };
struct HY_ENGINE_API BaseEffectProperties
{
	EffectType effectType;
public:
	BaseEffectProperties() = default;
	virtual std::shared_ptr<BaseEffectProperties> Clone() const = 0;
	virtual ~BaseEffectProperties() = default;
};
