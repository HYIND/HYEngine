#include "stdafx.h"
#include "Systems/FeedbackSystem.h"

#include "ECSCore/World.h"
#include "CommonComponent.h"
#include "Components/CameraComponent.h"
#include "CommonData/Camera.h"
#include "PlatformRuntimeComponents.h"
#include "GamePlayComponents.h"
#include "GamePlayEventDef.h"
#include "Audio/Systems/AudioSystem.h"
#include "UiRouter.h"

#include "Render/Components/RenderStaticModel.h"
#include "Render/Components/RenderSkinnedModel.h"
#include "Render/Components/ParticleEmitter.h"
#include "Render/Systems/EffectSystem.h"

#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "Helper/PlayerWeaponAsset.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace
{
	constexpr float kTracerThickness = 0.012f;
	constexpr float kTracerLifetime = 0.04f;

	// 发射器实体只需存活到 burst 在连续两帧各喷一次（粒子在发射器删除后继续模拟到自然死亡）。
	// 枪口发射器要活到枪口粒子最长寿命（0.13s）之后：存活期间由 FeedbackSystem 每帧贴到枪口、
	// 把已发射粒子一起搬移；发射器先删的话粒子会脱离跟随留在世界旧位置。
	constexpr float kMuzzleEmitterLifetime = 0.20f;
	constexpr float kImpactEmitterLifetime = 0.12f;
	constexpr const char* kWalkFootstepAudioPath = "Asset/Audio/Footsteps/Au_1_footstep_walk_single.wav.meta";
	constexpr const char* kRunFootstepAudioPath = "Asset/Audio/Footsteps/Au_1_footstep_run_single.wav.meta";
	constexpr const char* kGunshotAudioPath = "Asset/Audio/Weapon/Au_1_gunshot.wav.meta";
	// 脚步声按水平位移触发而不是按“每帧瞬时速度”触发：
	// 逻辑 165Hz、物理固定 60Hz，物理没步进的那些帧玩家位置不变，若按单帧位移算速度会被判成静止。
	// 每走/跑一个跨距（原间隔 × 速度）响一次，和帧率无关。
	constexpr float kWalkFootstepStrideMeters = 1.50f;	// 走 3.0 m/s × 0.50 s
	constexpr float kRunFootstepStrideMeters = 1.54f;	// 跑 5.5 m/s × 0.28 s
	constexpr float kFootstepIdleResetSeconds = 0.20f;	// 连续没位移超过这个时间才清空累计跨距

	// 枪口在武器实体本地空间的位置：
	// - 正式枪模（RenderSkinnedModel，DemoRifle）：用资产模型空间的枪口坐标（骨骼 Idle 轻微摆动忽略不计）；
	// - 兜底占位方块（PlayerFactory fallback）：中心在实体原点，本地 +Z 为枪管方向，半长 0.34m。
	constexpr glm::vec3 kPlaceholderMuzzleLocal(0.0f, 0.0f, 0.34f);

	struct DisplayMuzzle
	{
		glm::vec3 position{ 0.0f };          // 叠加后枪口在场景显示空间的世界坐标
		glm::vec3 direction{ 0.0f, 0.0f, 1.0f };
		float sizeScale = 1.0f;              // 枪模空间横向长度 → 显示空间横向长度的缩放
		float distanceScale = 1.0f;          // 枪模空间沿枪管方向长度 → 显示空间长度的缩放
	};

	// 求枪口在“第一人称叠加层渲染结果”中的位置/方向。
	// 枪模标记 overlayTarget = FirstPersonView 时，渲染端会把模型顶点右乘 firstPersonTransform
	//（相机空间按 firstPersonScale 压深度、按 worldFov/firstPersonFov 放大横向）；粒子系统没有
	// overlayTarget，因此粒子的出生点、方向和尺寸也用同一个矩阵换算，才能贴住屏幕上看到的枪口。
	DisplayMuzzle ResolveDisplayMuzzle(World& world, Entity weapon, const glm::vec3& origin, const glm::vec3& dirWorld)
	{
		DisplayMuzzle result;
		result.position = origin + dirWorld * 0.3f; // 无武器/相机时的兜底
		result.direction = dirWorld;

		// 1) 枪模空间下的枪口世界坐标：来自武器实体世界矩阵 + 实体本地枪口偏移，不再用相机偏移硬凑。
		glm::vec3 gunMuzzleWorld = origin + dirWorld * 1.5f;
		if (weapon && weapon.isValid() && weapon.hasComponent<Transform>())
		{
			const glm::mat4 weaponWorld = world.GetWorldMatrixNow(weapon);
			// 枪模换了（VX9 Carbine / 旧 DemoRifle / 占位方块），枪口偏移跟着资产走
			glm::vec3 muzzleLocal = kPlaceholderMuzzleLocal;
			if (weapon.hasComponent<RenderSkinnedModel>())
			{
				const PlayerWeaponModel gun = PlayerWeaponAsset::ResolvePreferred();
				const auto& renderModel = weapon.getComponent<RenderSkinnedModel>();
				muzzleLocal = (gun.model && renderModel.model == gun.model)
					? gun.muzzleLocal
					: DemoRifleAsset::kMuzzleLocal;
			}
			gunMuzzleWorld = glm::vec3(weaponWorld * glm::vec4(muzzleLocal, 1.0f));
		}

		const Entity camera = world.GetMainCameraEntity();
		if (!camera || !camera.isValid() || !camera.hasComponent<CameraComponent>() || !camera.hasComponent<Transform>())
		{
			result.position = gunMuzzleWorld;
			return result;
		}

		// 2) 与 RenderSystem::SyncGLCamera / Renderer3D::BuildRenderState 同参重建 view 与 firstPersonTransform，
		//    保证和本帧枪模渲染用的矩阵一致。
		const auto& cameraComponent = camera.getComponent<CameraComponent>();
		const glm::mat4 cameraWorld = world.GetWorldMatrixNow(camera);
		const glm::vec3 cameraPosition(cameraWorld[3]);
		const glm::vec3 cameraFront = glm::normalize(glm::mat3(cameraWorld) * glm::vec3(0.0f, 0.0f, 1.0f));
		const CameraFrontData frontData(cameraFront, cameraComponent.worldUp);
		const glm::mat4 view = CameraHelper::GetViewMatrix(cameraPosition, frontData.cameraFront, frontData.cameraUp);

		float firstPersonFov = cameraComponent.firstPersonFov;
		float firstPersonScale = cameraComponent.firstPersonScale;
		CameraHelper::SanitizeFirstPerson(cameraComponent.fov, firstPersonFov, firstPersonScale);
		const glm::mat4 firstPersonTransform = CameraHelper::GetFirstPersonTransform(
			view, cameraComponent.fov, firstPersonFov, firstPersonScale);

		// 3) 换算枪口点、方向与缩放系数。
		const glm::vec3 dirLinear = glm::vec3(firstPersonTransform * glm::vec4(dirWorld, 0.0f));
		const float dirLength = glm::length(dirLinear);
		result.position = glm::vec3(firstPersonTransform * glm::vec4(gunMuzzleWorld, 1.0f));
		if (dirLength > 1e-6f)
		{
			result.direction = dirLinear / dirLength;
			result.distanceScale = dirLength; // 相机朝前看时 ≈ firstPersonScale
		}
		// 横向单位向量经叠加变换后的长度（相机朝前看时 ≈ scale * tan(worldFov/2) / tan(firstPersonFov/2)）
		result.sizeScale = std::max(1e-4f, glm::length(
			glm::vec3(firstPersonTransform * glm::vec4(frontData.cameraRight, 0.0f))));
		return result;
	}

	glm::quat LookRotation(const glm::vec3& forward)
	{
		glm::vec3 up(0.0f, 1.0f, 0.0f);
		if (std::abs(forward.y) > 0.98f)
			up = glm::vec3(1.0f, 0.0f, 0.0f);
		return glm::quatLookAt(-forward, up); // 本地 +Z 朝向 forward
	}

	// 创建一颗只做一次性喷发的加色柔边 billboard 粒子发射器。
	// material 留空：片元直接用粒子的 HDR 颜色（> bloom 阈值 1.6 时产生光晕），不需要任何资产。
	Entity CreateBillboardBurstEmitter(World& world, const glm::vec3& position)
	{
		Entity emitterEntity = world.createEntity();
		auto& transform = emitterEntity.addComponent<Transform>();
		transform.position = position;
		transform.rotation = glm::identity<glm::quat>();
		transform.scale = glm::vec3(1.0f);

		auto& emitter = emitterEntity.addComponent<EffectComponent>();
		emitter.enable = true;
		emitter.visible = true;

		EmitterParams& params = emitter.effect.emitters.front().particles;
		params.emitRate = 0.0f; // 只靠 burst 喷发，不持续冒粒子
		params.burstCount = 2; // Preserve the two-frame flash and spark bursts.
		params.burstInterval = 0.0f;
		emitter.effect.emitters.front().renderers.front().blendMode = ParticleBlendMode::Additive;

		ParticleBillboardRenderer renderer;
		renderer.facing = ParticleFacing::CameraPlane;
		renderer.mask = ParticleMask::SoftDisc;
		renderer.material = nullptr;
		emitter.effect.emitters.front().renderers.front().renderer = renderer;

		// IsVaild() 要求的生成器先补齐，调用方再覆盖需要的项
		params.posGenerator = std::make_shared<PointGenerator>();
		params.rotGenerator = std::make_shared<FollowEmitterRotationGenerator>();
		params.posOffsetGenerator = std::make_shared<FixedPositionOffsetGenerator>(glm::vec3(0.0f));
		return emitterEntity;
	}
}

