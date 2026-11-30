#include "Factory/ParticleEmitterFactory.h"
#include "CommonComponent.h"
#include "GamePlayComponents.h"
#include "PlatformRuntimeComponents.h"
#include <algorithm>

Entity ParticleEmitterFactory::CreateFireEmitter(World& world, const glm::vec3& position, const glm::quat& rotation)
{
	auto entity =  LightFactory::CreatePointLight(world, position, 10.f, Tool::ColorTemperatureToRGB(2200));

	auto& trans = entity.getComponent<Transform>();
	trans.position = position;
	trans.rotation = rotation;

	auto& emitter = entity.addComponent<ParticleEmitter>();
	emitter.emitterParams.emitRate = 150;

	emitter.emitterParams.scaleGenerator = std::make_shared<RandomScaleGenerator>(glm::vec3(0.15), glm::vec3(0.4));
	emitter.emitterParams.colorGenerator = std::make_shared<RandomColorGenerator>(glm::vec3(230, 180, 39) / 255.f, glm::vec3(255, 220, 220) / 255.f);
	emitter.emitterParams.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(0.5, 1.2);
	emitter.emitterParams.opacityGenerator = std::make_shared<RandomOpacityGenerator>(0.75, 1.0);

	//emitter.emitterParams.posGenerator = std::make_shared<BallGenerator>(0.08f);
	emitter.emitterParams.posGenerator = std::make_shared<PointGenerator>();
	emitter.emitterParams.dirGenerator = std::make_shared<FixedDirectionConeGenerator>(glm::vec3(0, 1, 0), 15);
	emitter.emitterParams.speedGenerator = std::make_shared<RandomSpeedGenerator>(0.5, 0.8);
	emitter.emitterParams.rotGenerator = std::make_shared<FixedRotationGenerator>(Tool::GetQuatFromRotate(90.f, glm::vec3(1, 0, 0)));

	emitter.emitterParams.opacityUpdater = std::make_shared<LinearOpacityUpdater>(0.25f);
	emitter.emitterParams.scaleUpdater = std::make_shared<LinearScaleUpdater>(glm::vec3(0.04));
	emitter.emitterParams.baseColorUpdater = std::make_shared<FireColorUpdater>();
	emitter.emitterParams.worldAccelerationUpdater = std::make_shared<PerlinTurbulenceUpdater>();

	emitter.emitterParams.burstAmount = 0;
	emitter.emitterParams.burstInterval = 2.f;

	ParticleBillboardRenderer renderer;
	renderer.mask = ParticleMask::SoftDisc;
	emitter.emitterParams.renderer = renderer;

	return entity;
}

