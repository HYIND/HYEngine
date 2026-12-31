#pragma once

#include "Render/Animation/AnimationGraph.h"
#include "nlohmann/json.hpp"

#include <string>

// AnimationGraph 资产的唯一 JSON 编解码入口。
// 资产文件（.meta）存储格式：
// {
//   "version": 1,
//   "defaultState": 0,
//   "params": [ { "name": "Speed", "type": "Float", "default": 0.0 }, ... ],
//   "states": [
//     {
//       "name": "Idle",
//       "clipGuid": "...",
//       "speed": 1.0,
//       "loopCount": 0,
//       "editorPos": [120.0, 80.0]
//     }, ...
//   ],
//   "transitions": [
//     {
//       "from": 0,
//       "to": 1,
//       "conditions": [ { "param": "Speed", "op": "Greater", "threshold": 0.1 } ],
//       "hasExitTime": false,
//       "exitTime": 0.9,
//       "durationMs": 200.0,
//       "curve": "SmoothStep",
//       "fromPoseMode": "StandardBlend",
//       "timePolicy": "Restart",
//       "canInterrupt": true,
//       "priority": 0
//     }, ...
//   ]
// }
namespace NAnimationGraphCodec
{
	using Json = nlohmann::json;

	inline const char* ParamTypeToString(AnimParamType t)
	{
		switch (t)
		{
		case AnimParamType::Float: return "Float";
		case AnimParamType::Bool: return "Bool";
		case AnimParamType::Int: return "Int";
		case AnimParamType::Trigger: return "Trigger";
		}
		return "Float";
	}

	inline AnimParamType ParamTypeFromString(const std::string& s)
	{
		if (s == "Bool") return AnimParamType::Bool;
		if (s == "Int") return AnimParamType::Int;
		if (s == "Trigger") return AnimParamType::Trigger;
		return AnimParamType::Float;
	}

	inline const char* ConditionOpToString(AnimConditionOp op)
	{
		switch (op)
		{
		case AnimConditionOp::Less: return "Less";
		case AnimConditionOp::LessOrEqual: return "LessOrEqual";
		case AnimConditionOp::Greater: return "Greater";
		case AnimConditionOp::GreaterOrEqual: return "GreaterOrEqual";
		case AnimConditionOp::Equal: return "Equal";
		case AnimConditionOp::NotEqual: return "NotEqual";
		case AnimConditionOp::Triggered: return "Triggered";
		}
		return "Triggered";
	}

	inline AnimConditionOp ConditionOpFromString(const std::string& s)
	{
		if (s == "Less") return AnimConditionOp::Less;
		if (s == "LessOrEqual") return AnimConditionOp::LessOrEqual;
		if (s == "Greater") return AnimConditionOp::Greater;
		if (s == "GreaterOrEqual") return AnimConditionOp::GreaterOrEqual;
		if (s == "Equal") return AnimConditionOp::Equal;
		if (s == "NotEqual") return AnimConditionOp::NotEqual;
		return AnimConditionOp::Triggered;
	}

	inline const char* EaseCurveToString(AnimEaseCurve c)
	{
		switch (c)
		{
		case AnimEaseCurve::Linear: return "Linear";
		case AnimEaseCurve::SmoothStep: return "SmoothStep";
		}
		return "SmoothStep";
	}

	inline AnimEaseCurve EaseCurveFromString(const std::string& s)
	{
		if (s == "Linear") return AnimEaseCurve::Linear;
		return AnimEaseCurve::SmoothStep;
	}

	inline const char* FromPoseModeToString(AnimFromPoseMode m)
	{
		switch (m)
		{
		case AnimFromPoseMode::Freeze: return "Freeze";
		case AnimFromPoseMode::Inertial: return "Inertial";
		case AnimFromPoseMode::StandardBlend: return "StandardBlend";
		}
		return "StandardBlend";
	}

	inline AnimFromPoseMode FromPoseModeFromString(const std::string& s)
	{
		if (s == "Freeze") return AnimFromPoseMode::Freeze;
		if (s == "Inertial") return AnimFromPoseMode::Inertial;
		return AnimFromPoseMode::StandardBlend;
	}

	inline const char* TimePolicyToString(AnimTimePolicy p)
	{
		switch (p)
		{
		case AnimTimePolicy::Resume: return "Resume";
		case AnimTimePolicy::Restart: return "Restart";
		case AnimTimePolicy::PhaseAlign: return "PhaseAlign";
		}
		return "Restart";
	}

	inline AnimTimePolicy TimePolicyFromString(const std::string& s)
	{
		if (s == "Resume") return AnimTimePolicy::Resume;
		if (s == "PhaseAlign") return AnimTimePolicy::PhaseAlign;
		return AnimTimePolicy::Restart;
	}