void FeedbackSystem::onAttach(World& world)
{
	m_world->Subscribe<FeedbackSystem, WeaponShootEvent>(
		[this](const WeaponShootEvent& event) { onWeaponShoot(event); });
}

void FeedbackSystem::ensureModels()
{
	if (m_tracerModel)
		return;

	auto base = RenderHelper::GetCubeModel(glm::vec3(0.5f), 1.0f);
	if (!base)
		return;

	// 弹道拖尾是拉伸的自发光方块；枪口/命中已改为粒子发射器，不再需要方块占位模型。
	m_tracerModel = base->Clone(true, true);
	if (m_tracerModel)
	{
		for (auto& info : m_tracerModel->GetMeshInfos())
		{
			if (!info.material)
				continue;
			// Blend 材质只进透明列表，不写 G-Buffer / 不进光追 BLAS / 不参与阴影深度，
			// 避免细长弹道在地面和物体上投出突兀的白色阴影。
			info.material->SetAlpahMode(AlphaMode::Blend);
			info.material->SetOpacity(0.8f);
			info.material->SetAlbedo(glm::vec3(1.0f, 0.9f, 0.5f));
			info.material->SetMetallic(0.0f);
			info.material->SetRoughness(1.0f);
			info.material->SetEmissionColor(glm::vec3(1.0f, 0.85f, 0.5f));
			// 自发光强度压到场景 bloom 阈值（1.6）以下，避免整条弹道糊成光柱
			info.material->SetEmissionStrength(1.35f);
		}
	}
}

