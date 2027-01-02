// Run against the built HYEngineCore.dll. No window or Vulkan context is required.
#include "Render/Systems/EffectSystem.h"
#include "Render/Components/LaserBeamEmitter.h"
#include "Render/EffectGeometryBuilder.h"
#include "ECSCore/World.h"
#include <iostream>
#include <fstream>
#include "SceneCodec/EffectCodec.h"
#include "SceneCodec/ComponentCodec.h"

int main(int argc, char** argv)
{
	World world;
	auto& effects = world.registerSystem<EffectSystem>(200);
	const glm::vec3 eye(0, 2, 4);
	if (!effects.CollectFrames(eye).empty())
		return 1;

	auto entity = world.createEntity();
	entity.addComponent<Transform>();
	auto& laser = entity.addComponent<LaserBeamEmitter>(glm::vec3(1, 0, 0));
	laser.properties->start = { -1, 0, 0 };
	laser.properties->end = { 1, 0, 0 };
	auto& source = entity.addComponent<EffectFrameSource>();
	auto frame = std::make_shared<EffectFrameData>();
	if (!Effects::Ring(*frame, glm::vec3(0), { 0, 1, 0 }, 1, Effects::Style{}))
		return 2;
	source.frame = frame;
	auto snapshots = effects.CollectFrames(eye);
	if (snapshots.size() != 2 || snapshots[0] != source.frame || snapshots[1]->instances.size() != 2)
		return 3;

	laser.visible = false;
	source.frame.reset();
	if (!effects.CollectFrames(eye).empty() || snapshots[1]->geometry.Indices().size() != 24)
		return 4;
	auto& component = entity.addComponent<EffectComponent>();
	auto& emitters = component.effect.emitters;
	emitters.resize(2);
	auto& first = emitters[0];
	first.particles.emitRate = 0;
	first.particles.burstAmount = 1;
	first.particles.burstCount = 1;
	first.particles.lifeTimeGenerator = std::make_shared<FixedLifeTimeGenerator>(0.05f);
	first.renderers.emplace_back().renderer = ParticleMeshRenderer{};
	first.modules.push_back({ .kind = EffectModuleKind::Fade, .amount = 2.f });
	auto& second = emitters[1];
	second = first;
	second.delay = .1f;
	second.duration = .2f;
	second.loop = true;
	second.renderers.resize(1);
	second.renderers[0].kind = EffectRendererKind::Ring;

	world.start();
	world.update(10);
	if (effects.GetParticleCount() != 1 || !effects.GetFrameData() || effects.GetFrameData()->instances.size() != 2) return 5;
	world.update(10);
	if (effects.GetParticleCount() != 1 || effects.GetFrameData()->instances[0].opacity >= 1) return 6;
	world.update(60);
	if (effects.GetParticleCount() || effects.IsFinished(entity.getId())) return 7;
	world.update(40);
	if (effects.GetParticleCount() != 1 || effects.CollectFrames(eye).size() != 1) return 8;
	world.update(100);
	if (effects.GetParticleCount() || effects.IsFinished(entity.getId())) return 9;
	world.update(100);
	if (effects.GetParticleCount() != 1) return 10;
	component.Stop();
	world.update(10);
	if (effects.IsFinished(entity.getId())) return 11;
	world.update(80);
	if (!effects.IsFinished(entity.getId())) return 12;
	component.Play();
	world.update(10);
	if (effects.GetParticleCount() != 1) return 13;
	second.enabled = false;
	world.update(80);
	if (!effects.IsFinished(entity.getId())) return 14;
	second.enabled = true;

	auto encoded = NEffectCodec::Encode(component.effect);
	EffectDefinition copy;
	if (!NEffectCodec::Decode(encoded, copy) || NEffectCodec::Encode(copy) != encoded) return 15;
	auto invalid = encoded;
	invalid["emitters"][0]["renderers"][0]["kind"] = 99;
	if (NEffectCodec::Decode(invalid, copy) || NEffectCodec::Encode(copy) != encoded) return 16;
	auto legacy = encoded["emitters"][0]["simulation"];
	legacy["renderer"] = encoded["emitters"][0]["renderers"][1]["renderer"];
	legacy["emitterAsset"] = "legacy-guid";
	bool found = false;
	for (const auto& codec : NComponentCodec::GetComponentCodecs())
	{
		if (codec.type != "engine.particle_emitter") continue;
		found = true;
		if (!codec.decode(entity, legacy) || component.effectAsset != "legacy-guid" || emitters.size() != 1 ||
			!std::holds_alternative<ParticleMeshRenderer>(emitters[0].renderers[0].renderer)) return 17;
		auto scene = codec.encode(entity);
		if (!codec.decode(entity, scene) || codec.encode(entity) != scene) return 18;
	}
	if (!found) return 19;
	emitters[0].single = true;
	emitters[0].duration = .1f;
	emitters[0].renderers[0].kind = EffectRendererKind::Beam;
	component.Play();
	world.update(20);
	if (effects.IsFinished(entity.getId()) || effects.GetParticleCount() || effects.CollectFrames(eye).empty()) return 20;
	world.update(100);
	if (!effects.IsFinished(entity.getId()) || !effects.CollectFrames(eye).empty()) return 21;
	emitters[0].single = false;
	emitters[0].loop = true;
	component.Play();
	world.update(250);
	if (effects.GetParticleCount() != 3) return 22;
	// Optionally exercise the project's on-disk legacy assets without rewriting them.
	for (int i = 1; i < argc; ++i)
	{
		std::ifstream file(argv[i]);
		if (!file || !NEffectCodec::Decode(nlohmann::json::parse(file), copy)) return 23;
		auto migrated = NEffectCodec::Encode(copy);
		if (!NEffectCodec::Decode(migrated, copy) || NEffectCodec::Encode(copy) != migrated) return 24;
	}
	std::cout << "Effect playback, renderer sharing, lifecycle, snapshots and codec migration passed.\n";
}
