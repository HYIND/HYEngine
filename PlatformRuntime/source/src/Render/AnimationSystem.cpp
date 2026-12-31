#include "Render/Systems/AnimationSystem.h"
#include "ECSCore/World.h"
#include "CommonEventDef.h"
#include "Render/Components/AnimationController.h"
#include "Render/Components/SkeletonPose.h"
#include "VulkanRenderEngine/Base/Animator.h"
#include "VulkanRenderEngine/Base/Skeleton.h"

#include <algorithm>
#include <cmath>
#include <execution>

void AnimationSystem::onAttach(World& world)
{
	world.Subscribe<AnimationSystem, QueryExistAnimatorGroupEvent>([&](QueryExistAnimatorGroupEvent& event)->void {
		event.isExist = event.entity && event.entity.hasComponent<AnimationController>();
		});

	world.Subscribe<AnimationSystem, QueryExistPlayingAnimatorEvent>([&](QueryExistPlayingAnimatorEvent& event)->void {
		if (!(event.entity && event.entity.hasComponent<AnimationController>()))
		{
			event.isExist = false;
			return;
		}
		auto& ctrl = event.entity.getComponent<AnimationController>();
		event.isExist = ctrl.graph && !ctrl.graph->states.empty();
		});
}

namespace
{
	constexpr std::size_t kParallelThreshold = 2;
	constexpr float kEpsilon = 1e-5f;

	bool SameOwner(const std::weak_ptr<const void>& key, const std::shared_ptr<const void>& ptr)
	{
		return ptr && !key.expired() && !key.owner_before(ptr) && !ptr.owner_before(key);
	}