void FeedbackSystem::spawnTimedEntity(Entity entity, float lifetime)
{
	TimedEntity effect;
	effect.entity = entity;
	effect.lifetime = std::max(0.001f, lifetime);
	effect.remaining = effect.lifetime;
	m_effects.push_back(effect);
}

void FeedbackSystem::updateMuzzleFollowers()
{
	if (m_muzzleFollowers.empty())
		return;

	// 当前主相机：与第一人称枪模渲染用同一套 view / 矩阵
	const Entity camera = m_world->GetMainCameraEntity();
	glm::vec3 cameraPosition(0.0f);
	glm::vec3 cameraFront(0.0f, 0.0f, 1.0f);
	bool hasCamera = false;
	if (camera && camera.isValid() && camera.hasComponent<Transform>())
	{
		const glm::mat4 cameraWorld = m_world->GetWorldMatrixNow(camera);
		cameraPosition = glm::vec3(cameraWorld[3]);
		const glm::vec3 front = glm::mat3(cameraWorld) * glm::vec3(0.0f, 0.0f, 1.0f);
		if (glm::length(front) > 1e-4f)
		{
			cameraFront = glm::normalize(front);
			hasCamera = true;
		}
	}

	auto* effectSystem = m_world->getSystem<EffectSystem>();
	bool movedAny = false;

	for (auto it = m_muzzleFollowers.begin(); it != m_muzzleFollowers.end();)
	{
		// 发射器实体已被回收（特效寿命到）或 Transform 没了：移除跟随项
		auto* emitterTransform = (it->emitter && it->emitter.isValid()) ? it->emitter.tryGetComponent<Transform>() : nullptr;
		if (!emitterTransform)
		{
			it = m_muzzleFollowers.erase(it);
			continue;
		}

		const bool hasWeapon = it->weapon && it->weapon.isValid() && it->weapon.hasComponent<Transform>();
		if (hasCamera && hasWeapon)
		{
			const DisplayMuzzle displayMuzzle = ResolveDisplayMuzzle(*m_world, it->weapon, cameraPosition, cameraFront);
			const float forwardOffset = 0.12f * std::max(1e-4f, displayMuzzle.distanceScale) * it->forwardOffsetScale;
			const glm::vec3 nextPosition = displayMuzzle.position + displayMuzzle.direction * forwardOffset;

			// 本帧相机/武器移动产生的位移，同步搬移已喷出的粒子，让它们继续贴住屏幕上的枪口。
			// （粒子模拟在逻辑 update 阶段，早于相机 postUpdate，所以在这里按位置差补齐）
			emitterTransform->position = nextPosition;
			const glm::vec3 delta = nextPosition - it->lastPosition;
			it->lastPosition = nextPosition;
			if (effectSystem && glm::length2(delta) > 1e-12f)
			{
				if (effectSystem->TransformEmitterParticles(it->emitter.getId(), glm::translate(glm::mat4(1.0f), delta)))
					movedAny = true;
			}
		}
		++it;
	}

	// 本帧 update 生成的粒子帧快照还是搬运前的位置，搬完后重建一次供本帧渲染
	if (movedAny && effectSystem)
		effectSystem->RebuildFrameData();
}

