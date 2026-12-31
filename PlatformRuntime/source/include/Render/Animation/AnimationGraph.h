#pragma once

#include "EngineExport.h"
#include "CommonData/AssetGUIDDef.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum class AnimParamType : uint32_t
{
	Float = 0,
	Bool = 1,
	Int = 2,
	Trigger = 3,
};

struct HY_ENGINE_API AnimationGraphParam
{
	std::string name;
	AnimParamType type = AnimParamType::Float;
	float defaultValue = 0.0f;
};

enum class AnimConditionOp : uint32_t
{
	Less = 0,
	LessOrEqual = 1,
	Greater = 2,
	GreaterOrEqual = 3,
	Equal = 4,
	NotEqual = 5,
	Triggered = 6,
};

struct HY_ENGINE_API AnimCondition
{
	std::string paramName;
	AnimConditionOp op = AnimConditionOp::Triggered;
	float threshold = 0.0f;

	// 运行时缓存：由 AnimationGraph::ResolveIndices() 填充，不参与序列化。
	int32_t paramIndex = -1;
};

enum class AnimEaseCurve : uint32_t
{
	Linear = 0,
	SmoothStep = 1,
};

enum class AnimFromPoseMode : uint32_t
{
	Freeze = 0,        // 冻结源姿态，按 EaseCurve 权重 crossfade（只采样目标一路）
	Inertial = 1,      // 惯性化：继承末姿态与末速度，相对偏移平滑衰减（只采样目标一路）
	StandardBlend = 2, // 标准交叉混合：源与目标同时推进，按 EaseCurve 权重插值（采样两路）
};

enum class AnimTimePolicy : uint32_t
{
	Resume = 0,
	Restart = 1,
	PhaseAlign = 2,
};

struct HY_ENGINE_API AnimStateNode
{
	std::string name;
	AssetGUID clipGuid;
	float speed = 1.0f;
	int loopCount = 0; // 0 = 无限循环；>0 = 播放指定次数（播完停在最后一帧）

	// 编辑器节点图中的画布位置（随图资产 JSON 一起持久化，运行时求值忽略）
	float editorPosX = 0.0f;
	float editorPosY = 0.0f;
};

struct HY_ENGINE_API AnimTransition
{
	uint32_t from = 0;
	uint32_t to = 0;
	std::vector<AnimCondition> conditions;

	bool hasExitTime = false;
	float exitTime = 0.9f; // 归一化播放进度 [0, 1]（loopCount > 0 时按总时长算）

	float durationMs = 200.0f;
	AnimEaseCurve curve = AnimEaseCurve::SmoothStep;
	AnimFromPoseMode fromPoseMode = AnimFromPoseMode::StandardBlend;
	AnimTimePolicy timePolicy = AnimTimePolicy::Restart;
	bool canInterrupt = true;
	int priority = 0; // 数值越大越优先
};

struct HY_ENGINE_API AnimationGraph
{
	std::vector<AnimationGraphParam> params;
	std::vector<AnimStateNode> states;
	std::vector<AnimTransition> transitions;
	uint32_t defaultState = 0;

	// 运行时快速查找表，由 ResolveIndices() 构建，不序列化。
	std::unordered_map<std::string, int32_t> paramIndexMap;
	std::unordered_map<std::string, int32_t> stateIndexMap;

	void ResolveIndices()
	{
		paramIndexMap.clear();
		stateIndexMap.clear();
		for (std::size_t i = 0; i < params.size(); ++i)
			paramIndexMap[params[i].name] = static_cast<int32_t>(i);
		for (std::size_t i = 0; i < states.size(); ++i)
			stateIndexMap[states[i].name] = static_cast<int32_t>(i);

		for (auto& tr : transitions)
		{
			for (auto& cond : tr.conditions)
			{
				auto it = paramIndexMap.find(cond.paramName);
				cond.paramIndex = (it != paramIndexMap.end()) ? it->second : -1;
			}
		}

		if (defaultState >= states.size())
			defaultState = 0;
	}

	int32_t FindParamIndex(const std::string& name) const
	{
		auto it = paramIndexMap.find(name);
		if (it != paramIndexMap.end())
			return it->second;
		for (std::size_t i = 0; i < params.size(); ++i)
		{
			if (params[i].name == name)
				return static_cast<int32_t>(i);
		}
		return -1;
	}

	int32_t FindStateIndex(const std::string& name) const
	{
		auto it = stateIndexMap.find(name);
		if (it != stateIndexMap.end())
			return it->second;
		for (std::size_t i = 0; i < states.size(); ++i)
		{
			if (states[i].name == name)
				return static_cast<int32_t>(i);
		}
		return -1;
	}
};