	float EvalEase(float t, AnimEaseCurve curve)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		if (curve == AnimEaseCurve::SmoothStep)
			return t * t * (3.0f - 2.0f * t);
		return t;
	}

	struct BoneVelocity
	{
		glm::vec3 linear = glm::vec3(0.0f);
		glm::vec3 angular = glm::vec3(0.0f); // 轴角向量，弧度/秒
	};

	// 把单位四元数转为最短弧轴角向量（axis * angle）
	glm::vec3 QuaternionToAxisAngle(const glm::quat& q)
	{
		glm::quat nq = glm::normalize(q);
		if (nq.w < 0.0f)
			nq = -nq;
		const float w = std::clamp(nq.w, -1.0f, 1.0f);
		const float sinHalf = std::sqrt(std::max(0.0f, 1.0f - w * w));
		if (sinHalf <= 1e-4f)
			return glm::vec3(0.0f);
		const float angle = 2.0f * std::acos(w);
		return glm::vec3(nq.x, nq.y, nq.z) * (angle / sinHalf);
	}

	BoneVelocity EstimateBoneVelocity(const LocalTRS& cur, const LocalTRS& prev, float dtSec)
	{
		BoneVelocity v;
		if (dtSec <= 1e-5f)
			return v;

		v.linear = (cur.translation - prev.translation) / dtSec;
		v.angular = QuaternionToAxisAngle(cur.rotation * glm::conjugate(prev.rotation)) / dtSec;

		// 抑制异常帧造成的速度尖峰
		constexpr float kMaxLinearSpeed = 50.0f;
		constexpr float kMaxAngularSpeed = 50.0f;
		const float linLen = glm::length(v.linear);
		if (linLen > kMaxLinearSpeed)
			v.linear *= (kMaxLinearSpeed / linLen);
		const float angLen = glm::length(v.angular);
		if (angLen > kMaxAngularSpeed)
			v.angular *= (kMaxAngularSpeed / angLen);
		return v;
	}

	float StateSampleTimeSec(const AnimStateNode& state, const AnimationClip* clip, float localTimeSec);

	// Inertialization 初始化：记录打断瞬间的姿态差与相对速度差。
	// 输出 = 目标姿态 + ΔP·h0(u) + ΔV·h1(u)，h0=1-3u²+2u³，h1=T·u(1-u)²，
	// 使 u=0 时位置与一阶速度都连续，u=1 时偏移与偏移速度都归零。
	void SetupInertialOffset(
		const AnimationController& ctrl,
		const AnimStateNode& toNode,
		uint32_t toIdx,
		float dtSec,
		AnimationGraphRuntime& rt
	)
	{
		auto& tr = rt.transition;
		tr.inertialPoseDiff.clear();
		tr.inertialRotationDiff.clear();
		tr.inertialLinearVel.clear();
		tr.inertialAngularVel.clear();

		const std::size_t count = tr.fromPose.size();
		if (count == 0 || !ctrl.skeleton || count != rt.prevLocalPose.size()
			|| count != rt.scratchTargetPose.size())
			return;

		const auto* toClip = ctrl.GetClip(toNode.clipGuid);
		const float nextTime = StateSampleTimeSec(
			toNode, toClip, rt.localTimesSec[toIdx] + dtSec * std::max(0.0f, toNode.speed));
		Animator::SampleLocalPose(toClip, *ctrl.skeleton, nextTime, rt.scratchInertialTargetNext);

		const auto& target0 = rt.scratchTargetPose;
		const auto& target1 = rt.scratchInertialTargetNext;
		const bool hasTargetNext = (target1.size() == count);

		tr.inertialPoseDiff.resize(count);
		tr.inertialRotationDiff.resize(count);
		tr.inertialLinearVel.resize(count);
		tr.inertialAngularVel.resize(count);
		for (std::size_t i = 0; i < count; ++i)
		{
			tr.inertialPoseDiff[i] = tr.fromPose[i].translation - target0[i].translation;
			tr.inertialRotationDiff[i] = QuaternionToAxisAngle(
				tr.fromPose[i].rotation * glm::conjugate(target0[i].rotation));

			const BoneVelocity fromVel = EstimateBoneVelocity(tr.fromPose[i], rt.prevLocalPose[i], dtSec);
			const BoneVelocity toVel = hasTargetNext
				? EstimateBoneVelocity(target1[i], target0[i], dtSec)
				: BoneVelocity{};
			tr.inertialLinearVel[i] = fromVel.linear - toVel.linear;
			tr.inertialAngularVel[i] = fromVel.angular - toVel.angular;
		}
	}

	void ApplyInertialOffset(
		const AnimationGraphRuntime::ActiveTransition& tr,
		float elapsedSec,
		std::vector<LocalTRS>& inOutPose
	)
	{
		const float T = tr.durationMs * 0.001f;
		const std::size_t count = inOutPose.size();
		if (T <= 0.0f || tr.inertialPoseDiff.size() != count
			|| tr.inertialRotationDiff.size() != count
			|| tr.inertialLinearVel.size() != count
			|| tr.inertialAngularVel.size() != count)
			return;

		const float u = std::clamp(elapsedSec / T, 0.0f, 1.0f);
		const float h0 = 1.0f - 3.0f * u * u + 2.0f * u * u * u;
		const float h1 = T * u * (1.0f - u) * (1.0f - u);
		if (h0 <= 0.0f && h1 <= 0.0f)
			return;

		for (std::size_t i = 0; i < count; ++i)
		{
			inOutPose[i].translation += tr.inertialPoseDiff[i] * h0 + tr.inertialLinearVel[i] * h1;
			const glm::vec3 rotOffset = tr.inertialRotationDiff[i] * h0 + tr.inertialAngularVel[i] * h1;
			const float angle = glm::length(rotOffset);
			if (angle > 1e-5f)
				inOutPose[i].rotation = glm::normalize(
					glm::angleAxis(angle, rotOffset / angle) * inOutPose[i].rotation);
		}
	}

	void AdvanceStateTime(const AnimStateNode& state, const AnimationClip* clip, float dtSec, float& localTimeSec)
	{
		if (!clip || dtSec <= 0.0f)
			return;

		const float duration = clip->GetDurationSeconds();
		if (duration <= 0.0f)
		{
			localTimeSec = 0.0f;
			return;
		}

		localTimeSec += dtSec * std::max(0.0f, state.speed);

		if (state.loopCount <= 0)
		{
			localTimeSec = std::fmod(localTimeSec, duration);
			if (localTimeSec < 0.0f)
				localTimeSec += duration;
		}
		else
		{
			const float totalDuration = duration * static_cast<float>(state.loopCount);
			if (localTimeSec >= totalDuration)
				localTimeSec = totalDuration;
		}
	}

	// 有限次播放耗尽后 localTimeSec 停在总时长，归一化进度为 1（供 ExitTime 触发）；
	// 但直接拿这个时间采样会被 Animator 内部对单次时长取模绕回第 0 帧，所以真正采样时钉在最后一帧。
	float StateSampleTimeSec(const AnimStateNode& state, const AnimationClip* clip, float localTimeSec)
	{
		if (!clip)
			return 0.0f;
		const float duration = clip->GetDurationSeconds();
		if (duration <= 0.0f)
			return 0.0f;
		if (state.loopCount > 0)
		{
			const float total = duration * static_cast<float>(state.loopCount);
			if (localTimeSec >= total)
				return std::max(0.0f, duration - 0.001f);
		}
		return localTimeSec;
	}

	float NormalizedProgress(const AnimStateNode& state, const AnimationClip* clip, float localTimeSec)
	{
		if (!clip)
			return 0.0f;
		const float duration = clip->GetDurationSeconds();
		if (duration <= 0.0f)
			return 1.0f;
		if (state.loopCount <= 0)
			return std::clamp(std::fmod(localTimeSec, duration) / duration, 0.0f, 1.0f);
		const float total = duration * static_cast<float>(state.loopCount);
		return total > 0.0f ? std::clamp(localTimeSec / total, 0.0f, 1.0f) : 1.0f;
	}

	bool CheckCondition(const AnimationGraph& graph, const AnimationGraphRuntime& rt, const AnimCondition& cond)
	{
		int32_t idx = cond.paramIndex;
		if (idx < 0)
			idx = graph.FindParamIndex(cond.paramName);
		if (idx < 0 || static_cast<std::size_t>(idx) >= rt.params.size() || static_cast<std::size_t>(idx) >= graph.params.size())
			return false;

		const float val = rt.params[idx];
		const float thr = cond.threshold;
		switch (cond.op)
		{
		case AnimConditionOp::Less: return val < thr;
		case AnimConditionOp::LessOrEqual: return val <= thr;
		case AnimConditionOp::Greater: return val > thr;
		case AnimConditionOp::GreaterOrEqual: return val >= thr;
		case AnimConditionOp::Equal: return std::fabs(val - thr) <= kEpsilon;
		case AnimConditionOp::NotEqual: return std::fabs(val - thr) > kEpsilon;
		case AnimConditionOp::Triggered: return val != 0.0f;
		}
		return false;
	}

	void ConsumeTransitionTriggers(const AnimationGraph& graph, AnimationGraphRuntime& rt, const AnimTransition& tr)
	{
		for (const auto& cond : tr.conditions)
		{
			if (cond.op != AnimConditionOp::Triggered)
				continue;
			int32_t idx = cond.paramIndex;
			if (idx < 0)
				idx = graph.FindParamIndex(cond.paramName);
			if (idx >= 0 && static_cast<std::size_t>(idx) < rt.params.size())
				rt.params[idx] = 0.0f;
		}
	}

} // namespace