void FeedbackSystem::spawnMuzzleFlash(const glm::vec3& position, const glm::vec3& dir, float sizeScale, float distanceScale, Entity weapon)
{
	// 尺寸/距离按枪模空间写入，再乘上第一人称叠加变换给出的缩放：
	// lateral 用于粒子直径/随机抖动，forward 用于沿枪管方向的前移与速度。
	const float lateral = std::max(1e-4f, sizeScale);
	const float forward = std::max(1e-4f, distanceScale);
	const float forwardOffset = 0.12f * forward; // 枪口前方一点，避免被枪模前端遮挡

	// 1) 核心闪光：两帧各一片叠加的暖白柔边圆片，迅速收缩淡出。
	//    纯加色自发光，不会像点光源那样把脚下/近处地面照亮。
	{
		Entity flash = CreateBillboardBurstEmitter(*m_world, position + dir * forwardOffset);
		EmitterParams& params = flash.getComponent<EffectComponent>().effect.emitters.front().particles;
		params.maxParticles = 8;
		params.burstAmount = 1;
		params.scaleGenerator = std::make_shared<RandomScaleGenerator>(
			glm::vec3(0.16f, 0.16f, 1.0f) * lateral, glm::vec3(0.24f, 0.24f, 1.0f) * lateral);
		params.colorGenerator = std::make_shared<RandomColorGenerator>(
			glm::vec3(2.4f, 1.8f, 1.0f), glm::vec3(3.2f, 2.5f, 1.4f));
		params.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(0.045f, 0.065f);
		params.opacityGenerator = std::make_shared<RandomOpacityGenerator>(0.8f, 1.0f);
		params.posGenerator = std::make_shared<BoxGenerator>(glm::vec3(0.015f * lateral));
		params.dirGenerator = std::make_shared<FixedDirectionConeGenerator>(dir, 10.0f);
		params.speedGenerator = std::make_shared<FixedSpeedGenerator>(0.0f);

		params.opacityUpdater = std::make_shared<LinearOpacityUpdater>(0.0f);
		params.baseColorUpdater = std::make_shared<LinearBaseColorUpdater>(glm::vec3(1.2f, 0.45f, 0.12f));
		params.scaleUpdater = std::make_shared<LinearScaleUpdater>(glm::vec3(0.04f, 0.04f, 1.0f) * lateral);
		// 加入枪口跟随列表：之后每帧贴住显示空间枪口并把已喷出的粒子一起搬走
		m_muzzleFollowers.push_back(MuzzleFollower{ flash, weapon, 1.0f, position + dir * forwardOffset });
		spawnTimedEntity(flash, kMuzzleEmitterLifetime);
	}

	// 2) 枪口焰/火星：沿枪管方向的窄锥喷出亮小片（两帧 × 4），带轻微下坠并缩小淡出。
	{
		Entity sparks = CreateBillboardBurstEmitter(*m_world, position + dir * (forwardOffset * 1.3f));
		EmitterParams& params = sparks.getComponent<EffectComponent>().effect.emitters.front().particles;
		params.maxParticles = 12;
		params.burstAmount = 4;
		params.scaleGenerator = std::make_shared<RandomScaleGenerator>(
			glm::vec3(0.028f, 0.028f, 1.0f) * lateral, glm::vec3(0.06f, 0.06f, 1.0f) * lateral);
		params.colorGenerator = std::make_shared<RandomColorGenerator>(
			glm::vec3(2.2f, 1.5f, 0.7f), glm::vec3(3.0f, 2.1f, 1.0f));
		params.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(0.06f, 0.13f);
		params.opacityGenerator = std::make_shared<RandomOpacityGenerator>(0.7f, 1.0f);
		params.posGenerator = std::make_shared<PointGenerator>();
		params.dirGenerator = std::make_shared<FixedDirectionConeGenerator>(dir, 16.0f);
		params.speedGenerator = std::make_shared<RandomSpeedGenerator>(3.4f * forward, 8.0f * forward);

		params.opacityUpdater = std::make_shared<LinearOpacityUpdater>(0.0f);
		params.baseColorUpdater = std::make_shared<LinearBaseColorUpdater>(glm::vec3(1.1f, 0.35f, 0.08f));
		params.scaleUpdater = std::make_shared<LinearScaleUpdater>(glm::vec3(0.005f, 0.005f, 1.0f) * lateral);
		params.worldAccelerationUpdater = std::make_shared<FiexedAccelerationUpdater>(glm::vec3(0.0f, -3.0f * lateral, 0.0f));
		m_muzzleFollowers.push_back(MuzzleFollower{ sparks, weapon, 1.3f, position + dir * (forwardOffset * 1.3f) });
		spawnTimedEntity(sparks, kMuzzleEmitterLifetime);
	}
}

