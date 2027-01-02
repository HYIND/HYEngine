#include "Render/Systems/EffectSystem.h"
#include "CommonComponent.h"
#include "Render/Components/LaserBeamEmitter.h"
#include "Render/EffectGeometryBuilder.h"
#include "ECSCore/World.h"
#include "Helper/Tools.h"
#include <algorithm>
#include <execution>
#include <iterator>
#include <stdexcept>

namespace
{
	// 粒子数超过这个值才并行（小发射器串行更快，省掉线程调度）
	constexpr std::size_t kParallelThreshold = 200;

	template<typename It, typename F>
	void ForEachMaybeParallel(It first, It last, F&& f)
	{
		if (static_cast<std::size_t>(std::distance(first, last)) >= kParallelThreshold)
			std::for_each(std::execution::par_unseq, first, last, f);
		else
			std::for_each(first, last, f);
	}

	inline void AdvanceParticle(ParticleState& particle, float deltaTime, float deltaSecond, const std::vector<EffectModule>& modules)
	{
		// 取裸指针调用：不拷 shared_ptr，省掉每个粒子每帧 6 次原子引用计数
		glm::vec3 localAccl(0.f);
		glm::vec3 worldAccl(0.f);
		if (auto* updater = particle.opacityUpdater.get()) particle.opacity = updater->update(particle, deltaTime);
		if (auto* updater = particle.baseColorUpdater.get()) particle.baseColor = updater->update(particle, deltaTime);
		if (auto* updater = particle.scaleUpdater.get()) particle.scale = updater->update(particle, deltaTime);
		if (auto* updater = particle.rotationUpdater.get()) particle.rotation = updater->update(particle, deltaTime);
		if (auto* updater = particle.localAccelerationUpdater.get()) localAccl = updater->update(particle, deltaTime);
		if (auto* updater = particle.worldAccelerationUpdater.get()) worldAccl = updater->update(particle, deltaTime);

		glm::vec3 accl = worldAccl;
		if (localAccl != glm::vec3(0.f))
			accl += particle.rotation * localAccl;

		particle.velocity += accl * deltaSecond;
		for (const auto& module : modules)
		{
			if (!module.enabled) continue;
			switch (module.kind)
			{
			case EffectModuleKind::Acceleration: particle.velocity += module.vector * deltaSecond; break;
			case EffectModuleKind::Drag: particle.velocity *= std::exp(-std::max(0.f, module.amount) * deltaSecond); break;
			case EffectModuleKind::Spin: particle.rotation = glm::normalize(particle.rotation * glm::quat(module.vector * deltaSecond)); break;
			case EffectModuleKind::Scale: particle.scale *= std::exp(module.amount * deltaSecond); break;
			case EffectModuleKind::Fade: particle.opacity = glm::clamp(particle.opacity - module.amount * deltaSecond, 0.f, 1.f); break;
			}
		}
		particle.position += particle.velocity * deltaSecond;
	}
}

EffectSystem::EffectSystem()
{}

void EffectSystem::update(float deltaTime)
{
	UpdateParticle(deltaTime);
	EmitParticle(deltaTime);
	BuildFrameData();

	// 逻辑性能面板的规模数据（耗时由 SystemManager 统一记）
	if (auto* profile = m_world->GetCurrentLogicProfile())
	{
		profile->SetCounter("存活粒子", static_cast<int64_t>(_particleCount));
		profile->SetCounter("特效实例", static_cast<int64_t>(_emitters.size()));
	}
}

void EffectSystem::UpdateParticle(float deltaTime)
{
	const float deltaSecond = deltaTime / 1000.f;

	for (auto& [id, playback] : _emitters)
		for (auto& emitter : playback.emitters)
		{
			auto& particles = emitter.particles;
			if (emitter.single) { particles.clear(); continue; }
			ForEachMaybeParallel(particles.begin(), particles.end(),
				[deltaTime, deltaSecond, &emitter](ParticleState& particle)
				{
					particle.lifeTime -= deltaSecond;
					if (particle.lifeTime <= 0.f)
						return;

					AdvanceParticle(particle, deltaTime, deltaSecond, emitter.modules);
				});

			// 就地压缩：erase_if 保持存活粒子的相对顺序（批次按顺序切分，顺序不能乱）
			std::erase_if(particles, [](const ParticleState& particle) { return particle.lifeTime <= 0.f; });
		}
}

