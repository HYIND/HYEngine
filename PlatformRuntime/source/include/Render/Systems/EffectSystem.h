#pragma once

#include "EngineExport.h"
#include "ECSCore/System.h"
#include "ECSCore/Types.h"
#include "Render/Components/ParticleEmitter.h"
#include <memory>
#include <unordered_map>
#include <vector>

// Gameplay can publish an immutable snapshot on an entity, or clear it to stop drawing.
struct EffectFrameSource : public IComponent
{
	std::shared_ptr<const EffectFrameData> frame;
};
HY_DECLARE_ECS_TYPE(EffectFrameSource, "hy.engine.component.EffectFrameSource");

class HY_ENGINE_API EffectSystem :public System
{
public:
	EffectSystem();
	virtual void update(float deltaTime) override;

	// ===== 供渲染器使用 =====
	// 最近一次 update 结束时生成的只读渲染数据（没有可渲染的粒子时为 nullptr）。
	// 数据生成后不再修改，渲染侧可以跨线程、跨帧持有
	std::shared_ptr<const EffectFrameData> GetFrameData() const;
	std::size_t GetParticleCount() const;
	// Query after update. Pending delays and looping emitters keep playback alive.
	bool IsFinished(EntityID id) const;
	std::vector<std::shared_ptr<const EffectFrameData>> CollectFrames(glm::vec3 eye) const;

	// ===== 供第一人称跟随特效使用 =====
	// 把某个发射器当前存活的所有粒子按给定世界空间刚体变换搬运（位置 + 速度朝向），返回是否有粒子被搬运。
	// 用于发射器在逻辑 update 之后（postUpdate，相机/武器位姿已更新）才重新定位的场景：
	// 粒子模拟在 update 阶段用的是上一帧相机，调用方在 postUpdate 搬完之后还要 RebuildFrameData()，
	// 本帧渲染才会用搬正后的快照。
	bool TransformEmitterParticles(EntityID emitterId, const glm::mat4& delta);
	// 按当前粒子数据重新生成 _frameData 快照（正常每帧 update 末尾生成一次；postUpdate 改过粒子后补调）
	void RebuildFrameData();

private:
	// 一个发射器发出的粒子，按发射顺序存放；压缩时保持相对顺序，所以渲染参数相同的粒子是连续的
	struct EmitterParticles
	{
		std::vector<ParticleState> particles;
		EmitterState state;
		std::vector<EffectModule> modules;
		std::vector<EffectRenderer> renderers;
		float elapsed = 0;
		bool single = false;
		bool emitting = false;
		bool visible = true;	// 跟随 EffectComponent::visible
	};
	struct Playback
	{
		uint64_t revision = 0;
		bool seen = false;
		std::vector<EmitterParticles> emitters;
	};

	void UpdateParticle(float deltaTime);
	void EmitParticle(float deltaTime);
	// 按发射速率 / 突发计算本帧要发射的数量，按 budget（这个发射器剩余的上限）截断；
	// 截掉的部分直接丢弃，不留到下一帧补发
	static std::size_t ComputeEmitCount(const EmitterParams& params, EmitterState& state, float deltaSecond, std::size_t budget);
	static void InitParticle(ParticleState& particle, const Transform& transform, const glm::mat4& emitterMatrix, const EmitterParams& params);
	void BuildFrameData();

private:
	std::unordered_map<EntityID, Playback> _emitters;
	std::size_t _particleCount = 0;

	std::shared_ptr<const EffectFrameData> _frameData;
};

HY_DECLARE_ECS_TYPE(EffectSystem, "hy.engine.system.Effect");