// 命中敌人和场景共用的粒子火花爆发：中心高亮闪光迅速收缩 + 沿命中法线半球飞散的火花碎片
// （带重力、边飞边缩小淡出）。
void FeedbackSystem::spawnHitBurst(const glm::vec3& point, const glm::vec3& normal)
{
	const glm::vec3 n = glm::length(normal) > 1e-4f ? glm::normalize(normal) : glm::vec3(0.0f, 1.0f, 0.0f);
	const glm::vec3 origin = point + n * 0.03f;

	// 中心闪光
	{
		Entity flash = CreateBillboardBurstEmitter(*m_world, origin);
		EmitterParams& params = flash.getComponent<EffectComponent>().effect.emitters.front().particles;
		params.maxParticles = 8;
		params.burstAmount = 1;
		params.scaleGenerator = std::make_shared<RandomScaleGenerator>(
			glm::vec3(0.16f, 0.16f, 1.0f), glm::vec3(0.23f, 0.23f, 1.0f));
		params.colorGenerator = std::make_shared<RandomColorGenerator>(
			glm::vec3(2.8f, 2.4f, 1.6f), glm::vec3(3.6f, 3.1f, 2.2f));
		params.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(0.07f, 0.10f);
		params.opacityGenerator = std::make_shared<RandomOpacityGenerator>(0.85f, 1.0f);
		params.posGenerator = std::make_shared<BoxGenerator>(glm::vec3(0.02f));
		params.dirGenerator = std::make_shared<FixedDirectionConeGenerator>(n, 30.0f);
		params.speedGenerator = std::make_shared<FixedSpeedGenerator>(0.0f);

		params.opacityUpdater = std::make_shared<LinearOpacityUpdater>(0.0f);
		params.baseColorUpdater = std::make_shared<LinearBaseColorUpdater>(glm::vec3(1.5f, 0.7f, 0.25f));
		params.scaleUpdater = std::make_shared<LinearScaleUpdater>(glm::vec3(0.03f, 0.03f, 1.0f));
		spawnTimedEntity(flash, kImpactEmitterLifetime);
	}

	// 飞散火花：两帧 × 6 = 12 片
	{
		Entity sparks = CreateBillboardBurstEmitter(*m_world, origin);
		EmitterParams& params = sparks.getComponent<EffectComponent>().effect.emitters.front().particles;
		params.maxParticles = 20;
		params.burstAmount = 6;
		params.scaleGenerator = std::make_shared<RandomScaleGenerator>(
			glm::vec3(0.03f, 0.03f, 1.0f), glm::vec3(0.055f, 0.055f, 1.0f));
		params.colorGenerator = std::make_shared<RandomColorGenerator>(
			glm::vec3(2.4f, 1.7f, 0.8f), glm::vec3(3.2f, 2.3f, 1.1f));
		params.lifeTimeGenerator = std::make_shared<RandomLifeTimeGenerator>(0.16f, 0.28f);
		params.opacityGenerator = std::make_shared<RandomOpacityGenerator>(0.7f, 1.0f);
		params.posGenerator = std::make_shared<PointGenerator>();
		params.dirGenerator = std::make_shared<FixedDirectionConeGenerator>(n, 70.0f);
		params.speedGenerator = std::make_shared<RandomSpeedGenerator>(2.6f, 5.4f);

		params.opacityUpdater = std::make_shared<LinearOpacityUpdater>(0.0f);
		params.baseColorUpdater = std::make_shared<LinearBaseColorUpdater>(glm::vec3(1.2f, 0.3f, 0.06f));
		params.scaleUpdater = std::make_shared<LinearScaleUpdater>(glm::vec3(0.005f, 0.005f, 1.0f));
		params.worldAccelerationUpdater = std::make_shared<GravityAccelerationUpdater>();
		spawnTimedEntity(sparks, kImpactEmitterLifetime);
	}
}