void EffectSystem::EmitParticle(float deltaTime)
{
	const float deltaSecond = deltaTime / 1000.f;

	for (auto& [id, emitter] : _emitters)
	{
		emitter.seen = false;
		for (auto& runtime : emitter.emitters) runtime.emitting = false;
	}

	for (auto [entity, effect, transform] : m_world->getViewWith<EffectComponent, Transform>())
	{
		auto& playback = _emitters[entity.getId()];
		playback.seen = true;
		const auto& definitions = effect.effect.emitters;
		if (playback.revision != effect.revision || playback.emitters.size() != definitions.size())
		{
			playback.revision = effect.revision;
			playback.emitters.clear();
			playback.emitters.resize(definitions.size());
			for (size_t i = 0; i < definitions.size(); ++i)
			{
				auto& runtime = playback.emitters[i];
				runtime.modules = definitions[i].modules;
				runtime.renderers = definitions[i].renderers;
				runtime.single = definitions[i].single;
			}
		}

		glm::vec3 position, scale;
		glm::quat rotation;
		if (!m_world->GetWorldTransformNow(entity, position, rotation, scale)) continue;
		const auto matrix = m_world->GetWorldMatrixNow(entity);
		for (size_t i = 0; i < definitions.size(); ++i)
		{
			const auto& def = definitions[i];
			auto& runtime = playback.emitters[i];
			runtime.visible = effect.visible && def.enabled;
			if (!effect.enable || !def.enabled) continue;
			const auto& params = def.particles;
			const bool repeats = def.loop && def.duration > 0;
			const bool continuous = params.emitRate > 0;
			auto canEmit = [&] {
				return def.single || (params.IsVaild() && (continuous || (params.burstAmount > 0 &&
					(repeats || params.burstCount == 0 || runtime.state.burstCountAccumulator < params.burstCount))));
				};
			if (!canEmit()) continue;
			float before = runtime.elapsed - def.delay;
			if (!repeats && def.duration > 0 && before >= def.duration) continue;
			runtime.emitting = true;
			runtime.elapsed += deltaSecond;
			float age = runtime.elapsed - def.delay;
			if (age < 0) continue;
			before = std::max(before, 0.f);
			const bool wrapped = repeats && age >= def.duration;
			const float cycles = wrapped ? std::floor(age / def.duration) : 0.f;
			if (wrapped)
			{
				age = std::fmod(age, def.duration);
				runtime.elapsed = def.delay + age;
			}
			runtime.emitting = repeats || def.duration <= 0 || age < def.duration;
			auto& particles = runtime.particles;
			const auto local = glm::translate(matrix, def.offset);
			const glm::vec3 origin(local[3]);
			if (def.single)
			{
				if (def.duration > 0 && age >= def.duration) continue;
				auto& source = particles.emplace_back();
				source.position = origin;
				source.rotation = rotation;
				source.scale = scale;
				source.maxLifeTime = def.duration;
				source.lifeTime = def.duration - age;
				AdvanceParticle(source, age * 1000.f, age, runtime.modules);
				continue;
			}
			const size_t limit = std::max(params.maxParticles, 0);
			const size_t start = particles.size();
			size_t count = 0;
			auto emit = [&](float dt) {
				if (dt > 0) count += ComputeEmitCount(params, runtime.state, dt,
					start + count < limit ? limit - start - count : 0);
				};
			if (wrapped)
			{
				emit(def.duration - before);
				// A long frame can span whole cycles. Bound catch-up work even for very short periods.
				const int skipped = static_cast<int>(std::min(64.f, cycles - 1.f));
				for (int cycle = 0; cycle < skipped && start + count < limit; ++cycle)
				{
					runtime.state = {};
					emit(def.duration);
				}
				runtime.state = {};
				emit(age);
			}
			else emit((def.duration > 0 ? std::min(age, def.duration) : age) - before);
			runtime.emitting &= canEmit();
			if (!count) continue;
			const Transform world(origin, rotation, scale);
			particles.resize(start + count);
			ForEachMaybeParallel(particles.begin() + start, particles.end(), [&](ParticleState& particle)
				{
					InitParticle(particle, world, local, params);
				});
		}
	}

	std::erase_if(_emitters, [](const auto& entry) {
		return !entry.second.seen && std::all_of(entry.second.emitters.begin(), entry.second.emitters.end(),
			[](const auto& emitter) { return emitter.particles.empty(); });
		});
	_particleCount = 0;
	for (const auto& [id, playback] : _emitters)
		for (const auto& emitter : playback.emitters)
			if (!emitter.single) _particleCount += emitter.particles.size();
}

