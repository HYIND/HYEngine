#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/EffectFrameData.h"
#include <deque>

// World units, full widths, seconds and radians. Each call appends to the supplied frame.
namespace Effects
{
	struct Style
	{
		glm::vec4 color{ 1.0f };
		float width = 0.1f;
		float uvPerMeter = 0.0f; // zero stretches one texture over the full path
		EffectBlendMode blend = EffectBlendMode::Additive;
		std::shared_ptr<Material> material;
		EffectMaterialParams params;
		float seconds = 0;
		float normalizedAge = 0;
	};

	struct Point
	{
		glm::vec3 position;
		float widthScale = 1.0f;
		glm::vec4 tint{ 1.0f };
	};

	struct Lightning
	{
		uint32_t seed = 1;
		int segments = 32;
		int branches = 3;
		float amplitude = 0.15f;
		float frequency = 12.0f;
	};

	struct Helix
	{
		float radius = 0.2f;
		float turns = 3.0f;
		float phase = 0.0f;
		int segments = 96;
	};

	HY_ENGINE_API bool Ribbon(EffectFrameData&, glm::vec3 eye, std::span<const Point>, const Style&);
	HY_ENGINE_API bool Beam(EffectFrameData&, glm::vec3 eye, glm::vec3 start, glm::vec3 end, const Style&);
	HY_ENGINE_API bool Bolt(EffectFrameData&, glm::vec3 eye, glm::vec3 start, glm::vec3 end, const Style&, const Lightning& = {});
	HY_ENGINE_API bool Coil(EffectFrameData&, glm::vec3 eye, glm::vec3 start, glm::vec3 end, const Style&, const Helix& = {});
	HY_ENGINE_API bool Ring(EffectFrameData&, glm::vec3 center, glm::vec3 normal, float radius, const Style&, int segments = 64);

	// Own one history per moving source. Advance with a null position after emission stops.
	class HY_ENGINE_API Trail
	{
	public:
		float lifetime = 0.6f;
		float spacing = 0.05f;
		float teleportDistance = 10.0f;
		uint32_t maxPoints = 256;
		void Advance(float dt, const glm::vec3* position);
		bool Draw(EffectFrameData&, glm::vec3 eye, const Style&) const;
		void Reset();
	private:
		struct Sample { glm::vec3 position; double time; };
		std::deque<Sample> _samples;
		double _time = 0;
		float _remainder = 0;
		bool _liveTip = false;
	};
}