Entity ParticleEmitterFactory::CreateVortexEmitter(World& world, const glm::vec3& position, const glm::quat& rotation)
{
	Entity emitterEntity = world.createEntity();

	auto& trans = emitterEntity.addComponent<Transform>();
	trans.position = position;
	trans.rotation = rotation;

	auto& emitter = emitterEntity.addComponent<ParticleEmitter>();
	emitter.emitterParams.emitRate = 200;

	emitter.emitterParams.scaleGenerator = std::make_shared<RandomScaleGenerator>(glm::vec3(1.0), glm::vec3(2.0));
	emitter.emitterParams.colorGenerator = std::make_shared<RandomColorGenerator>(glm::vec3(255, 0, 0) / 255.f, glm::vec3(255, 255, 0) / 255.f);
	emitter.emitterParams.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(12, 20);
	emitter.emitterParams.opacityGenerator = std::make_shared<RandomOpacityGenerator>(0.7, 1.0);

	emitter.emitterParams.posGenerator = std::make_shared<BoxGenerator>(glm::vec3(0.1, 30, 0.1));
	emitter.emitterParams.dirGenerator = std::make_shared<FollowEmitterDirectionConeGenerator>(0.f);
	//emitter.emitterParams.posGenerator = std::make_shared<PointGenerator>();
	//emitter.emitterParams.dirGenerator = std::make_shared<FollowEmitterDirectionConeGenerator>(10.f);
	//emitter.emitterParams.posGenerator = std::make_shared<SphericalGenerator>(3.f);
	//emitter.emitterParams.dirGenerator = std::make_shared<RadialDirectionGenerator>(15.f);
	emitter.emitterParams.speedGenerator = std::make_shared<RandomSpeedGenerator>(70, 110);
	emitter.emitterParams.rotGenerator = std::make_shared<FollowVelocityRotationGenerator>();
	emitter.emitterParams.posOffsetGenerator = std::make_shared<RadialPositionOffsetGenerator>();

	emitter.emitterParams.rotationUpdater = std::make_shared<FollowVelocityRotationUpdater>();
	emitter.emitterParams.localAccelerationUpdater = std::make_shared<FiexedAccelerationUpdater>(glm::vec3(60, 0, 0));
	//emitter.emitterParams.worldAccelerationUpdater = std::make_shared<FiexedAccelerationUpdater>(glm::vec3(0, -1, 0));

	emitter.emitterParams.burstAmount = 0;
	emitter.emitterParams.burstInterval = 2.f;

	ParticleBillboardRenderer renderer;
	renderer.mask = ParticleMask::Disc;
	emitter.emitterParams.renderer = renderer;

	return emitterEntity;
}

Entity ParticleEmitterFactory::CreateTestEmitter(World& world, const glm::vec3& position, const glm::quat& rotation, std::shared_ptr<StaticModel> model)
{
	Entity emitterEntity = world.createEntity();

	auto& trans = emitterEntity.addComponent<Transform>();
	trans.position = position;
	trans.rotation = rotation;

	auto& emitter = emitterEntity.addComponent<ParticleEmitter>();
	emitter.emitterParams.emitRate = 30;

	emitter.emitterParams.scaleGenerator = std::make_shared<RandomScaleGenerator>(glm::vec3(1.0), glm::vec3(2.0));
	//emitter.emitterParams.colorGenerator = std::make_shared<RandomColorGenerator>(glm::vec3(1.5, 0, 0) , glm::vec3(0.8, 0.8, 0));
	emitter.emitterParams.colorGenerator = std::make_shared<RandomColorGenerator>(glm::vec3(1.5, 1.2, 0.8), glm::vec3(0.9, 0.9, 0.9));
	emitter.emitterParams.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(12, 20);
	emitter.emitterParams.opacityGenerator = std::make_shared<RandomOpacityGenerator>(1.0, 1.0);

	emitter.emitterParams.posGenerator = std::make_shared<BoxGenerator>(glm::vec3(0.1, 30, 0.1));
	emitter.emitterParams.dirGenerator = std::make_shared<FollowEmitterDirectionConeGenerator>(0.f);
	emitter.emitterParams.speedGenerator = std::make_shared<RandomSpeedGenerator>(70, 110);
	emitter.emitterParams.rotGenerator = std::make_shared<FollowVelocityRotationGenerator>();
	emitter.emitterParams.posOffsetGenerator = std::make_shared<RadialPositionOffsetGenerator>();

	emitter.emitterParams.rotationUpdater = std::make_shared<FollowVelocityRotationUpdater>();
	emitter.emitterParams.localAccelerationUpdater = std::make_shared<FiexedAccelerationUpdater>(glm::vec3(60, 0, 0));
	emitter.emitterParams.worldAccelerationUpdater = std::make_shared<GravityAccelerationUpdater>();

	emitter.emitterParams.burstAmount = 0;
	emitter.emitterParams.burstInterval = 2.f;

	ParticleMeshRenderer renderer;
	renderer.meshType = ParticleMeshType::Custom;	// 用用户传进来的模型，而不是内置球
	renderer.model = model;
	emitter.emitterParams.renderer = renderer;

	return emitterEntity;
}

