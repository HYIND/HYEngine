#pragma once

#include "EngineExport.h"
#include "CommonData/AssetGUIDDef.h"
#include "ECSCore/Entity.h"
#include "ECSCore/IComponent.h"
#include "Render/Animation/AnimationGraph.h"
#include "VulkanRenderEngine/Base/AnimationClip.h"
#include "VulkanRenderEngine/Base/Skeleton.h"

#include <glm/glm.hpp>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct AnimationGraphRuntime
{
	struct ActiveTransition
	{
		bool active = false;
		uint32_t fromState = 0; // StandardBlend：继续播放的源状态下标
		uint32_t toState = 0;
		float elapsedMs = 0.0f;
		float durationMs = 200.0f;
		AnimEaseCurve curve = AnimEaseCurve::SmoothStep;
		AnimFromPoseMode fromPoseMode = AnimFromPoseMode::StandardBlend;
		bool canInterrupt = true;

		// Freeze：冻结的源局部 TRS；Inertial：打断瞬间的末姿态基准
		std::vector<LocalTRS> fromPose;
		// Inertial：打断瞬间相对目标起始姿态的平移/旋转差（旋转为轴角向量，弧度）
		std::vector<glm::vec3> inertialPoseDiff;
		std::vector<glm::vec3> inertialRotationDiff;
		// Inertial：相对目标动画的线速度 / 角速度差（单位/秒，角速度为轴角向量）
		std::vector<glm::vec3> inertialLinearVel;
		std::vector<glm::vec3> inertialAngularVel;
	};

	std::vector<float> params;
	std::vector<float> localTimesSec; // 按状态索引保存播放时间（秒）
	uint32_t currentState = 0;
	ActiveTransition transition;

	// 当前帧输出前的局部姿势快照（用于打断瞬间压平 fromPose / 求末速度）
	std::vector<LocalTRS> lastLocalPose;
	std::vector<LocalTRS> prevLocalPose;
	float lastDeltaTimeSec = 1.0f / 60.0f;
	// 并行求值复用的临时缓冲，避免每帧分配
		std::vector<LocalTRS> scratchTargetPose;
		std::vector<LocalTRS> scratchFromPose; // StandardBlend：源状态当前帧采样缓冲
		std::vector<LocalTRS> scratchBlendedPose;
		std::vector<LocalTRS> scratchInertialTargetNext;

	void Reset(const AnimationGraph* graph)
	{
		transition = {};
		lastLocalPose.clear();
		prevLocalPose.clear();
		lastDeltaTimeSec = 1.0f / 60.0f;
		scratchTargetPose.clear();
		scratchFromPose.clear();
		scratchBlendedPose.clear();
		scratchInertialTargetNext.clear();

		if (!graph)
		{
			params.clear();
			localTimesSec.clear();
			currentState = 0;
			return;
		}

		params.resize(graph->params.size());
		for (std::size_t i = 0; i < graph->params.size(); ++i)
			params[i] = graph->params[i].defaultValue;

		localTimesSec.assign(graph->states.size(), 0.0f);
		currentState = graph->defaultState < graph->states.size() ? graph->defaultState : 0u;
	}
};

struct HY_ENGINE_API AnimationController : public IComponent
{
	// 序列化字段：场景文件只需保存这两个 GUID
	AssetGUID skeletonGuid;
	AssetGUID graphGuid;

	// 运行时解析的共享只读资产
	std::shared_ptr<Skeleton> skeleton;
	std::shared_ptr<const AnimationGraph> graph;
	std::unordered_map<AssetGUID, std::shared_ptr<AnimationClip>> clips;

	// 每实体可变运行态
	AnimationGraphRuntime runtime;

	AnimationController() = default;
	AnimationController(const AnimationController& other)
	{
		CloneFrom(other);
	}
	AnimationController& operator=(const AnimationController& other)
	{
		if (this != &other)
			CloneFrom(other);
		return *this;
	}
	AnimationController(AnimationController&&) noexcept = default;
	AnimationController& operator=(AnimationController&&) noexcept = default;

	virtual void OnRemove(const Entity&) override
	{
		skeletonGuid.clear();
		graphGuid.clear();
		skeleton.reset();
		graph.reset();
		clips.clear();
		runtime.Reset(nullptr);
	}