void AnimationController::BeginTransition(const AnimTransition& tr)
{
	if (!graph || tr.to >= graph->states.size())
		return;

	const auto& g = *graph;
	auto& rt = runtime;
	const uint32_t fromIdx = rt.transition.active ? rt.transition.toState : rt.currentState;
	const uint32_t toIdx = tr.to;
	const float dtSec = std::max(rt.lastDeltaTimeSec, 1e-4f);

	AnimTransition effective = tr;
	// StandardBlend 播到一半被新边打断时，当前输出是 A/B 两路混合，不存在单一「继续播」的源；
	// 按 Unity 的中断回退策略压平为当前姿态快照，避免起混帧跳变。
	if (rt.transition.active && rt.transition.fromPoseMode == AnimFromPoseMode::StandardBlend
		&& effective.fromPoseMode == AnimFromPoseMode::StandardBlend)
	{
		effective.fromPoseMode = AnimFromPoseMode::Freeze;
	}

	if (toIdx < rt.localTimesSec.size())
	{
		if (effective.timePolicy == AnimTimePolicy::Restart)
		{
			rt.localTimesSec[toIdx] = 0.0f;
		}
		else if (effective.timePolicy == AnimTimePolicy::PhaseAlign && fromIdx < rt.localTimesSec.size() && fromIdx < g.states.size())
		{
			const auto* fromClip = GetClip(g.states[fromIdx].clipGuid);
			const auto* toClip = GetClip(g.states[toIdx].clipGuid);
			const float fromDur = fromClip ? fromClip->GetDurationSeconds() : 0.0f;
			const float toDur = toClip ? toClip->GetDurationSeconds() : 0.0f;
			if (fromDur > 0.0f && toDur > 0.0f)
			{
				const float phase = std::fmod(rt.localTimesSec[fromIdx], fromDur) / fromDur;
				rt.localTimesSec[toIdx] = phase * toDur;
			}
		}
	}

	ConsumeTransitionTriggers(g, rt, effective);

	rt.transition.inertialPoseDiff.clear();
	rt.transition.inertialRotationDiff.clear();
	rt.transition.inertialLinearVel.clear();
	rt.transition.inertialAngularVel.clear();

	if (effective.durationMs <= 0.0f || rt.lastLocalPose.empty())
	{
		rt.transition.active = false;
		rt.currentState = toIdx;
		return;
	}

	// Freeze / Inertial：把当前画面显示的局部 TRS 压平进 fromPose；StandardBlend 直接采样源状态
	if (effective.fromPoseMode == AnimFromPoseMode::StandardBlend)
		rt.transition.fromPose.clear();
	else
		rt.transition.fromPose = rt.lastLocalPose;

	rt.transition.active = true;
	rt.transition.fromState = fromIdx;
	rt.transition.toState = toIdx;
	rt.transition.elapsedMs = 0.0f;
	rt.transition.durationMs = effective.durationMs;
	rt.transition.curve = effective.curve;
	rt.transition.fromPoseMode = effective.fromPoseMode;
	rt.transition.canInterrupt = effective.canInterrupt;

	if (effective.fromPoseMode == AnimFromPoseMode::Inertial && skeleton)
	{
		const auto& toNode = g.states[toIdx];
		const auto* toClip = GetClip(toNode.clipGuid);
		const float toTime = StateSampleTimeSec(toNode, toClip, rt.localTimesSec[toIdx]);
		Animator::SampleLocalPose(toClip, *skeleton, toTime, rt.scratchTargetPose);
		SetupInertialOffset(*this, toNode, toIdx, dtSec, rt);
	}
}

