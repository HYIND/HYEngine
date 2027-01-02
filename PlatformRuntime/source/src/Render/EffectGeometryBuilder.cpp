#include "Render/EffectGeometryBuilder.h"
#include <array>

namespace Effects
{
namespace
{
	constexpr float tau = 6.28318530718f;
	constexpr float eps = 1.e-5f;
	bool Valid(glm::vec3 p) { return std::isfinite(glm::dot(p, p)); }

	glm::vec3 Perpendicular(glm::vec3 unit)
	{
		const glm::vec3 ref = std::abs(unit.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
		return glm::normalize(glm::cross(unit, ref));
	}

	// A central ridge and two transparent edges give untextured paths a soft profile.
	struct StripMesh
	{
		glm::vec3 origin;
		std::vector<EffectVertex> vertices;
		std::vector<uint32_t> indices;

		void Row(glm::vec3 p, glm::vec3 halfWidth, glm::vec4 tint, float u, bool first)
		{
			const auto i = static_cast<uint32_t>(vertices.size());
			auto edge = tint;
			edge.a = 0;
			vertices.push_back({ p - origin - halfWidth, { u, 0 }, edge });
			vertices.push_back({ p - origin, { u, 0.5f }, tint });
			vertices.push_back({ p - origin + halfWidth, { u, 1 }, edge });
			if (!first)
				for (auto j : { i, i + 1 })
					indices.insert(indices.end(), { j - 3, j - 2, j, j, j - 2, j + 1 });
		}

		bool Submit(EffectFrameData& frame, const Style& style) const
		{
			if (indices.empty())
				return false;
			EffectDrawState draw;
			draw.geometry = EffectGeometry::DynamicMesh;
			draw.dynamicMesh = frame.geometry.AddMesh(vertices, indices);
			draw.material = style.material;
			draw.blendMode = style.blend;
			EffectInstance instance;
			instance.position = origin;
			instance.opacity = style.color.a;
			instance.SetMaterial(style.params, style.seconds, style.normalizedAge, glm::vec3(style.color));
			frame.Submit(draw, instance);
			return true;
		}
	};

	bool AddPath(StripMesh& mesh, glm::vec3 eye, std::span<const Point> input, const Style& style)
	{
		if (!(style.width > 0) || !std::isfinite(style.width) || !Valid(eye))
			return false;
		std::vector<Point> points;
		points.reserve(input.size());
		float length = 0;
		for (const auto& p : input)
		{
			if (!Valid(p.position) || !std::isfinite(p.widthScale))
				return false;
			if (!points.empty())
			{
				const float d = glm::distance(points.back().position, p.position);
				if (d < eps)
					continue;
				length += d;
			}
			points.push_back(p);
		}
		if (points.size() < 2 || !std::isfinite(length))
			return false;

		// Follow the camera without flipping the strip when the sight line crosses a tangent.
		float distance = 0;
		glm::vec3 previous(0);
		for (size_t i = 0; i < points.size(); ++i)
		{
			const Point& p = points[i];
			glm::vec3 side = previous;
			if (i + 1 < points.size())
			{
				const auto tangent = glm::normalize(points[i + 1].position - p.position);
				side = glm::cross(tangent, eye - p.position);
				if (glm::length(side) < eps)
					side = previous - tangent * glm::dot(previous, tangent);
				side = glm::length(side) < eps ? Perpendicular(tangent) : glm::normalize(side);
				if (glm::dot(previous, side) < 0)
					side = -side;
			}
			const auto miter = glm::normalize(previous + side);
			const float half = 0.5f * style.width * glm::max(p.widthScale, 0.0f);
			const auto offset = miter * (half / glm::max(0.5f, glm::dot(miter, side)));
			if (i)
				distance += glm::distance(p.position, points[i - 1].position);
			mesh.Row(p.position, offset, p.tint, style.uvPerMeter > 0 ? distance * style.uvPerMeter : distance / length, i == 0);
			previous = side;
		}
		return true;
	}

	float Noise(uint32_t x)
	{
		x ^= x >> 16;
		x *= 0x7feb352du;
		x ^= x >> 15;
		x *= 0x846ca68bu;
		x ^= x >> 16;
		return float(x >> 8) / 8388608.0f - 1.0f;
	}
}

bool Ribbon(EffectFrameData& frame, glm::vec3 eye, std::span<const Point> points, const Style& style)
{
	if (points.size() < 2)
		return false;
	StripMesh mesh{ points.front().position };
	return AddPath(mesh, eye, points, style) && mesh.Submit(frame, style);
}

bool Beam(EffectFrameData& frame, glm::vec3 eye, glm::vec3 start, glm::vec3 end, const Style& style)
{
	const Point path[] = { { start }, { end } };
	return Ribbon(frame, eye, path, style);
}

bool Coil(EffectFrameData& frame, glm::vec3 eye, glm::vec3 start, glm::vec3 end, const Style& style, const Helix& h)
{
	if (!Valid(end - start) || glm::distance(start, end) < eps)
		return false;
	const auto axis = glm::normalize(end - start);
	const auto a = Perpendicular(axis), b = glm::cross(axis, a);
	const int count = std::clamp(h.segments, 3, 4096);
	std::vector<Point> path(count + 1);
	for (int i = 0; i <= count; ++i)
	{
		const float t = float(i) / count;
		const float angle = tau * h.turns * t + h.phase;
		path[i].position = glm::mix(start, end, t) + h.radius * (a * std::cos(angle) + b * std::sin(angle));
	}
	return Ribbon(frame, eye, path, style);
}

bool Bolt(EffectFrameData& frame, glm::vec3 eye, glm::vec3 start, glm::vec3 end, const Style& style, const Lightning& bolt)
{
	if (!Valid(end - start) || glm::distance(start, end) < eps)
		return false;
	const auto axis = glm::normalize(end - start);
	const auto a = Perpendicular(axis), b = glm::cross(axis, a);
	const int count = std::clamp(bolt.segments, 2, 1024);
	const float tick = std::fmod(glm::max(style.seconds * bolt.frequency, 0.0f), 65536.0f);
	if (!std::isfinite(tick))
		return false;
	const uint32_t seed = bolt.seed + uint32_t(tick) * 104729u;
	auto jitter = [&](uint32_t key) {
		return glm::mix(Noise(seed + key), Noise(seed + key + 104729u), glm::fract(tick));
	};
	std::vector<Point> path(count + 1);
	path.front().position = start;
	path.back().position = end;
	for (int i = 1; i < count; ++i)
	{
		const float t = float(i) / count;
		path[i].position = glm::mix(start, end, t) + (a * jitter(2*i) + b * jitter(2*i+1))
			* (bolt.amplitude * std::sin(0.5f * tau * t));
	}
	StripMesh mesh{ start };
	if (!AddPath(mesh, eye, path, style))
		return false;
	const int branches = std::clamp(bolt.branches, 0, glm::min(count - 1, 32));
	for (int i = 0; i < branches; ++i)
	{
		const auto root = path[(i + 1) * count / (branches + 1)].position;
		const float angle = tau * Noise(bolt.seed + i);
		const auto tip = root + (end - start) * 0.12f + (a * std::cos(angle) + b * std::sin(angle)) * (bolt.amplitude * 2.5f);
		std::array<Point, 7> fork;
		for (int j = 0; j <= 6; ++j)
		{
			const float t = j / 6.0f;
			fork[j].position = glm::mix(root, tip, t) + b * (jitter(3000 + i*7 + j) * bolt.amplitude * t * (1 - t));
			fork[j].widthScale = 0.55f * (1 - t);
			fork[j].tint.a = 1 - t;
		}
		AddPath(mesh, eye, fork, style);
	}
	return mesh.Submit(frame, style);
}

bool Ring(EffectFrameData& frame, glm::vec3 center, glm::vec3 normal, float radius, const Style& style, int segments)
{
	if (!Valid(center) || !Valid(normal) || glm::length(normal) < eps || !std::isfinite(radius)
		|| !(radius > 0) || !(style.width > 0) || !std::isfinite(style.width))
		return false;
	StripMesh mesh{ center };
	normal = glm::normalize(normal);
	const auto a = Perpendicular(normal), b = glm::cross(normal, a);
	const int count = std::clamp(segments, 3, 4096);
	for (int i = 0; i <= count; ++i)
	{
		const float t = float(i) / count;
		const float angle = i == count ? 0.0f : tau * t;
		const auto radial = a * std::cos(angle) + b * std::sin(angle);
		mesh.Row(center + radius * radial, glm::min(radius, style.width * 0.5f) * radial, glm::vec4(1),
			style.uvPerMeter > 0 ? t * tau * radius * style.uvPerMeter : t, i == 0);
	}
	return mesh.Submit(frame, style);
}

void Trail::Reset()
{
	_samples.clear();
	_remainder = 0;
	_time = 0;
	_liveTip = false;
}

void Trail::Advance(float dt, const glm::vec3* position)
{
	if (!std::isfinite(dt) || dt < 0 || !(lifetime > 0) || (position && !Valid(*position)))
	{
		Reset();
		return;
	}
	_time += dt;
	while (!_samples.empty() && _time - _samples.front().time >= lifetime)
		_samples.pop_front();
	if (!position)
	{
		_liveTip = false;
		_remainder = 0;
		return;
	}
	const auto limit = std::clamp(maxPoints, 2u, 65536u);
	if (!_samples.empty())
	{
		const Sample last = _samples.back();
		const float d = glm::distance(last.position, *position);
		if (!std::isfinite(d) || (teleportDistance > 0 && d > teleportDistance))
			_samples.clear();
		else if (d < eps)
		{
			_samples.back().time = _time;
			return;
		}
		else
		{
			// Keep a temporary head between fixed-distance samples, even at low frame rates.
			if (_liveTip)
				_samples.pop_back();
			const float step = glm::max(spacing, eps);
			const float total = d + _remainder;
			_remainder = std::fmod(total, step);
			const auto n = static_cast<uint32_t>(glm::min(std::floor(total / step), float(limit)));
			for (uint32_t i = n; i > 0; --i)
			{
				const float t = glm::clamp((d - _remainder - (i - 1) * step) / d, 0.0f, 1.0f);
				_samples.push_back({ glm::mix(last.position, *position, t), last.time + (_time - last.time) * t });
			}
			_liveTip = _remainder > eps || n == 0;
			if (_liveTip)
				_samples.push_back({ *position, _time });
			while (_samples.size() > limit)
				_samples.pop_front();
			return;
		}
	}
	_samples.push_back({ *position, _time });
	_remainder = 0;
	_liveTip = false;
}

bool Trail::Draw(EffectFrameData& frame, glm::vec3 eye, const Style& style) const
{
	if (_samples.size() < 2 || !(lifetime > 0))
		return false;
	std::vector<Point> points;
	points.reserve(_samples.size());
	for (const auto& sample : _samples)
	{
		const float fade = glm::clamp(1.0f - float(_time - sample.time) / lifetime, 0.0f, 1.0f);
		points.push_back({ sample.position, fade, { 1, 1, 1, fade } });
	}
	return Ribbon(frame, eye, points, style);
}
}
