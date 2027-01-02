#pragma once

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

// Evaluated per instance, independent of the shared material and batch key.
// Keep the three vec4s in sync with particle_common.comp.
struct alignas(16) EffectMaterialSample
{
	glm::vec4 uv{ 1, 1, 0, 0 };    // scale.xy, offset.xy
	glm::vec4 atlas{ 1, 1, 0, 0 }; // columns, rows, frame + fraction, next frame
	glm::vec4 noise{ 0 };          // frequency, distortion, scrolling phase, dissolve
};
static_assert(sizeof(EffectMaterialSample) == 48);

struct EffectMaterialParams
{
	glm::vec2 uvScale{ 1.0f };
	glm::vec2 uvOffset{ 0.0f };
	glm::vec2 uvSpeed{ 0.0f };
	float intensity = 1.0f;
	int columns = 1;
	int rows = 1;
	int frameCount = 0; // 0 uses the whole sheet, in row-major order.
	float fps = 0.0f;   // 0 stretches one playback across the lifetime.
	bool loop = false;
	bool interpolate = true;
	float noiseScale = 4.0f;
	float distortion = 0.0f;
	float noiseSpeed = 1.0f;
	float dissolveStart = 0.0f;
	float dissolveEnd = 0.0f;

	EffectMaterialSample Evaluate(float seconds, float normalizedAge) const
	{
		EffectMaterialSample result;
		const float age = std::clamp(normalizedAge, 0.0f, 1.0f);
		seconds = glm::max(seconds, 0.0f);
		result.uv = glm::vec4(uvScale, uvOffset + uvSpeed * seconds);
		const int x = std::clamp(columns, 1, 256);
		const int y = std::clamp(rows, 1, 256);
		if (x * y > 1)
		{
			const int count = frameCount > 0 ? glm::min(frameCount, x * y) : x * y;
			const bool repeat = loop && fps > 0;
			const float elapsed = fps > 0 ? seconds * fps : age * count;
			const float cursor = repeat ? std::fmod(elapsed, float(count)) : glm::min(elapsed, float(count - 1));
			const float frame = std::floor(cursor);
			const float next = frame + 1 < count ? frame + 1 : (repeat ? 0 : frame);
			result.atlas = glm::vec4(float(x), float(y), interpolate ? cursor : frame, next);
		}
		if (distortion != 0 || dissolveStart != 0 || dissolveEnd != 0)
			result.noise = glm::vec4(glm::max(noiseScale, 0.001f), distortion, seconds * noiseSpeed,
				std::clamp(glm::mix(dissolveStart, dissolveEnd, age), 0.0f, 1.0f));
		return result;
	}
};