namespace
{
// 彩色调色板：取俄罗斯方块七种方块色，每个粒子随机取一色
struct PaletteColorGenerator : IColorGenerator
{
	PaletteColorGenerator()
		: palette({
			glm::vec3(0.00f, 0.85f, 0.95f),	// 青  I
			glm::vec3(1.00f, 0.85f, 0.10f),	// 黄  O
			glm::vec3(0.75f, 0.30f, 0.95f),	// 紫  T
			glm::vec3(0.20f, 0.90f, 0.35f),	// 绿  S
			glm::vec3(0.95f, 0.25f, 0.25f),	// 红  Z
			glm::vec3(0.20f, 0.45f, 1.00f),	// 蓝  J
			glm::vec3(1.00f, 0.55f, 0.15f),	// 橙  L
		})
	{
	}
	glm::vec3 generate() const override
	{
		return palette[static_cast<size_t>(Tool::RandomLinear(0.f, static_cast<float>(palette.size() - 1)) + 0.5f)];
	}
	std::shared_ptr<IColorGenerator> Clone() const override { return std::make_shared<PaletteColorGenerator>(); }
	std::vector<glm::vec3> palette;
};

// 水平向外飞散 + 向上抬升：先抛物线上升一段再落下来，不会笔直往上冲、也不会一出生就坠
struct UpBiasRadialDirectionGenerator : IDirectionGenerator
{
	float spreadAngle;	// 径向散开角度
	float upBias;		// 方向上叠加的垂直分量（相对单位水平速度的比例）
	UpBiasRadialDirectionGenerator(float spreadAngle, float upBias) :spreadAngle(spreadAngle), upBias(upBias) {}
	glm::vec3 generate(const glm::vec3& pos, const Transform& emitterTrans) const override
	{
		glm::vec3 dir = RadialDirectionGenerator(spreadAngle).generate(pos, emitterTrans);
		dir.y += upBias;
		return glm::normalize(dir);
	}
	std::shared_ptr<IDirectionGenerator> Clone() const override { return std::make_shared<UpBiasRadialDirectionGenerator>(spreadAngle, upBias); }
};
}

Entity ParticleEmitterFactory::CreateClearRowEmitter(World& world, const glm::vec3& position, const glm::vec3& color, float width, float scale)
{
	// 纯发射器实体。曾经带短寿命点光做爆闪，观感突兀已移除
	scale = std::max(0.5f, scale);
	width = std::max(1.f, width);
	Entity entity = world.createEntity();

	auto& trans = entity.addComponent<Transform>();
	trans.position = position;

	auto& emitter = entity.addComponent<ParticleEmitter>();
	auto& p = emitter.emitterParams;

	// 纯 burst：不用持续发射，创建后下一帧一次性爆发
	p.emitRate = 0.f;
	p.maxParticles = static_cast<int>(560.f * scale);
	p.burstAmount = static_cast<int>(300.f * scale);
	p.burstCount = 1;
	p.burstInterval = 0.f;
	// burst 判定是 <=（burstCountAccumulator <= burstCount），累计器从 0 起会连发两发；
	// 直接置 1，恰好只爆发一发
	emitter.emitterState.burstCountAccumulator = 1;

	// AlphaBlend：实体色块感（Additive 会互相叠亮成光斑）
	p.blendMode = ParticleBlendMode::Additive;

	p.scaleGenerator = std::make_shared<RandomScaleGenerator>(glm::vec3(0.22f * scale), glm::vec3(0.45f * scale));
	p.colorGenerator = std::make_shared<PaletteColorGenerator>();
	p.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(0.7f, 1.2f);
	p.opacityGenerator = std::make_shared<RandomOpacityGenerator>(0.8f, 0.6f);

	// 沿整行（发射器局部 X 轴）随机出生
	p.posGenerator = std::make_shared<BoxGenerator>(glm::vec3(width * 0.5f, 0.05f, 0.05f));
	// 向外飞散 + 向上抬升：先抛一段弧线再坠，既不是喷泉也不是直接下坠
	p.dirGenerator = std::make_shared<UpBiasRadialDirectionGenerator>(15.f, 0.7f);
	p.speedGenerator = std::make_shared<RandomSpeedGenerator>(4.f * scale, 10.f * scale);
	p.rotGenerator = std::make_shared<FollowVelocityRotationGenerator>();

	p.opacityUpdater = std::make_shared<LinearOpacityUpdater>(0.0f);
	p.scaleUpdater = std::make_shared<LinearScaleUpdater>(glm::vec3(0.04f));
	// 彩色粒子各自保持出生时的颜色，不做颜色衰减（LinearBaseColorUpdater 会把所有粒子拉向同一个目标色）
	p.worldAccelerationUpdater = std::make_shared<FiexedAccelerationUpdater>(glm::vec3(0.f, -5.f, 0.f));	// 较轻重力：滞空久一点再落

	ParticleBillboardRenderer renderer;
	renderer.mask = ParticleMask::Disc;	// 硬边圆，配合 AlphaBlend 的色块感
	p.renderer = renderer;

	// 0.35 秒后删掉发射器实体：粒子早已全部爆发完，已发射粒子照常活到寿命结束
	entity.addComponent<LifeTime>(0.35f);

	return entity;
}