void FeedbackSystem::onWeaponShoot(const WeaponShootEvent& event)
{
	// 第一人称枪声居中播放；每个 WeaponShootEvent 都对应一发真正消耗弹药的子弹。
	if (event.source && event.source.isValid() && event.source.hasComponent<TagPlayer>())
		if (auto* audioSystem = m_world->getSystem<AudioSystem>())
			audioSystem->PlayOneShot(kGunshotAudioPath,
				static_cast<AudioChannelID>(AudioChannelDef::SoundEffects_Channel), 0.8f);

	ensureModels();

	glm::vec3 dir = event.direction;
	const float dirLength = glm::length(dir);
	if (dirLength < 1e-4f)
		return;
	dir /= dirLength;

	// 枪口位置/方向：取武器实体的世界矩阵里的枪口点，再用第一人称叠加矩阵换算到显示空间，
	// 和屏幕上渲染出来的枪口严格一致（纯 SceneView 的粒子走同一套相机投影）。
	const DisplayMuzzle displayMuzzle = ResolveDisplayMuzzle(*m_world, event.weapon, event.origin, dir);

	// 枪口粒子闪光（不再生成瞬时点光源）
	spawnMuzzleFlash(displayMuzzle.position, displayMuzzle.direction, displayMuzzle.sizeScale, displayMuzzle.distanceScale, event.weapon);

	// 弹道拖尾：从显示空间的枪口到命中点/最大射程
	const glm::vec3 end = event.hit ? event.hitPoint : (event.origin + dir * 90.0f);
	const glm::vec3 delta = end - displayMuzzle.position;
	const float distance = glm::length(delta);
	if (m_tracerModel && distance > 0.1f)
	{
		const glm::vec3 beamDir = delta / distance;

		Entity tracer = m_world->createEntity();
		auto& transform = tracer.addComponent<Transform>();
		transform.position = displayMuzzle.position + beamDir * (distance * 0.5f);
		transform.rotation = LookRotation(beamDir);
		transform.scale = glm::vec3(kTracerThickness, kTracerThickness, distance);

		auto& renderModel = tracer.addComponent<RenderStaticModel>();
		renderModel.model = m_tracerModel;
		renderModel.visible = true;
		renderModel.overlayTarget = RenderOverlayDef::SceneView;
		spawnTimedEntity(tracer, kTracerLifetime);
		m_tracers.push_back(TracerFollower{ tracer, event.weapon, end });
	}

	// 命中火花：敌人和场景同一套粒子效果
	if (event.hit)
		spawnHitBurst(event.hitPoint, event.hitNormal);
}

