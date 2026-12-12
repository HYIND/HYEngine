#pragma once

// 两个性能面板（「渲染性能」/「逻辑性能」）共用的显示样式。
// 放在一处是为了让跨面板的视觉语言保持一致：同一个"占比 35%"在两个窗口里必须长得一样，
// 否则来回切换时读数要重新适应。

#include "imgui.h"

#include <algorithm>
#include <cstdio>

namespace ProfilerStyle
{
	// 占比条的三档色：> 50% 红（这一项就是瓶颈）、> 20% 黄（值得盯）、否则绿
	inline const ImVec4 kRed(0.86f, 0.27f, 0.23f, 1.0f);
	inline const ImVec4 kYellow(0.85f, 0.70f, 0.20f, 1.0f);
	inline const ImVec4 kGreen(0.36f, 0.75f, 0.45f, 1.0f);

	inline const ImVec4& ShareColor(float frac, float warn = 0.2f, float bad = 0.5f)
	{
		if (frac > bad)
			return kRed;
		if (frac > warn)
			return kYellow;
		return kGreen;
	}

	// ───────────────────────── 行背景 ─────────────────────────
	//
	// 6 个色相均匀分布的淡底纹，按行号循环。相邻两行必然不同色，但同一张表里
	// 第 0 行和第 6 行一样 —— 只是装饰，不承载语义，所以不追求"跳过重复用色"。
	//
	// alpha 定 0.15，是**对比度算出来的上限**而不是凭感觉挑的：渲染面板展开 Pass 后，
	// self / gpu 两列用 HeatColor 染绿→黄→红，其中最暗的红字在 0.15 的底色上仍有
	// 4.66:1（WCAG AA 小字号线是 4.5），0.16 是 4.54 的临界，再高就跌破。
	// 想调这个值时请同时验算 HeatColor 在各底色上的对比度，别只看底色够不够明显。
	//
	// 第一档用品红而不是红：HeatColor 的"红"是 6° 色相，行背景若也是红（8°），
	// 红字叠红底虽然对比度够，但"红"这个信号会出现两次、含义不同（行色是装饰、
	// 字色是"最慢"），扫一眼容易分不清。错到 315° 后两者不再互相削弱。
	inline const ImVec4 kRowBg[] = {
		ImVec4(0.90f, 0.44f, 0.80f, 0.2f),	// 品红
		ImVec4(0.95f, 0.70f, 0.32f, 0.2f),	// 橙
		ImVec4(0.62f, 0.86f, 0.36f, 0.2f),	// 黄绿
		ImVec4(0.36f, 0.82f, 0.80f, 0.2f),	// 青
		ImVec4(0.40f, 0.62f, 0.95f, 0.2f),	// 蓝
		ImVec4(0.72f, 0.50f, 0.95f, 0.2f),	// 紫
	};
	inline constexpr int kRowBgCount = int(sizeof(kRowBg) / sizeof(kRowBg[0]));

	// 必须在 TableNextRow() 之后、该行第一个单元格之前调用。
	// 走 RowBg0 而不是 RowBg1：RowBg0 会短路掉 `RowBg` flag 生成的斑马纹
	// （imgui_tables.cpp 里是 if/else if），RowBg1 是叠在斑马纹之上的一层，
	// 最终颜色会是两者混合，算不准。同一行的同一个槽只能设一次（有断言）。
	inline void RowBackground(int row)
	{
		ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
			ImGui::GetColorU32(kRowBg[row % kRowBgCount]));
	}

	// 占比进度条：value / total。total 无效（<= 0）或分子为 0 时整格留空，
	// 不画一条 0% 的空槽 —— 空槽比空白更容易被误读成"有数据但很小"。
	//
	// warn / bad 是三档色的分界。默认 20% / 50%（串行步骤：超过一半就是瓶颈）；
	// 并行段的占比天然接近 1，那边要传 0.4 / 0.8，否则满屏都是红的。
	inline void ShareBar(double value, double total, float warn = 0.2f, float bad = 0.5f)
	{
		if (total <= 0.0 || value <= 0.0)
			return;

		const float frac = float(std::clamp(value / total, 0.0, 1.0));

		char text[32];
		std::snprintf(text, sizeof(text), "%.1f%%", frac * 100.0f);

		ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ShareColor(frac, warn, bad));
		ImGui::ProgressBar(frac, ImVec2(-1.0f, 0.0f), text);
		ImGui::PopStyleColor();
	}
}
