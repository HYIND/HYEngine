#include "Render/EffectGeometryBuilder.h"
#include <cassert>
#include <algorithm>

static void CheckGeometry(const EffectFrameData& frame)
{
	assert(frame.batches.size() == 1 && frame.instances.size() == 1);
	auto& g = frame.geometry;
	for (const auto& v : g.Vertices())
		assert(std::isfinite(glm::length(v.position)) && std::isfinite(v.uv.x));
	for (auto index : g.Indices())
		assert(index < g.Vertices().size());
}

int main()
{
	using namespace Effects;
	const glm::vec3 eye(0, 0, 5), a(0), b(3, 0, 0);
	Style style;
	style.width = 0.2f;
	style.params.intensity = 3;
	EffectFrameData frame;
	assert(!Beam(frame, eye, a, a, style));
	assert(Beam(frame, eye, a, b, style));
	CheckGeometry(frame);
	assert(frame.geometry.Indices().size() == 12 && frame.instances[0].color.x == 3);
	assert(frame.geometry.Vertices()[1].position == a && frame.geometry.Vertices()[4].position == b);
	assert(frame.geometry.Vertices()[0].color.a == 0);
	frame = {};
	const Point points[] = { { a }, { a }, { b }, { { 3, 1, 0 } } };
	assert(Ribbon(frame, eye, points, style));
	CheckGeometry(frame);
	assert(frame.geometry.Vertices()[4].uv.x == 0.75f);
	frame = {};
	const Point reversal[] = { { a }, { b }, { a } };
	assert(Ribbon(frame, b, reversal, style));
	CheckGeometry(frame);

	EffectFrameData arc, repeat;
	assert(Bolt(arc, eye, a, b, style));
	assert(Bolt(repeat, eye, a, b, style));
	CheckGeometry(arc);
	assert(arc.geometry.Indices().size() == (32 + 3 * 6) * 12);
	assert(arc.geometry.Vertices()[32 * 3 + 1].position == b);
	for (size_t i = 0; i < arc.geometry.Vertices().size(); ++i)
		assert(arc.geometry.Vertices()[i].position == repeat.geometry.Vertices()[i].position);
	frame = {};
	assert(Coil(frame, eye, a, b, style));
	CheckGeometry(frame);
	frame = {};
	assert(!Ring(frame, a, a, 1, style));
	assert(Ring(frame, a, eye, 1, style));
	CheckGeometry(frame);
	const auto ring = frame.geometry.Vertices();
	assert(ring[1].position == ring[ring.size() - 2].position && ring.back().uv.x == 1);

	Trail trail;
	trail.spacing = 0.25f;
	trail.maxPoints = 6;
	frame = {};
	trail.Advance(0, &a);
	trail.Advance(0.1f, &b);
	assert(trail.Draw(frame, eye, style));
	CheckGeometry(frame);
	assert(frame.geometry.Vertices().size() == 18);
	assert(frame.geometry.Vertices()[1].color.a < 1);
	trail.Advance(0.8f, nullptr);
	assert(!trail.Draw(frame, eye, style));
	trail.teleportDistance = 1.0f;
	trail.Advance(0, &a);
	trail.Advance(0.1f, &b);
	assert(!trail.Draw(frame, eye, style));
}