	void SetSkeleton(std::shared_ptr<Skeleton> newSkeleton, const AssetGUID& guid)
	{
		skeleton = std::move(newSkeleton);
		skeletonGuid = guid;
		runtime.lastLocalPose.clear();
		runtime.prevLocalPose.clear();
		runtime.transition = {};
	}

	void SetGraph(std::shared_ptr<const AnimationGraph> newGraph, const AssetGUID& guid)
	{
		graph = std::move(newGraph);
		graphGuid = guid;
		runtime.Reset(graph.get());
	}

	void SetClip(const AssetGUID& clipGuid, std::shared_ptr<AnimationClip> clip)
	{
		if (clipGuid.empty())
			return;
		if (clip)
			clips[clipGuid] = std::move(clip);
		else
			clips.erase(clipGuid);
	}

	const AnimationClip* GetClip(const AssetGUID& clipGuid) const
	{
		auto it = clips.find(clipGuid);
		return it != clips.end() ? it->second.get() : nullptr;
	}

	// ---- 对外参数接口（玩法层 / 脚本唯一的耦合点）----
	void SetFloat(const std::string& name, float value)
	{
		if (!graph) return;
		const int32_t idx = graph->FindParamIndex(name);
		if (idx < 0 || static_cast<std::size_t>(idx) >= runtime.params.size()) return;
		runtime.params[idx] = value;
	}

	void SetBool(const std::string& name, bool value)
	{
		SetFloat(name, value ? 1.0f : 0.0f);
	}

	void SetInt(const std::string& name, int value)
	{
		SetFloat(name, static_cast<float>(value));
	}

	void SetTrigger(const std::string& name)
	{
		SetFloat(name, 1.0f);
	}

	void ResetTrigger(const std::string& name)
	{
		SetFloat(name, 0.0f);
	}

	float GetFloat(const std::string& name, float defaultValue = 0.0f) const
	{
		if (!graph) return defaultValue;
		const int32_t idx = graph->FindParamIndex(name);
		if (idx < 0 || static_cast<std::size_t>(idx) >= runtime.params.size()) return defaultValue;
		return runtime.params[idx];
	}

	bool GetBool(const std::string& name, bool defaultValue = false) const
	{
		return GetFloat(name, defaultValue ? 1.0f : 0.0f) != 0.0f;
	}

	int GetInt(const std::string& name, int defaultValue = 0) const
	{
		return static_cast<int>(std::lround(GetFloat(name, static_cast<float>(defaultValue))));
	}

	// 开始一次两槽过渡（AnimationSystem 求值与 CrossFade 共用，实现见 AnimationSystem.cpp）
	void BeginTransition(const AnimTransition& tr);

	// ---- 程序化强切（可选）----
	bool CrossFade(
		const std::string& stateName,
		float durationMs = 200.0f,
		AnimEaseCurve curve = AnimEaseCurve::SmoothStep,
		AnimTimePolicy timePolicy = AnimTimePolicy::Restart,
		bool canInterrupt = true,
		AnimFromPoseMode fromPoseMode = AnimFromPoseMode::StandardBlend
	)
	{
		if (!graph) return false;
		const int32_t targetIdx = graph->FindStateIndex(stateName);
		if (targetIdx < 0) return false;
		const uint32_t to = static_cast<uint32_t>(targetIdx);
		const uint32_t activeIdx = runtime.transition.active ? runtime.transition.toState : runtime.currentState;
		if (to == activeIdx && timePolicy != AnimTimePolicy::Restart)
			return false;

		AnimTransition tr;
		tr.from = activeIdx;
		tr.to = to;
		tr.durationMs = durationMs;
		tr.curve = curve;
		tr.fromPoseMode = fromPoseMode;
		tr.timePolicy = timePolicy;
		tr.canInterrupt = canInterrupt;
		BeginTransition(tr);
		return true;
	}

private:
	void CloneFrom(const AnimationController& other)
	{
		skeletonGuid = other.skeletonGuid;
		graphGuid = other.graphGuid;
		skeleton = other.skeleton;
		graph = other.graph;
		clips = other.clips;
		runtime.Reset(graph.get());
	}
};

HY_DECLARE_ECS_TYPE(AnimationController, "hy.engine.component.AnimationController");
