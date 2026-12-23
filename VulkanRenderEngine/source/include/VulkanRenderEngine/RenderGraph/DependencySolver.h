#pragma once

#include "EngineExport.h"
#include "RenderGraphContext.h"
#include "PassNode.h"
#include <vector>
#include <unordered_map>
#include <queue>
#include <algorithm>
#include <climits>
#include <iostream>

namespace RenderGraph
{

	struct ResourceUsage
	{
		int firstBatch = INT_MAX;
		int lastBatch = -1;
		bool isWritten = false;
		bool isRead = false;
	};

	class HY_ENGINE_API DependencySolver
	{
	public:
		static std::vector<PassNode*> SortPasses(std::vector<PassNode*>& passes);
		static std::unordered_map<RenderGraphResource, ResourceUsage> CalculateLifetimes(const std::vector<PassNode*>& sortedPasses);

		static void PrintLifecycles(const std::string& name, const std::unordered_map<RenderGraphResource, ResourceUsage>& usageMap);
		static void PrintPasses(const std::string& name, const std::vector<PassNode*>& sortedPasses);
	};
}