namespace
{
	void EvaluateTransitions(AnimationController& ctrl, float dtSec)
	{
		const auto& graph = *ctrl.graph;
		auto& rt = ctrl.runtime;
		if (rt.transition.active && !rt.transition.canInterrupt)
			return;

		const uint32_t activeState = rt.transition.active ? rt.transition.toState : rt.currentState;
		if (activeState >= graph.states.size())
			return;

		const auto& stateNode = graph.states[activeState];
		const auto* activeClip = ctrl.GetClip(stateNode.clipGuid);
		const float activeTime = activeState < rt.localTimesSec.size() ? rt.localTimesSec[activeState] : 0.0f;
		const float progress = NormalizedProgress(stateNode, activeClip, activeTime);

		const AnimTransition* best = nullptr;
		for (const auto& tr : graph.transitions)
		{
			if (tr.from != activeState || tr.to >= graph.states.size())
				continue;
			if (tr.hasExitTime && progress < tr.exitTime)
				continue;

			bool allOk = true;
			for (const auto& cond : tr.conditions)
			{
				if (!CheckCondition(graph, rt, cond))
				{
					allOk = false;
					break;
				}
			}
			if (!allOk)
				continue;

			if (!best || tr.priority > best->priority)
				best = &tr;
		}

		(void)dtSec;
		if (best)
			ctrl.BeginTransition(*best);
	}