	inline Json Encode(const AnimationGraph& graph)
	{
		Json params = Json::array();
		for (const auto& p : graph.params)
		{
			params.push_back(Json{
				{ "name", p.name },
				{ "type", ParamTypeToString(p.type) },
				{ "default", p.defaultValue }
			});
		}

		Json states = Json::array();
		for (const auto& s : graph.states)
		{
			states.push_back(Json{
				{ "name", s.name },
				{ "clipGuid", s.clipGuid },
				{ "speed", s.speed },
				{ "loopCount", s.loopCount },
				{ "editorPos", Json::array({ s.editorPosX, s.editorPosY }) }
			});
		}

		Json transitions = Json::array();
		for (const auto& tr : graph.transitions)
		{
			Json conditions = Json::array();
			for (const auto& c : tr.conditions)
			{
				conditions.push_back(Json{
					{ "param", c.paramName },
					{ "op", ConditionOpToString(c.op) },
					{ "threshold", c.threshold }
				});
			}

			transitions.push_back(Json{
				{ "from", tr.from },
				{ "to", tr.to },
				{ "conditions", std::move(conditions) },
				{ "hasExitTime", tr.hasExitTime },
				{ "exitTime", tr.exitTime },
				{ "durationMs", tr.durationMs },
				{ "curve", EaseCurveToString(tr.curve) },
				{ "fromPoseMode", FromPoseModeToString(tr.fromPoseMode) },
				{ "timePolicy", TimePolicyToString(tr.timePolicy) },
				{ "canInterrupt", tr.canInterrupt },
				{ "priority", tr.priority }
			});
		}

		return Json{
			{ "version", 1 },
			{ "defaultState", graph.defaultState },
			{ "params", std::move(params) },
			{ "states", std::move(states) },
			{ "transitions", std::move(transitions) }
		};
	}

	inline bool Decode(const Json& j, AnimationGraph& out)
	{
		if (!j.is_object())
			return false;

		AnimationGraph graph;
		graph.defaultState = j.value("defaultState", 0u);

		if (j.contains("params") && j["params"].is_array())
		{
			for (const auto& jp : j["params"])
			{
				if (!jp.is_object())
					continue;
				AnimationGraphParam p;
				p.name = jp.value("name", std::string());
				p.type = ParamTypeFromString(jp.value("type", std::string("Float")));
				p.defaultValue = jp.value("default", 0.0f);
				graph.params.push_back(std::move(p));
			}
		}

		if (j.contains("states") && j["states"].is_array())
		{
			for (const auto& js : j["states"])
			{
				if (!js.is_object())
					continue;
				AnimStateNode s;
				s.name = js.value("name", std::string());
				s.clipGuid = js.value("clipGuid", std::string());
				s.speed = js.value("speed", 1.0f);
				s.loopCount = js.value("loopCount", 0);
				if (js.contains("editorPos") && js["editorPos"].is_array() && js["editorPos"].size() >= 2)
				{
					s.editorPosX = js["editorPos"][0].get<float>();
					s.editorPosY = js["editorPos"][1].get<float>();
				}
				graph.states.push_back(std::move(s));
			}
		}

		if (j.contains("transitions") && j["transitions"].is_array())
		{
			for (const auto& jt : j["transitions"])
			{
				if (!jt.is_object())
					continue;
				AnimTransition tr;
				tr.from = jt.value("from", 0u);
				tr.to = jt.value("to", 0u);
				tr.hasExitTime = jt.value("hasExitTime", false);
				tr.exitTime = jt.value("exitTime", 0.9f);
				tr.durationMs = jt.value("durationMs", 200.0f);
				tr.curve = EaseCurveFromString(jt.value("curve", std::string("SmoothStep")));
				tr.fromPoseMode = FromPoseModeFromString(jt.value("fromPoseMode", std::string("StandardBlend")));
				tr.timePolicy = TimePolicyFromString(jt.value("timePolicy", std::string("Restart")));
				tr.canInterrupt = jt.value("canInterrupt", true);
				tr.priority = jt.value("priority", 0);

				if (jt.contains("conditions") && jt["conditions"].is_array())
				{
					for (const auto& jc : jt["conditions"])
					{
						if (!jc.is_object())
							continue;
						AnimCondition c;
						c.paramName = jc.value("param", std::string());
						c.op = ConditionOpFromString(jc.value("op", std::string("Triggered")));
						c.threshold = jc.value("threshold", 0.0f);
						tr.conditions.push_back(std::move(c));
					}
				}
				graph.transitions.push_back(std::move(tr));
			}
		}

		graph.ResolveIndices();
		out = std::move(graph);
		return true;
	}
}