void FeedbackSystem::updateFootsteps(float deltaTime)
{
	const float dt = std::max(0.0f, deltaTime) * 0.001f; // postUpdate deltaTime 是毫秒
	auto* audioSystem = m_world->getSystem<AudioSystem>();
	if (!audioSystem || GetUiRouter().InCutscene())
	{
		m_footstepDistance = 0.0f;
		m_footstepIdleSeconds = 0.0f;
		m_hasFootstepPosition = false;
		return;
	}

	Entity player;
	for (Entity entity : m_world->getEntitiesWith<TagPlayer, Transform, Movement, Physics, PhysicsRuntime, Health>())
	{
		player = entity;
		break;
	}
	if (!player)
	{
		m_footstepDistance = 0.0f;
		m_footstepIdleSeconds = 0.0f;
		m_hasFootstepPosition = false;
		return;
	}

	const auto* health = player.tryGetComponent<Health>();
	const auto* movement = player.tryGetComponent<Movement>();
	const auto* runtime = player.tryGetComponent<PhysicsRuntime>();
	if (!health || !health->isAlive() || !movement || !runtime || !runtime->character)
	{
		m_footstepDistance = 0.0f;
		m_footstepIdleSeconds = 0.0f;
		m_hasFootstepPosition = false;
		return;
	}

	glm::vec3 position;
	glm::quat rotation;
	glm::vec3 scale;
	if (!m_world->GetWorldTransformNow(player, position, rotation, scale))
	{
		m_footstepDistance = 0.0f;
		m_footstepIdleSeconds = 0.0f;
		m_hasFootstepPosition = false;
		return;
	}
	if (!runtime->character->onGround()
		|| glm::dot(movement->currentMoveDirection, movement->currentMoveDirection) < 1e-4f
		|| dt <= 0.0f)
	{
		m_footstepPlayerId = player.getId();
		m_lastFootstepPosition = position;
		m_footstepDistance = 0.0f;
		m_footstepIdleSeconds = 0.0f;
		m_hasFootstepPosition = true;
		return;
	}

	if (!m_hasFootstepPosition || m_footstepPlayerId != player.getId())
	{
		m_footstepPlayerId = player.getId();
		m_lastFootstepPosition = position;
		m_footstepDistance = 0.0f;
		m_footstepIdleSeconds = 0.0f;
		m_hasFootstepPosition = true;
		return;
	}

	const glm::vec3 displacement = position - m_lastFootstepPosition;
	m_lastFootstepPosition = position;
	const float horizontalDistance = glm::length(glm::vec2(displacement.x, displacement.z));
	if (horizontalDistance > 2.0f)
	{
		// 瞬移 / 重生：不要把整段距离算成一步
		m_footstepDistance = 0.0f;
		m_footstepIdleSeconds = 0.0f;
		return;
	}

	// 物理固定步进，逻辑帧里位置没变的帧不能当成“站住了”：给一小段无位移宽限再清零
	if (horizontalDistance > 0.005f)
	{
		m_footstepIdleSeconds = 0.0f;
		m_footstepDistance += horizontalDistance;
	}
	else
	{
		m_footstepIdleSeconds += dt;
		if (m_footstepIdleSeconds >= kFootstepIdleResetSeconds)
			m_footstepDistance = 0.0f;
	}

	const bool running = movement->isSprinting;
	const float stride = running ? kRunFootstepStrideMeters : kWalkFootstepStrideMeters;
	if (m_footstepDistance >= stride)
	{
		m_footstepDistance = std::fmod(m_footstepDistance, stride);
		audioSystem->PlayOneShot(running ? kRunFootstepAudioPath : kWalkFootstepAudioPath,
			static_cast<AudioChannelID>(AudioChannelDef::SoundEffects_Channel), running ? 0.82f : 0.78f,
			running ? 1.02f : 0.98f);
	}
}