	void WriteBindPose(const std::shared_ptr<Skeleton>& skeleton, SkeletonPose& pose)
	{
		const auto& nodes = skeleton->nodes;
		if (pose.staticSource == SkeletonPose::StaticSource::BindPose
			&& SameOwner(pose.staticKey, skeleton)
			&& pose.globalTransforms.size() == nodes.size())
			return;

		pose.globalTransforms.resize(nodes.size());
		for (std::size_t i = 0; i < nodes.size(); ++i)
		{
			const SkeletonNode& node = nodes[i];
			pose.globalTransforms[i] = (node.parentIndex == SkeletonNode::InvalidIndex)
				? node.bindLocalTransform
				: pose.globalTransforms[node.parentIndex] * node.bindLocalTransform;
		}
		pose.staticSource = SkeletonPose::StaticSource::BindPose;
		pose.staticKey = skeleton;
	}

	void UpdateEntity(AnimationController& ctrl, SkeletonPose& pose, float deltaTimeMs)
	{
		if (!ctrl.skeleton || ctrl.skeleton->nodes.empty())
		{
			pose.ClearStaticCache();
			pose.globalTransforms.clear();
			return;
		}

		if (!ctrl.graph || ctrl.graph->states.empty())
		{
			WriteBindPose(ctrl.skeleton, pose);
			return;
		}

		const auto& graph = *ctrl.graph;
		auto& rt = ctrl.runtime;
		if (rt.params.size() != graph.params.size() || rt.localTimesSec.size() != graph.states.size())
			rt.Reset(ctrl.graph.get());
		if (rt.currentState >= graph.states.size())
			rt.currentState = graph.defaultState < graph.states.size() ? graph.defaultState : 0u;

		const float dtSec = std::max(0.0f, deltaTimeMs * 0.001f);
		rt.lastDeltaTimeSec = dtSec;

		// 1) 推进当前状态（及过渡目标）时间
		if (rt.transition.active && rt.transition.toState < graph.states.size())
		{
			// StandardBlend：源状态继续播放不冻结
			const uint32_t fromIdx = rt.transition.fromState;
			if (rt.transition.fromPoseMode == AnimFromPoseMode::StandardBlend
				&& fromIdx < graph.states.size() && fromIdx != rt.transition.toState)
			{
				const auto& fromNode = graph.states[fromIdx];
				AdvanceStateTime(fromNode, ctrl.GetClip(fromNode.clipGuid), dtSec, rt.localTimesSec[fromIdx]);
			}
			const uint32_t toIdx = rt.transition.toState;
			const auto& toNode = graph.states[toIdx];
			AdvanceStateTime(toNode, ctrl.GetClip(toNode.clipGuid), dtSec, rt.localTimesSec[toIdx]);
			rt.transition.elapsedMs += std::max(0.0f, deltaTimeMs);
		}
		else
		{
			const uint32_t curIdx = rt.currentState;
			const auto& curNode = graph.states[curIdx];
			AdvanceStateTime(curNode, ctrl.GetClip(curNode.clipGuid), dtSec, rt.localTimesSec[curIdx]);
		}

		// 2) 评估迁移边
		EvaluateTransitions(ctrl, dtSec);

		// 3) 采样局部 TRS 并做两槽混合（O(1) 交换，把上一帧输出留作下帧求速度的 prev）
		pose.ClearStaticCache();
		rt.prevLocalPose.swap(rt.lastLocalPose);
		if (rt.transition.active && rt.transition.toState < graph.states.size())
		{
			const uint32_t toIdx = rt.transition.toState;
			const auto& toNode = graph.states[toIdx];
			const auto* toClip = ctrl.GetClip(toNode.clipGuid);
			const float toTime = StateSampleTimeSec(toNode, toClip, rt.localTimesSec[toIdx]);

			const float rawT = rt.transition.durationMs > 0.0f
				? (rt.transition.elapsedMs / rt.transition.durationMs)
				: 1.0f;

			Animator::SampleLocalPose(toClip, *ctrl.skeleton, toTime, rt.scratchTargetPose);
			const float w = EvalEase(rawT, rt.transition.curve);
			if (rt.transition.fromPoseMode == AnimFromPoseMode::Inertial)
			{
				// 目标以 100% 权重直接播，叠加带姿态/速度差的衰减偏移
				rt.lastLocalPose = rt.scratchTargetPose;
				ApplyInertialOffset(rt.transition, rt.transition.elapsedMs * 0.001f, rt.lastLocalPose);
			}
			else if (rt.transition.fromPoseMode == AnimFromPoseMode::StandardBlend
				&& rt.transition.fromState < graph.states.size())
			{
				// 源与目标同时按各自 localTime 推进，按 EaseCurve 权重交叉混合
				const uint32_t fromIdx = rt.transition.fromState;
				const auto& fromNode = graph.states[fromIdx];
				const auto* fromClip = ctrl.GetClip(fromNode.clipGuid);
				const float fromTime = StateSampleTimeSec(fromNode, fromClip, rt.localTimesSec[fromIdx]);
				Animator::SampleLocalPose(fromClip, *ctrl.skeleton, fromTime, rt.scratchFromPose);
				Animator::BlendLocalPoses(rt.scratchFromPose, rt.scratchTargetPose, w, rt.scratchBlendedPose);
				rt.lastLocalPose = rt.scratchBlendedPose;
			}
			else
			{
				Animator::BlendLocalPoses(rt.transition.fromPose, rt.scratchTargetPose, w, rt.scratchBlendedPose);
				rt.lastLocalPose = rt.scratchBlendedPose;
			}
			Animator::ComposeGlobalTransforms(*ctrl.skeleton, rt.lastLocalPose, pose.globalTransforms);

			if (rawT >= 1.0f)
			{
				rt.currentState = toIdx;
				rt.transition.active = false;
			}
		}
		else
		{
			const uint32_t curIdx = rt.currentState;
			const auto& curNode = graph.states[curIdx];
			const auto* curClip = ctrl.GetClip(curNode.clipGuid);
			const float curTime = StateSampleTimeSec(curNode, curClip, rt.localTimesSec[curIdx]);

			Animator::SampleLocalPose(curClip, *ctrl.skeleton, curTime, rt.lastLocalPose);
			Animator::ComposeGlobalTransforms(*ctrl.skeleton, rt.lastLocalPose, pose.globalTransforms);
		}
	}
}

void AnimationSystem::postUpdate(float deltaTime)
{
	auto entities = getWorld().getEntitiesWith<AnimationController>();

	// 串行：补齐缺少的 SkeletonPose，统一取组件指针
	for (auto& entity : entities)
	{
		if (!entity.hasComponent<SkeletonPose>())
			entity.addComponent<SkeletonPose>();
	}

	_items.clear();
	_items.reserve(entities.size());
	for (auto& entity : entities)
		_items.emplace_back(&entity.getComponent<AnimationController>(), &entity.getComponent<SkeletonPose>());

	if (_items.size() >= kParallelThreshold)
	{
		std::for_each(std::execution::par, _items.begin(), _items.end(), [deltaTime](const auto& item) {
			UpdateEntity(*item.first, *item.second, deltaTime);
			});
	}
	else
	{
		for (const auto& item : _items)
			UpdateEntity(*item.first, *item.second, deltaTime);
	}
}
