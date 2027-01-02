// Standalone CPU test. No Vulkan device or particle emitter is needed.
#include "VulkanRenderEngine/Base/EffectFrameData.h"
#include <cassert>

class Material {};
class StaticModel {};

static void TestEffectMaterial()
{
	EffectMaterialParams params;
	const auto neutral = params.Evaluate(10.0f, 0.7f);
	assert(neutral.uv == glm::vec4(1, 1, 0, 0));
	assert(neutral.atlas == glm::vec4(1, 1, 0, 0));
	assert(neutral.noise == glm::vec4(0));

	params.uvScale = { 2, 3 };
	params.uvOffset = { 1, 0 };
	params.uvSpeed = { -1, 2 };
	params.columns = 4;
	params.rows = 2;
	params.frameCount = 6;
	params.distortion = 0.25f;
	params.noiseSpeed = -0.5f;
	params.dissolveEnd = 1;
	const auto sample = params.Evaluate(0.5f, 0.25f);
	assert(sample.uv == glm::vec4(2, 3, 0.5f, 1));
	assert(sample.atlas == glm::vec4(4, 2, 1.5f, 2));
	assert(sample.noise == glm::vec4(4, 0.25f, -0.25f, 0.25f));
	assert(params.Evaluate(1, 1).atlas.z == 5);
	params.fps = 2;
	assert(params.Evaluate(20, 1).atlas.z == 5);
	params.loop = true;
	assert(params.Evaluate(2.75f, 1).atlas == glm::vec4(4, 2, 5.5f, 0));
	assert(params.Evaluate(3, 1).atlas.z == 0);
	params.interpolate = false;
	assert(params.Evaluate(0.75f, 1).atlas.z == 1);

	EffectFrameData frame;
	EffectInstance item;
	params.intensity = 3;
	item.SetMaterial(params, 0, 0, glm::vec3(2));
	frame.Submit({}, item);
	item.SetMaterial(params, 1, 0.5f, glm::vec3(2));
	frame.Submit({}, item);
	assert(frame.batches.size() == 1 && frame.instances[1].color.x == 6);
	assert(frame.instances[0].effect.atlas.z != frame.instances[1].effect.atlas.z);
}

static void TestDynamicMesh()
{
	const EffectVertex triangle[] = {
		{ { 0, 0, 0 }, { 0, 0 }, { 1, 0, 0, 1 } },
		{ { 3, 4, 0 }, { 1, 0 }, { 0, 1, 0, 1 } },
		{ { 0, 0, 1 }, { 0, 1 }, { 0, 0, 1, 0 } },
	};
	const uint32_t indices[] = { 0, 1, 2 };
	EffectFrameData frame;
	EffectDrawState state;
	state.geometry = EffectGeometry::DynamicMesh;
	try { frame.Submit(state, {}); assert(false); }
	catch (const std::out_of_range&) {}
	const uint32_t bad[] = { 0, 1, 3 };
	try { frame.geometry.AddMesh(triangle, bad); assert(false); }
	catch (const std::out_of_range&) {}
	try { frame.geometry.AddMesh(triangle, std::span(indices).first(2)); assert(false); }
	catch (const std::invalid_argument&) {}
	assert(frame.geometry.Vertices().empty() && frame.geometry.Indices().empty());

	state.dynamicMesh = frame.geometry.AddMesh(triangle, indices);
	EffectInstance instance;
	instance.scale = { 1, 2, -3 };
	frame.Submit(state, instance);
	frame.Submit(state, instance);
	assert(frame.batches.front().instanceCount == 2);
	assert(frame.geometry.Find(0)->radius * frame.batches.front().maxExtent == 15);
	state.dynamicMesh = frame.geometry.AddMesh(triangle, indices);
	frame.Submit(state, instance);
	assert(frame.batches.size() == 2);

	// Two producers both use local mesh 0 and local vertex index 0.
	EffectGeometryStream scene;
	const auto first = scene.Append(frame.geometry);
	const auto second = scene.Append(frame.geometry);
	assert(first == 0 && second == 2);
	const auto* range = scene.Find(second + 1);
	assert(range && range->firstIndex == 9 && range->vertexOffset == 9);
	assert(scene.Indices()[range->firstIndex] == 0);
	assert(scene.Vertices()[range->vertexOffset + 2].color.a == 0);
	assert(scene.Vertices()[range->vertexOffset + 1].uv.x == 1);
	scene.Clear();
	assert(!scene.Find(0) && scene.Indices().empty() && scene.Vertices().empty());
}

int main()
{
	TestEffectMaterial();
	TestDynamicMesh();
	EffectFrameData frame;
	EffectDrawState state;
	EffectInstance item;
	item.position = { -3, 2, 5 };
	item.scale = { -2, 3, 50 };
	frame.Submit(state, item);
	item.position = { 4, -1, 5 };
	frame.Submit(state, item);
	assert(frame.batches.size() == 1);
	const auto& sprites = frame.batches.front();
	assert(sprites.firstInstance == 0 && sprites.instanceCount == 2);
	assert(sprites.centerMin == glm::vec3(-3, -1, 5));
	assert(sprites.centerMax == glm::vec3(4, 2, 5));
	assert(sprites.maxExtent == 3);

	state.geometry = EffectGeometry::Cube;
	frame.Submit(state, item);
	assert(frame.batches.back().maxExtent == 50);
	state.blendMode = EffectBlendMode::AlphaBlend;
	frame.Submit(state, item);
	// Opaque resource identities suffice for batching. No GPU resource is accessed.
	state.material = std::make_shared<Material>();
	frame.Submit(state, item);
	state.material.reset();
	frame.Submit(state, item);
	assert(frame.batches.size() == 5);
	assert(frame.batches.back().firstInstance == 5);
	state.geometry = EffectGeometry::Sphere;
	frame.Submit(state, item);
	state.geometry = EffectGeometry::Model;
	state.model = std::make_shared<StaticModel>();
	frame.Submit(state, item);
	frame.Submit(state, item);
	state.model = std::make_shared<StaticModel>();
	frame.Submit(state, item);
	assert(frame.batches.size() == 8);
	assert(frame.batches[6].instanceCount == 2);
	assert(frame.batches.back().firstInstance == 9);
	for (const auto& batch : frame.batches)
		assert(batch.ValidFor(frame.instances.size()));

	EffectDrawBatch invalid;
	assert(!invalid.ValidFor(6));
	invalid.firstInstance = 4;
	invalid.instanceCount = UINT32_MAX;
	assert(!invalid.ValidFor(6));

	std::vector<EffectDrawBatch> ranges;
	EffectFrameData::Record(ranges, 8, state, item);
	EffectFrameData::Record(ranges, 10, state, item);
	assert(ranges.size() == 2 && ranges.back().firstInstance == 10);
}