std::size_t EffectSystem::ComputeEmitCount(const EmitterParams& params, EmitterState& state, float deltaSecond, std::size_t budget)
{
	if (!params.IsVaild())
		return 0;

	std::size_t count = 0;
	auto request = [&](int amount)
		{
			if (amount <= 0 || budget == 0)
				return;
			const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(amount), budget);
			budget -= n;
			count += n;
		};

	state.timeAccumulator += deltaSecond;
	if (state.timeAccumulator < params.warmupTime)
		return 0;

	if (params.burstAmount > 0 && (params.burstCount == 0 || state.burstCountAccumulator < params.burstCount))
	{
		state.burstTimeAccumulator += deltaSecond;
		const float interval = std::max(0.f, params.burstInterval);
		if (state.burstTimeAccumulator >= interval)
		{
			int bursts = interval > 0 ? static_cast<int>(std::min(1000000.f, std::floor(state.burstTimeAccumulator / interval))) : 1;
			if (params.burstCount > 0)
			{
				bursts = std::min(bursts, params.burstCount - state.burstCountAccumulator);
				state.burstCountAccumulator += bursts;
			}
			request(static_cast<int>(std::min<int64_t>(INT_MAX, int64_t(bursts) * params.burstAmount)));
			state.burstTimeAccumulator = interval > 0 ? std::fmod(state.burstTimeAccumulator, interval) : 0.f;
		}
	}

	float rateScale = 1.0f;
	if (params.emitRateJitter > 0.0f)
	{
		const float jitter = std::clamp(params.emitRateJitter, 0.0f, 1.0f);
		rateScale = std::max(0.0f, 1.0f + Tool::RandomLinear(-jitter, jitter));
	}

	state.emitAmountAccumulator += params.emitRate * rateScale * deltaSecond;
	const uint32_t emitCount = static_cast<uint32_t>(state.emitAmountAccumulator);
	if (emitCount > 0)
	{
		request(static_cast<int>(emitCount));
		state.emitAmountAccumulator -= static_cast<float>(emitCount);
	}

	return count;
}

void EffectSystem::InitParticle(ParticleState& particle, const Transform& transform, const glm::mat4& emitterMatrix, const EmitterParams& params)
{
	glm::vec3 particleInitPosition = params.posGenerator->generate();
	glm::vec3 particleInitDirection = params.dirGenerator->generate(particleInitPosition, transform);
	glm::quat particleInitQuat = params.rotGenerator->generate(particleInitPosition, particleInitDirection, transform);

	particle.rotation = particleInitQuat;
	particle.scale = params.scaleGenerator->generate();
	particle.velocity = particleInitDirection * params.speedGenerator->generate();
	particle.lifeTime = params.lifeTimeGenerator->generate();
	particle.maxLifeTime = particle.lifeTime;
	// 位置偏移生成器会读速度（RadialPositionOffsetGenerator），所以放在速度之后
	particle.position = emitterMatrix * glm::vec4(particleInitPosition + (params.posOffsetGenerator ? params.posOffsetGenerator->generate(particle) : glm::vec3(0)), 1.0f);

	if (params.opacityUpdater) particle.opacityUpdater = params.opacityUpdater->Clone();
	if (params.baseColorUpdater) particle.baseColorUpdater = params.baseColorUpdater->Clone();
	if (params.scaleUpdater) particle.scaleUpdater = params.scaleUpdater->Clone();
	if (params.rotationUpdater) particle.rotationUpdater = params.rotationUpdater->Clone();
	if (params.localAccelerationUpdater) particle.localAccelerationUpdater = params.localAccelerationUpdater->Clone();
	if (params.worldAccelerationUpdater) particle.worldAccelerationUpdater = params.worldAccelerationUpdater->Clone();

	particle.baseColor = params.colorGenerator->generate();
	particle.opacity = std::clamp(params.opacityGenerator->generate(), 0.f, 1.f);
	// Init 会读初始颜色 / 不透明度 / 缩放，必须在它们都设好之后
	particle.InitUpdater();
}