Entity ParticleEmitterFactory::CreateTestEmitter(World& world, const glm::vec3& position, const glm::quat& rotation, std::shared_ptr<Material> material)
{
	Entity emitterEntity = world.createEntity();

	auto& trans = emitterEntity.addComponent<Transform>();
	trans.position = position;
	trans.rotation = rotation;

	auto& emitter = emitterEntity.addComponent<ParticleEmitter>();
	emitter.emitterParams.emitRate = 30;

	emitter.emitterParams.scaleGenerator = std::make_shared<RandomScaleGenerator>(glm::vec3(1.0), glm::vec3(2.0));
	emitter.emitterParams.colorGenerator = std::make_shared<FixedColorGenerator>(glm::vec3(1));
	emitter.emitterParams.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(12, 20);
	emitter.emitterParams.opacityGenerator = std::make_shared<RandomOpacityGenerator>(1.0, 1.0);

	emitter.emitterParams.posGenerator = std::make_shared<BoxGenerator>(glm::vec3(0.1, 30, 0.1));
	emitter.emitterParams.dirGenerator = std::make_shared<FollowEmitterDirectionConeGenerator>(0.f);
	//emitter.emitterParams.posGenerator = std::make_shared<PointGenerator>();
	//emitter.emitterParams.dirGenerator = std::make_shared<FollowEmitterDirectionConeGenerator>(10.f);
	//emitter.emitterParams.posGenerator = std::make_shared<SphericalGenerator>(3.f);
	//emitter.emitterParams.dirGenerator = std::make_shared<RadialDirectionGenerator>(15.f);
	emitter.emitterParams.speedGenerator = std::make_shared<RandomSpeedGenerator>(70, 110);
	emitter.emitterParams.rotGenerator = std::make_shared<FollowVelocityRotationGenerator>();
	emitter.emitterParams.posOffsetGenerator = std::make_shared<RadialPositionOffsetGenerator>();

	emitter.emitterParams.rotationUpdater = std::make_shared<FollowVelocityRotationUpdater>();
	emitter.emitterParams.localAccelerationUpdater = std::make_shared<FiexedAccelerationUpdater>(glm::vec3(60, 0, 0));
	//emitter.emitterParams.worldAccelerationUpdater = std::make_shared<FiexedAccelerationUpdater>(glm::vec3(0, -1, 0));

	emitter.emitterParams.burstAmount = 0;
	emitter.emitterParams.burstInterval = 2.f;

	ParticleBillboardRenderer renderer;
	renderer.mask = ParticleMask::None;
	renderer.material = material;
	emitter.emitterParams.renderer = renderer;

	return emitterEntity;
}