void FeedbackSystem::updateTracers()
{
	if (m_tracers.empty())
		return;

	// 当前主相机：与第一人称枪模渲染用同一套 view / 矩阵
	const Entity camera = m_world->GetMainCameraEntity();
	glm::vec3 cameraPosition(0.0f);
	glm::vec3 cameraFront(0.0f, 0.0f, 1.0f);
	bool hasCamera = false;
	if (camera && camera.isValid() && camera.hasComponent<Transform>())
	{
		const glm::mat4 cameraWorld = m_world->GetWorldMatrixNow(camera);
		cameraPosition = glm::vec3(cameraWorld[3]);
		const glm::vec3 front = glm::mat3(cameraWorld) * glm::vec3(0.0f, 0.0f, 1.0f);
		if (glm::length(front) > 1e-4f)
		{
			cameraFront = glm::normalize(front);
			hasCamera = true;
		}
	}

	for (auto it = m_tracers.begin(); it != m_tracers.end();)
	{
		auto* tracerTransform = (it->tracer && it->tracer.isValid()) ? it->tracer.tryGetComponent<Transform>() : nullptr;
		if (!tracerTransform)
		{
			it = m_tracers.erase(it);
			continue;
		}

		const bool hasWeapon = it->weapon && it->weapon.isValid() && it->weapon.hasComponent<Transform>();
		if (hasCamera && hasWeapon)
		{
			// 起点跟随当前显示空间枪口，终点固定；相机/武器在 postUpdate 更新后重算一次
			const DisplayMuzzle displayMuzzle = ResolveDisplayMuzzle(*m_world, it->weapon, cameraPosition, cameraFront);
			const glm::vec3 delta = it->endPoint - displayMuzzle.position;
			const float distance = glm::length(delta);
			if (distance > 0.1f)
			{
				const glm::vec3 beamDir = delta / distance;
				tracerTransform->position = displayMuzzle.position + beamDir * (distance * 0.5f);
				tracerTransform->rotation = LookRotation(beamDir);
				tracerTransform->scale = glm::vec3(kTracerThickness, kTracerThickness, distance);
			}
			else
			{
				tracerTransform->scale = glm::vec3(0.0f);
			}
		}
		++it;
	}
}

void FeedbackSystem::postUpdate(float deltaTime)
{
	updateFootsteps(deltaTime);

	// 相机/武器在 postUpdate 才更新到本帧位姿：每帧把枪口发射器与已喷出的粒子同步搬过去，
	// 弹道拖尾起点也同步贴到枪口
	updateMuzzleFollowers();
	updateTracers();

	// 系统 update/postUpdate 的 deltaTime 单位是毫秒；特效寿命按秒记。
	const float dt = std::max(0.0f, deltaTime) * 0.001f;
	for (auto it = m_effects.begin(); it != m_effects.end();)
	{
		it->remaining -= dt;
		if (it->remaining <= 0.0f)
		{
			if (it->entity && it->entity.isValid())
				m_world->destroyEntityLater(it->entity);
			it = m_effects.erase(it);
			continue;
		}
		++it;
	}
}