void EffectSystem::BuildFrameData()
{
	struct BuildJob
	{
		const EmitterParticles* emitter = nullptr;
		const EffectRenderer* output = nullptr;
		uint32_t offset = 0;
		std::vector<EffectDrawBatch> batches;
	};

	std::vector<BuildJob> jobs;
	jobs.reserve(_emitters.size());
	uint32_t total = 0;
	for (auto& [id, playback] : _emitters)
		for (auto& emitter : playback.emitters)
			for (const auto& output : emitter.renderers)
			{
				if (!output.enabled || output.kind != EffectRendererKind::Instance || !emitter.visible || emitter.particles.empty())
					continue;
				if (emitter.particles.size() > UINT32_MAX - total)
					throw std::length_error("Particle frame exceeds 32-bit instance indexing");
				jobs.push_back(BuildJob{ .emitter = &emitter, .output = &output, .offset = total });
				total += static_cast<uint32_t>(emitter.particles.size());
			}

	if (total == 0)
	{
		_frameData = nullptr;
		return;
	}

	auto frame = std::make_shared<EffectFrameData>();
	frame->instances.resize(total);

	// 每个发射器各写自己那段，互不重叠，可以并行
	std::for_each(std::execution::par, jobs.begin(), jobs.end(),
		[&frame](BuildJob& job)
		{
			const auto& particles = job.emitter->particles;
			auto draw = MakeEffectDrawState(job.output->renderer);
			draw.blendMode = job.output->blendMode;
			for (std::size_t i = 0; i < particles.size(); ++i)
			{
				const ParticleState& particle = particles[i];

				EffectInstance& out = frame->instances[job.offset + i];
				out.position = particle.position;
				out.opacity = particle.opacity;
				out.rotation = particle.rotation;
				out.scale = particle.scale;
				const float elapsed = particle.maxLifeTime - particle.lifeTime;
				const float age = particle.maxLifeTime > 0 ? elapsed / particle.maxLifeTime : 0.0f;
				out.SetMaterial(job.output->effectMaterial, elapsed, age, particle.baseColor * job.output->tint);

				EffectFrameData::Record(job.batches, job.offset + static_cast<uint32_t>(i), draw, out);
			}
		});

	std::size_t batchCount = 0;
	for (auto& job : jobs)
		batchCount += job.batches.size();
	frame->batches.reserve(batchCount);
	for (auto& job : jobs)
		std::move(job.batches.begin(), job.batches.end(), std::back_inserter(frame->batches));

	_frameData = std::move(frame);
}

std::shared_ptr<const EffectFrameData> EffectSystem::GetFrameData() const
{
	return _frameData;
}

std::size_t EffectSystem::GetParticleCount() const
{
	return _particleCount;
}

bool EffectSystem::IsFinished(EntityID id) const
{
	const auto it = _emitters.find(id);
	if (it == _emitters.end()) return true;
	return std::none_of(it->second.emitters.begin(), it->second.emitters.end(),
		[](const auto& emitter) { return emitter.emitting || !emitter.particles.empty(); });
}

bool EffectSystem::TransformEmitterParticles(EntityID emitterId, const glm::mat4& delta)
{
	auto it = _emitters.find(emitterId);
	if (it == _emitters.end())
		return false;

	// 位置用完整刚体变换、速度只跟线性部分（旋转/缩放），和物理里搬运刚体一致
	bool moved = false;
	for (auto& runtime : it->second.emitters)
	{
		auto& particles = runtime.particles;
		moved |= !particles.empty();
		const glm::mat3 deltaLinear(delta);
		ForEachMaybeParallel(particles.begin(), particles.end(),
			[&delta, &deltaLinear](ParticleState& particle)
			{
				particle.position = glm::vec3(delta * glm::vec4(particle.position, 1.0f));
				particle.velocity = deltaLinear * particle.velocity;
			});
	}
	return moved;
}

void EffectSystem::RebuildFrameData()
{
	BuildFrameData();
}

std::vector<std::shared_ptr<const EffectFrameData>> EffectSystem::CollectFrames(glm::vec3 eye) const
{
	std::vector<std::shared_ptr<const EffectFrameData>> frames;
	if (_frameData)
		frames.push_back(_frameData);
	for (auto [entity, source] : m_world->getViewWith<EffectFrameSource>())
		if (source.frame && !source.frame->batches.empty())
			frames.push_back(source.frame);

	// View-dependent geometry uses the same simulation snapshot for every camera.
	std::shared_ptr<EffectFrameData> beams;
	for (const auto& [id, playback] : _emitters)
		for (const auto& runtime : playback.emitters)
			for (const auto& output : runtime.renderers)
			{
				if (!runtime.visible || !output.enabled || output.kind == EffectRendererKind::Instance || runtime.particles.empty()) continue;
				if (!beams) beams = std::make_shared<EffectFrameData>();
				Effects::Style style;
				style.blend = output.blendMode;
				style.material = MakeEffectDrawState(output.renderer).material;
				style.params = output.effectMaterial;
				for (const auto& source : runtime.particles)
				{
					style.seconds = source.maxLifeTime - source.lifeTime;
					style.normalizedAge = source.maxLifeTime > 0 ? style.seconds / source.maxLifeTime : 0;
					style.color = glm::vec4(source.baseColor * output.tint, source.opacity);
					style.width = output.width * std::abs(source.scale.x);
					const auto start = source.position;
					const auto end = start + source.rotation * (source.scale * output.end);
					const float radius = output.radius * std::abs(source.scale.x);
					switch (output.kind)
					{
					case EffectRendererKind::Beam: Effects::Beam(*beams, eye, start, end, style); break;
					case EffectRendererKind::Bolt: Effects::Bolt(*beams, eye, start, end, style,
						{ .segments = output.segments, .amplitude = radius }); break;
					case EffectRendererKind::Coil: Effects::Coil(*beams, eye, start, end, style,
						{ .radius = radius, .turns = output.turns, .segments = output.segments }); break;
					case EffectRendererKind::Ring: Effects::Ring(*beams, start, source.rotation * glm::vec3(0, 1, 0),
						radius, style, output.segments); break;
					default: break;
					}
				}
			}
	for (auto [entity, emitter, transform] : m_world->getViewWith<LaserBeamEmitter, Transform>())
	{
		if (!emitter.visible || !emitter.properties)
			continue;
		if (!beams)
			beams = std::make_shared<EffectFrameData>();
		const auto& laser = *emitter.properties;
		Effects::Style layer;
		if (laser.color_width > 0)
		{
			layer.width = glm::max(0.0f, laser.white_width) + 2.0f * laser.color_width;
			layer.color = glm::vec4(laser.color, 1.0f);
			Effects::Beam(*beams, eye, laser.start, laser.end, layer);
		}
		if (laser.white_width > 0)
		{
			layer.width = laser.white_width;
			layer.color = { 3, 3, 3, 1 };
			Effects::Beam(*beams, eye, laser.start, laser.end, layer);
		}
	}
	if (beams && !beams->batches.empty())
		frames.push_back(std::move(beams));
	return frames;
}
