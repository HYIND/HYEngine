#include "ImguiLayout.h"

#include "Helper/FileIO.h"
#include "glm/gtc/type_ptr.hpp"
#include "CommonComponent.h"
#include "PropertiesHelper.h"
#include "DDGIEditor.h"
#include "ViewportIcons.h"
#include "PhysicsDebugView.h"
#include "PhysicsShapeFromModel.h"
#include "RenderProfilerPanel.h"
#include "LogicProfilerPanel.h"
#include "RenderOptionPanels.h"
#include "IconManager.h"
#include "Sprite2DEditor.h"
#include "TextAssetEditor.h"
#include "AssetThumbnails.h"
#include "MaterialPreview.h"
#include "ParticleEmitterEditor.h"
#include "AnimationGraphEditor.h"
#include "AudioAssetEditor.h"
#include "Render/Systems/RenderSystem.h"
#include "RenderEngine/Renderer3D.h"
#include "VulkanRenderEngine/General/EditorViewport.h"
#include "PlatformRuntimeComponents.h"
#include "SceneCodec/ComponentCodec.h"
#include <filesystem>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <array>
#include <future>
#include <vector>
#include <mutex>
#include <optional>
#include "glm/gtc/matrix_transform.hpp"
#include "Coroutine.h"
#include "EditorTags.h"
#include "Input/EngineInputContext.h"
#include "nlohmann/json.hpp"

#include <Windows.h>
#include <shellapi.h>
#include <shlwapi.h>

#pragma comment(lib, "shlwapi.lib")
#include <string>

namespace fs = std::filesystem;

namespace
{
	enum class CreateAssetKind { None, Material, Scene, Script, ParticleEmitter, AnimationGraph, UIDocument, UIStyle };
	static CreateAssetKind s_createAssetKind = CreateAssetKind::None;
	static bool s_showCreateAssetPopup = false;
	static bool s_requestCreateAssetPopup = false;
	static char s_createAssetName[256] = {};
	static std::string s_createAssetParentPath;
	static std::string s_createAssetError;


	// 新建文件夹
	bool        m_showNewFolderPopup = false;
	char        m_newFolderBuffer[256] = {};
	std::string m_newFolderParentPath;

	// 重命名
	bool        m_showRenamePopup = false;
	char        m_renameBuffer[256] = {};
	std::string m_renameTarget;
	std::string m_renameGuid;
	std::string m_renameError;
	bool        m_renameIsFolder = false;



	// ---------------- 资产浏览器：筛选 + 搜索（只作用于当前文件夹显示的项，两者取交集） ----------------

	constexpr int kAssetTypeCount = static_cast<int>(AssetType::MaxEnumLabel);

	const char* BrowserTypeLabel(AssetType type)
	{
		switch (type)
		{
		case AssetType::Texture: return "贴图";
		case AssetType::Sprite: return "精灵";
		case AssetType::AnimatedImage: return "动图";
		case AssetType::StaticModel: return "模型";
		case AssetType::StaticMesh: return "网格体";
		case AssetType::SkinnedModel: return "蒙皮模型";
		case AssetType::SkinnedMesh: return "蒙皮网格";
		case AssetType::Skeleton: return "骨骼";
		case AssetType::AnimationClip: return "动画片段";
		case AssetType::Material: return "材质";
		case AssetType::ParticleEmitter: return "粒子发射器";
		case AssetType::AnimationGraph: return "动画状态机";
		case AssetType::HdrEnvironment: return "HDR 环境";
		case AssetType::UiDocument: return "UI 文档";
		case AssetType::UiStyle: return "UI 样式";
		case AssetType::Scene: return "场景";
		case AssetType::Script: return "脚本";
		case AssetType::Audio: return "音频";
		default: return "未知类型";
		}
	}

	struct BrowserFilterGroup
	{
		const char* name;
		std::vector<AssetType> types;
	};

	const std::vector<BrowserFilterGroup>& BrowserFilterGroups()
	{
		static const std::vector<BrowserFilterGroup> groups = {
			{ "图像", { AssetType::Texture, AssetType::Sprite, AssetType::AnimatedImage } },
			{ "3D", { AssetType::StaticModel, AssetType::StaticMesh, AssetType::SkinnedModel, AssetType::SkinnedMesh,
				AssetType::Skeleton, AssetType::AnimationClip, AssetType::AnimationGraph, AssetType::Material, AssetType::ParticleEmitter, AssetType::HdrEnvironment } },
			{ "UI", { AssetType::UiDocument, AssetType::UiStyle } },
			{ "其他", { AssetType::Scene, AssetType::Script, AssetType::Audio, AssetType::Unknown } },
		};
		return groups;
	}

	struct BrowserFilterState
	{
		bool folders = true;
		bool nonAsset = false;
		bool types[kAssetTypeCount] = {};
		char search[256] = {};
		bool popupWasOpen = false;		// 上一帧气泡是否开着
		bool clickOnlyCloses = false;	// 按下按钮时气泡开着：这次点击只用来关它，不再重新打开

		BrowserFilterState() { Reset(); }

		// 默认：显示文件夹和所有资产类型，不显示非资产文件
		void Reset()
		{
			folders = true;
			nonAsset = false;
			for (bool& value : types)
				value = true;
		}
		void SelectAll()
		{
			folders = true;
			nonAsset = true;
			for (bool& value : types)
				value = true;
		}
		void Invert()
		{
			folders = !folders;
			nonAsset = !nonAsset;
			for (bool& value : types)
				value = !value;
		}
		// 和默认状态不同的开关个数（显示在按钮上）
		int ChangedCount() const
		{
			int count = (folders ? 0 : 1) + (nonAsset ? 1 : 0);
			for (bool value : types)
				count += value ? 0 : 1;
			return count;
		}
		bool& TypeFlag(AssetType type)
		{
			int index = static_cast<int>(type);
			if (index < 0 || index >= kAssetTypeCount)
				index = 0;
			return types[index];
		}
	};

	BrowserFilterState& BrowserFilter()
	{
		static BrowserFilterState state;
		return state;
	}

	// 搜索词：按空格拆开，英文转小写；每个词都要出现在名字里
	std::vector<std::string> SplitSearchTerms(const char* text)
	{
		std::vector<std::string> terms;
		std::string current;
		for (const char* p = text; p && *p; ++p)
		{
			const unsigned char c = static_cast<unsigned char>(*p);
			if (c == ' ' || c == '\t')
			{
				if (!current.empty())
					terms.push_back(std::move(current));
				current.clear();
			}
			else
				current.push_back(c < 128 ? static_cast<char>(std::tolower(c)) : static_cast<char>(c));
		}
		if (!current.empty())
			terms.push_back(std::move(current));
		return terms;
	}

	bool MatchSearchTerms(const std::string& name, const std::vector<std::string>& terms)
	{
		if (terms.empty())
			return true;
		std::string lower(name);
		for (char& c : lower)
		{
			const unsigned char u = static_cast<unsigned char>(c);
			if (u < 128)
				c = static_cast<char>(std::tolower(u));
		}
		for (const auto& term : terms)
		{
			if (lower.find(term) == std::string::npos)
				return false;
		}
		return true;
	}

	bool PassBrowserFilter(BrowserFilterState& filter, bool isFolder, bool isAsset, AssetType type)
	{
		if (isFolder)
			return filter.folders;
		if (!isAsset)
			return filter.nonAsset;
		return filter.TypeFlag(type);
	}

	// 带"混合"状态的组开关：全开时勾上、全关时不勾、部分开时显示混合；点一下在"全开 / 全关"之间切
	void GroupCheckbox(const char* label, BrowserFilterState& filter, const std::vector<AssetType>& types)
	{
		int on = 0;
		for (AssetType type : types)
			on += filter.TypeFlag(type) ? 1 : 0;
		bool all = on == static_cast<int>(types.size());
		const bool mixed = on > 0 && !all;
		if (mixed)
			ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
		if (ImGui::Checkbox(label, &all))
		{
			for (AssetType type : types)
				filter.TypeFlag(type) = all;
		}
		if (mixed)
			ImGui::PopItemFlag();
	}

	void DrawBrowserFilterBar(BrowserFilterState& filter, size_t shown, size_t total)
	{
		const char* popupId = "##AssetBrowserFilterPopup";
		const int changed = filter.ChangedCount();

		// ---- 筛选按钮（右侧画一个小三角，字体里没有箭头字符）----
		if (changed > 0)
			ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
		const std::string label = changed > 0 ? std::format("筛选 ({})     ##AssetFilterButton", changed) : std::string("筛选     ##AssetFilterButton");
		const bool clicked = ImGui::Button(label.c_str());
		if (changed > 0)
			ImGui::PopStyleColor();
		const ImVec2 buttonMin = ImGui::GetItemRectMin();
		const ImVec2 buttonMax = ImGui::GetItemRectMax();
		if (ImGui::IsItemActivated())
			filter.clickOnlyCloses = filter.popupWasOpen;	// 点气泡外面会先把它关掉，所以要看按下这一刻之前它开没开
		if (clicked && !filter.clickOnlyCloses)
			ImGui::OpenPopup(popupId);
		if (ImGui::IsItemHovered() && !filter.popupWasOpen)
		{
			if (changed > 0)
				ImGui::SetTooltip("按类型筛选当前文件夹的内容（%d 项和默认不同）", changed);
			else
				ImGui::SetTooltip("按类型筛选当前文件夹的内容");
		}
		{
			const float h = buttonMax.y - buttonMin.y;
			const ImVec2 c(buttonMax.x - h * 0.5f, (buttonMin.y + buttonMax.y) * 0.5f + h * 0.04f);
			const float r = h * 0.16f;
			ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(c.x - r, c.y - r * 0.55f), ImVec2(c.x + r, c.y - r * 0.55f),
				ImVec2(c.x, c.y + r * 0.65f), ImGui::GetColorU32(ImGuiCol_Text));
		}

		// ---- 搜索栏 ----
		ImGui::SameLine();
		const std::string countText = std::format("显示 {} / {}", shown, total);
		const float countWidth = ImGui::CalcTextSize(countText.c_str()).x;
		const float clearWidth = filter.search[0] ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x : 0.0f;
		const float searchWidth = std::max(80.0f, ImGui::GetContentRegionAvail().x - countWidth - clearWidth - ImGui::GetStyle().ItemSpacing.x * 2.0f);
		ImGui::SetNextItemWidth(searchWidth);
		ImGui::InputTextWithHint("##AssetBrowserSearch", "搜索当前文件夹（空格分隔多个词）", filter.search, sizeof(filter.search));
		if (filter.search[0])
		{
			ImGui::SameLine();
			if (ImGui::Button("×##AssetBrowserClearSearch", ImVec2(ImGui::GetFrameHeight(), 0.0f)))
				filter.search[0] = '\0';
		}
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("%s", countText.c_str());

		// ---- 筛选气泡：带一个指向按钮的小三角；点外面 / 再点按钮 / Esc 关闭 ----
		// 面板里不用表格：嵌套表格放在自动适应大小的弹窗里，列宽会被算成 0，选项全被裁掉。
		// 改成按固定列宽手动排，面板尺寸可以在画之前算出来，摆放不依赖上一帧量到的大小
		const ImGuiStyle& style = ImGui::GetStyle();
		auto checkboxWidth = [&style](const char* text)
			{
				return ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(text, nullptr, true).x;
			};
		const char* fileRowLabel = "文件";
		float groupColumnWidth = ImGui::CalcTextSize(fileRowLabel).x;
		float cellWidth = std::max(checkboxWidth("文件夹"), checkboxWidth("非资产文件"));
		for (const auto& group : BrowserFilterGroups())
		{
			groupColumnWidth = std::max(groupColumnWidth, checkboxWidth(group.name));
			for (AssetType type : group.types)
				cellWidth = std::max(cellWidth, checkboxWidth(BrowserTypeLabel(type)));
		}
		groupColumnWidth += style.ItemSpacing.x * 2.0f;
		cellWidth += style.ItemSpacing.x;
		const float headerWidth = ImGui::CalcTextSize("全选").x + ImGui::CalcTextSize("反选").x + ImGui::CalcTextSize("重置").x
			+ style.FramePadding.x * 6.0f + style.ItemSpacing.x * 2.0f;

		// 可用区域：资产浏览器窗口（优先）和编辑器主窗口
		const float margin = 4.0f;
		const ImVec2 hostPos = ImGui::GetWindowPos();
		const ImVec2 hostSize = ImGui::GetWindowSize();
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const ImVec2 screenMin(viewport->WorkPos.x + margin, viewport->WorkPos.y + margin);
		const ImVec2 screenMax(viewport->WorkPos.x + viewport->WorkSize.x - margin, viewport->WorkPos.y + viewport->WorkSize.y - margin);
		const float hostLeft = std::max(hostPos.x + margin, screenMin.x);
		const float hostRight = std::min(hostPos.x + hostSize.x - margin, screenMax.x);
		const float hostTop = std::max(hostPos.y + margin, screenMin.y);
		const float hostBottom = std::min(hostPos.y + hostSize.y - margin, screenMax.y);

		auto panelWidth = [&](int columns)
			{
				return std::max(headerWidth, groupColumnWidth + cellWidth * static_cast<float>(columns) - style.ItemSpacing.x)
					+ style.WindowPadding.x * 2.0f + style.ItemSpacing.x;
			};
		// 每行放几个类型：优先 4 个，资产浏览器窗口太窄就减少，最少 1 个
		int columns = 4;
		while (columns > 1 && panelWidth(columns) > hostRight - hostLeft)
			--columns;
		auto rowsOf = [columns](size_t count) { return std::max(1, static_cast<int>((count + columns - 1) / columns)); };

		int lines = 1 + rowsOf(2);	// 按钮行 + 文件行
		for (const auto& group : BrowserFilterGroups())
			lines += rowsOf(group.types.size());
		const int separators = 2;
		const float frameHeight = ImGui::GetFrameHeight();
		const float contentHeight = lines * frameHeight + (lines - 1) * style.ItemSpacing.y
			+ separators * (style.ItemSpacing.y + 1.0f) + style.WindowPadding.y * 2.0f + style.ItemSpacing.y;
		float width = panelWidth(columns);

		// 上下：先看资产浏览器窗口里放不放得下（下方优先），再看主窗口里；都不行放空间大的一边、限制高度（可以滚动）
		const float arrowHeight = 7.0f;
		const float belowY = buttonMax.y + arrowHeight;
		const float aboveBottom = buttonMin.y - arrowHeight;
		bool placeBelow = true;
		if (belowY + contentHeight <= hostBottom)
			placeBelow = true;
		else if (aboveBottom - contentHeight >= hostTop)
			placeBelow = false;
		else if (belowY + contentHeight <= screenMax.y)
			placeBelow = true;
		else if (aboveBottom - contentHeight >= screenMin.y)
			placeBelow = false;
		else
			placeBelow = (screenMax.y - belowY) >= (aboveBottom - screenMin.y);

		const float maxHeight = std::max(frameHeight * 3.0f, placeBelow ? screenMax.y - belowY : aboveBottom - screenMin.y);
		const float height = std::min(contentHeight, maxHeight);
		if (height < contentHeight)
			width += style.ScrollbarSize;	// 要滚动时给竖向滚动条留出宽度，免得最右一列被挡
		const float y = placeBelow ? belowY : aboveBottom - height;

		// 左右：对齐按钮左边，夹在资产浏览器窗口里（比窗口还宽时只夹在主窗口里）
		float x = buttonMin.x;
		if (hostRight - hostLeft >= width)
			x = std::clamp(x, hostLeft, hostRight - width);
		x = std::clamp(x, screenMin.x, std::max(screenMin.x, screenMax.x - width));

		// 尺寸显式给定（弹窗自动适应大小时，API 设过的轴以设的为准），位置和尺寸当帧就是对的
		ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
		bool open = false;
		if (ImGui::BeginPopup(popupId))
		{
			open = true;
			if (ImGui::IsKeyPressed(ImGuiKey_Escape))
				ImGui::CloseCurrentPopup();

			if (ImGui::Button("全选"))
				filter.SelectAll();
			ImGui::SameLine();
			if (ImGui::Button("反选"))
				filter.Invert();
			ImGui::SameLine();
			if (ImGui::Button("重置"))
				filter.Reset();
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("回到默认：显示文件夹和所有资产，不显示非资产文件");
			ImGui::Separator();

			// 每组一行（类型多了按列数换行）：左边组开关，右边这组的类型
			const float rowStartX = ImGui::GetCursorPosX();
			auto placeCell = [&](size_t index)
				{
					const int column = static_cast<int>(index % static_cast<size_t>(columns));
					if (column == 0 && index > 0)
						ImGui::SetCursorPosX(rowStartX + groupColumnWidth);	// 上一个选项已经换行
					else
						ImGui::SameLine(rowStartX + groupColumnWidth + cellWidth * static_cast<float>(column));
				};
			for (const auto& group : BrowserFilterGroups())
			{
				ImGui::PushID(group.name);
				GroupCheckbox(group.name, filter, group.types);
				for (size_t i = 0; i < group.types.size(); ++i)
				{
					placeCell(i);
					ImGui::Checkbox(BrowserTypeLabel(group.types[i]), &filter.TypeFlag(group.types[i]));
				}
				ImGui::PopID();
			}

			ImGui::Separator();
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("%s", fileRowLabel);
			placeCell(0);
			ImGui::Checkbox("文件夹", &filter.folders);
			placeCell(1);
			ImGui::Checkbox("非资产文件", &filter.nonAsset);
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("没有登记成资产的文件：原始图片、fbx / obj、没登记的 .meta 等");

			// 指向按钮的小三角（画在气泡窗口外面，用前景层）：气泡在下方时画在上边缘、尖朝上；在上方时画在下边缘、尖朝下
			const ImVec2 popupPos = ImGui::GetWindowPos();
			const ImVec2 popupSize = ImGui::GetWindowSize();
			const float rounding = style.PopupRounding;
			const float tipMin = popupPos.x + rounding + arrowHeight + 2.0f;
			const float tipMax = std::max(tipMin, popupPos.x + popupSize.x - rounding - arrowHeight - 2.0f);
			const float tipX = std::clamp((buttonMin.x + buttonMax.x) * 0.5f, tipMin, tipMax);
			const float edgeY = placeBelow ? popupPos.y + 1.0f : popupPos.y + popupSize.y - 1.0f;
			const ImVec2 tip(tipX, placeBelow ? popupPos.y - arrowHeight + 1.0f : popupPos.y + popupSize.y + arrowHeight - 1.0f);
			const ImVec2 left(tipX - arrowHeight, edgeY);
			const ImVec2 right(tipX + arrowHeight, edgeY);
			ImDrawList* foreground = ImGui::GetForegroundDrawList();
			foreground->AddTriangleFilled(left, right, tip, ImGui::GetColorU32(ImGuiCol_PopupBg));
			foreground->AddLine(left, tip, ImGui::GetColorU32(ImGuiCol_Border));
			foreground->AddLine(tip, right, ImGui::GetColorU32(ImGuiCol_Border));

			ImGui::EndPopup();
		}
		filter.popupWasOpen = open;
	}


	std::string FindVSCodeCommand()
	{
		char buffer[MAX_PATH] = {};
		if (::SearchPathA(nullptr, "code.cmd", nullptr, MAX_PATH, buffer, nullptr) > 0)
			return std::string(buffer);

		char localAppData[MAX_PATH] = {};
		const DWORD localLength = ::GetEnvironmentVariableA("LOCALAPPDATA", localAppData, MAX_PATH);
		if (localLength > 0 && localLength < MAX_PATH)
		{
			const std::string candidate = std::string(localAppData) + "\\Programs\\Microsoft VS Code\\bin\\code.cmd";
			if (::GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
				return candidate;
		}

		char programFiles[MAX_PATH] = {};
		const DWORD programLength = ::GetEnvironmentVariableA("ProgramFiles", programFiles, MAX_PATH);
		if (programLength > 0 && programLength < MAX_PATH)
		{
			const std::string candidate = std::string(programFiles) + "\\Microsoft VS Code\\bin\\code.cmd";
			if (::GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
				return candidate;
		}

		return {};
	}
	bool RunDetached(const std::string& commandLine)
	{
		if (commandLine.empty())
			return false;

		std::vector<char> buffer(commandLine.begin(), commandLine.end());
		buffer.push_back('\0');

		STARTUPINFOA startupInfo{};
		startupInfo.cb = sizeof(startupInfo);
		PROCESS_INFORMATION processInfo{};

		if (!::CreateProcessA(nullptr, buffer.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
			nullptr, nullptr, &startupInfo, &processInfo))
			return false;

		::CloseHandle(processInfo.hThread);
		::CloseHandle(processInfo.hProcess);
		return true;
	}
	bool OpenWithVSCode(const std::string& filePath)
	{
		if (filePath.empty())
			return false;
		const std::string codeCommand = FindVSCodeCommand();
		if (codeCommand.empty())
			return false;

		// .cmd 必须经 cmd.exe 启动；路径里有空格，所以整体再加一层引号。
		const std::string commandLine = "cmd /c \"\"" + codeCommand + "\" \"" + filePath + "\"\"";
		return RunDetached(commandLine);
	}
	bool OpenWithNotePad(const std::string& filePath)
	{
		if (filePath.empty())
			return false;
		return RunDetached("notepad.exe \"" + filePath + "\"");
	}
	bool HasShellAssociation(const std::string& filePath)
	{
		const std::string extension = std::filesystem::path(filePath).extension().string();
		if (extension.empty())
			return false;

		const int wideLength = ::MultiByteToWideChar(CP_UTF8, 0, extension.c_str(), -1, nullptr, 0);
		if (wideLength <= 0)
			return false;

		std::wstring wideExtension(static_cast<size_t>(wideLength), L'\0');
		::MultiByteToWideChar(CP_UTF8, 0, extension.c_str(), -1, wideExtension.data(), wideLength);
		while (!wideExtension.empty() && wideExtension.back() == L'\0')
			wideExtension.pop_back();

		DWORD length = 0;
		HRESULT hr = ::AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, wideExtension.c_str(), nullptr, nullptr, &length);
		if (hr != S_FALSE || length <= 1)
			return false;

		std::wstring executable(static_cast<size_t>(length), L'\0');
		const HRESULT result = ::AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, wideExtension.c_str(), nullptr, executable.data(), &length);
		if (FAILED(result) || length <= 1)
			return false;

		if (_wcsicmp(std::filesystem::path(executable).filename().c_str(), L"OpenWith.exe") == 0)
			return false;

		return true;
	}
	bool OpenWithSystemDefault(const std::string& filePath)
	{
		if (filePath.empty())
			return false;

		const auto result = reinterpret_cast<INT_PTR>(
			::ShellExecuteA(nullptr, "open", filePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
		return result > 32;
	}

	bool IsCodeEditableAsset(AssetType type)
	{
		return type == AssetType::Script || type == AssetType::UiDocument || type == AssetType::UiStyle;
	}

	bool IsCodeEditableExtension(const std::string& extension)
	{
		std::string lower = extension;
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return lower == ".lua" || lower == ".ui" || lower == ".uistyle";
	}

	// 文件夹的"资产路径"：相对工程目录、正斜杠、UTF-8，例如 "UI/Textures"。
	// 文件用的是资产库里登记的 AssetMeta::path（见 DrawFile 的右键菜单）。不在工程目录里就返回空
	std::string ToProjectAssetPath(const fs::path& fullPath, const std::string& projectFolder)
	{
		if (projectFolder.empty() || fullPath.empty())
			return {};
		std::error_code ec;
		const fs::path root = fs::weakly_canonical(fs::path(projectFolder), ec);
		if (ec)
			return {};
		const fs::path relative = fullPath.lexically_relative(root);
		if (relative.empty() || relative == "." || *relative.begin() == "..")
			return {};
		const std::u8string u8 = relative.generic_u8string();
		return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
	}
}

void ImguiLayout::DrawFolderTree(const std::string& currentPathStr, const std::string& parentPathStr, const std::string& rootPathStr)
{
	fs::path currentPath(currentPathStr);
	fs::path parentPath(parentPathStr);
	fs::path rootPath(rootPathStr);

	if (!Tool::IsSubDirectory(currentPath, parentPath) || !Tool::IsSubDirectory(currentPath, rootPath))
		return;

	fs::path relativeParentPath = fs::relative(currentPath, parentPath);
	fs::path relativeRootPath = fs::relative(currentPath, rootPath);

	if (m_selectedFolder.empty())
		m_selectedFolder = ".";

	bool isSelected = (m_selectedFolder == relativeRootPath.string());

	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
		ImGuiTreeNodeFlags_OpenOnDoubleClick |
		ImGuiTreeNodeFlags_SpanAvailWidth;
	if (isSelected) {
		flags |= ImGuiTreeNodeFlags_Selected;
	}

	auto relativePathStr = relativeParentPath.string();
	if (relativeParentPath.string().empty() || relativeParentPath.string() == ".")
		relativePathStr = currentPath.filename().string();

	bool isSetOpen = Tool::IsSubDirectory(m_selectedFolder, relativeRootPath, rootPath) && m_selectedFolder != relativeRootPath.string();
	if (isSetOpen) ImGui::SetNextItemOpen(true);
	bool isExpanded = ImGui::TreeNodeEx(relativePathStr.c_str(), flags);

	if (ImGui::IsItemClicked()) {
		m_selectedFolder = relativeRootPath.string();
	}

	if (isSetOpen || isExpanded) {
		// 递归绘制子文件夹
		std::vector<std::string> folders;

		try {
			for (const auto& entry : fs::directory_iterator(currentPath)) {
				if (entry.is_directory()) {
					folders.push_back(entry.path().filename().string());
				}
			}
		}
		catch (...) {
			return;
		}

		std::sort(folders.begin(), folders.end());
		for (const auto& folder : folders) {
			std::filesystem::path childPath = currentPath / folder;
			DrawFolderTree(childPath.string(), currentPathStr, rootPathStr);
		}
		if (isExpanded)
			ImGui::TreePop();
	}
}
void ImguiLayout::DrawFolderContent(ProjectManager* projectManager, const std::string& currentPathStr)
{
	std::filesystem::path currentPath(currentPathStr);

	std::vector<std::string> folders;
	std::vector<std::string> files;

	try {
		for (const auto& entry : fs::directory_iterator(currentPath)) {
			std::string name = entry.path().filename().string();
			std::u8string utf8Name = entry.path().filename().u8string();
			std::string displayName(reinterpret_cast<const char*>(utf8Name.data()), utf8Name.size());
			if (entry.is_directory()) {
				folders.push_back(displayName);
			}
			else {
				files.push_back(displayName);
			}
		}
	}
	catch (...) {
		return;
	}

	std::unordered_map<std::string, AssetMeta> metas;
	if (Tool::IsSubDirectory(currentPath, projectManager->GetProjectFolderFullPath()))
	{
		fs::path relativeAssetFolderPath = fs::relative(currentPath, projectManager->GetProjectFolderFullPath());
		auto m = projectManager->GetAssetMetasInFolder(relativeAssetFolderPath.string());

		std::for_each(std::execution::seq, m.begin(), m.end(),
			[&](AssetMeta& meta) -> void {
				auto filename = fs::path(meta.path).filename().string();
				metas[filename] = std::move(meta);
			});
	}

	std::sort(folders.begin(), folders.end());
	std::sort(files.begin(), files.end(),
		[&](const std::string& file_a, const std::string& file_b) -> bool
		{
			auto it1 = metas.find(file_a);
			auto it2 = metas.find(file_b);
			bool isAsset_a = it1 != metas.end();
			bool isAsset_b = it2 != metas.end();

			if (isAsset_a != isAsset_b)
			{
				if (isAsset_a) return true;
				if (isAsset_b) return false;
			}
			else if (!isAsset_a)
			{
				return file_a < file_b;
			}
			else
			{
				return it1->second.type > it2->second.type;
			}
		}
	);

	struct Item {
		bool isFolder;
		bool isAssetFile;
		AssetMeta meta;
		AssetPath name;
	};
	std::vector<Item> items;
	items.resize(folders.size() + files.size());

	std::for_each(std::execution::par,
		std::views::enumerate(folders).begin(),
		std::views::enumerate(folders).end(),
		[&](const auto& pair) {
			const auto& [idx, folder] = pair;
			items[idx] = { true, false, {}, std::move(folder) };
		});

	std::for_each(std::execution::par,
		std::views::enumerate(files).begin(),
		std::views::enumerate(files).end(),
		[&](const auto& pair) {
			const auto& [idx, file] = pair;
			bool isAsset = metas.find(file) != metas.end();
			items[folders.size() + idx] = { false, isAsset, isAsset ? metas[file] : AssetMeta{}, std::move(file) };
		});

	// ---- 顶部：筛选 + 搜索。只在当前文件夹显示的项里过滤（不进子文件夹），筛选和搜索取交集 ----
	auto& browserFilter = BrowserFilter();
	const size_t totalItemCount = items.size();
	{
		const auto terms = SplitSearchTerms(browserFilter.search);
		std::erase_if(items, [&](const Item& item)
			{
				return !PassBrowserFilter(browserFilter, item.isFolder, item.isAssetFile, item.meta.type)
					|| !MatchSearchTerms(item.name, terms);
			});
	}
	DrawBrowserFilterBar(browserFilter, items.size(), totalItemCount);
	ImGui::Separator();

	// 下面的格子放进子窗口：滚动时顶部的筛选栏不跟着走
	ImGui::BeginChild("##FolderItems", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None);

	// 网格布局
	float iconSize = 80.0f;
	float padding = 8.f;
	float textHeight = ImGui::GetFontSize() * 2;
	float windowWidth = ImGui::GetContentRegionAvail().x;
	float rowHeight = iconSize + textHeight + padding;

	int columns = std::max(1, (int)(windowWidth / (iconSize + padding)));

	int totalItems = items.size();
	int totalRows = (totalItems + columns - 1) / columns;


	ImGui::Columns(columns, nullptr, false);

	auto* iconMgr = IconManager::Get();

	bool anyItemHovered = false;

	// ---- 用于删除/重命名等操作的延迟处理（避免在遍历时修改目录） ----
	std::string pendingDeletePath;   // 待删除的完整路径
	AssetGUID   pendingDeleteGuid;   // 若是资产，记录 guid
	bool        pendingDeleteIsAsset = false;
	std::string pendingDeleteName;   // 用于日志

	auto DrawFolder = [&](const Item& item) -> void
		{
			ImGui::PushID(item.name.c_str());

			ImVec2 iconPos = ImGui::GetCursorScreenPos();
			ImVec2 iconRect(iconSize, iconSize);

			ImGui::InvisibleButton("##icon_area", iconRect);

			ImDrawList* drawList = ImGui::GetWindowDrawList();
			ImTextureID folderIcon = iconMgr->GetFolderIcon();
			if (folderIcon != 0) {
				drawList->AddImage(
					folderIcon,
					ImVec2(iconPos.x + iconSize * 0.1, iconPos.y + iconSize * 0.1),
					ImVec2(iconPos.x + iconSize * 0.9, iconPos.y + iconSize * 0.9)
				);
			}

			bool isHovered = ImGui::IsItemHovered();
			bool isDbClicked = isHovered && ImGui::IsMouseDoubleClicked(0);
			bool isRightClicked = isHovered && ImGui::IsMouseClicked(1);

			if (isHovered)
			{
				anyItemHovered = true;
				drawList->AddRectFilled(iconPos, ImVec2(iconPos.x + iconSize, iconPos.y + iconSize),
					IM_COL32(70, 130, 200, 150));
			}

			auto fullFolderPath = fs::weakly_canonical(currentPath / item.name);

			if (isDbClicked)
			{
				fs::path relativeRootPath = fs::relative(fullFolderPath, fs::path(projectManager->GetProjectFolderFullPath()));
				m_selectedFolder = relativeRootPath.string();
			}

			if (isRightClicked) {
			}

			if (ImGui::BeginPopupContextItem("folder_context_menu"))
			{
				if (ImGui::MenuItem("打开")) {
					fs::path relativeRootPath = fs::relative(fullFolderPath, fs::path(projectManager->GetProjectFolderFullPath()));
					m_selectedFolder = relativeRootPath.string();
				}

				ImGui::Separator();

				if (ImGui::MenuItem("复制路径")) {
					ImGui::SetClipboardText(fullFolderPath.string().c_str());
				}
				{
					const std::string assetPath = projectManager->IsProjectOpen() ? ToProjectAssetPath(fullFolderPath, projectManager->GetProjectFolderFullPath()) : std::string();
					if (ImGui::MenuItem("复制资产路径", nullptr, false, !assetPath.empty()))
						ImGui::SetClipboardText(assetPath.c_str());
					if (!assetPath.empty() && ImGui::IsItemHovered())
						ImGui::SetTooltip("%s", assetPath.c_str());
				}
				if (ImGui::MenuItem("复制文件夹名")) {
					ImGui::SetClipboardText(item.name.c_str());
				}

				ImGui::Separator();

				if (ImGui::MenuItem("重命名")) {
					m_renameTarget = fullFolderPath.string();
					m_renameGuid.clear();
					m_renameError.clear();
					m_renameIsFolder = true;
					strncpy_s(m_renameBuffer, item.name.c_str(), sizeof(m_renameBuffer) - 1);
					m_showRenamePopup = true;
				}

				if (ImGui::MenuItem("删除文件夹")) {
					// 延迟删除，避免在遍历/绘制时修改目录
					pendingDeletePath = fullFolderPath.string();
					pendingDeleteIsAsset = false;
					pendingDeleteGuid.clear();
					pendingDeleteName = item.name;
				}

				ImGui::EndPopup();
			}

			ImVec2 textPos = ImGui::GetCursorScreenPos();
			ImVec2 textSize = ImGui::CalcTextSize(item.name.c_str(), nullptr, false, iconSize);
			drawList->AddText(
				ImGui::GetFont(),
				ImGui::GetFontSize(),
				textPos,
				ImGui::GetColorU32(ImGuiCol_Text),
				item.name.c_str(),
				nullptr,
				iconSize,
				nullptr
			);
			ImGui::Dummy(ImVec2(iconSize, textSize.y));

			ImGui::NextColumn();
			ImGui::PopID();
		};

	auto DrawFile = [&](const Item& item) -> void {
		bool isAssetFile = item.isAssetFile;
		AssetMeta meta = item.meta;

		auto fullFilePath = fs::weakly_canonical(currentPath / item.name);

		ImGui::PushID(item.name.c_str());

		ImVec2 iconPos = ImGui::GetCursorScreenPos();
		ImVec2 iconRect(iconSize, iconSize);

		ImGui::InvisibleButton("##icon_area", iconRect);

		ImTextureID fileIcon = isAssetFile ?
			iconMgr->GetIconByAssetType(meta.type)
			: iconMgr->GetIconByFilePath(item.name);

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		// 贴图 / 精灵 / 动图显示内容缩略图（动图会动）。缩略图是独立模块、后台生成，不加载资产；
		// 还没生成好、生成失败或关掉了缩略图时退回类型图标
		Render2D::SpriteFrame thumbnail;
		if (isAssetFile && AssetThumbnails::IsSupported(meta.type)
			&& ImGui::IsRectVisible(iconPos, ImVec2(iconPos.x + iconSize, iconPos.y + iconSize)))	// 只给视野里的格子请求
			thumbnail = AssetThumbnails::Get(projectManager, meta, Sprite2DEditor::EditorTimeMs());
		if (thumbnail.IsValid())
		{
			Sprite2DEditor::DrawFrameInRect(drawList, thumbnail,
				ImVec2(iconPos.x + iconSize * 0.1f, iconPos.y + iconSize * 0.1f),
				ImVec2(iconPos.x + iconSize * 0.9f, iconPos.y + iconSize * 0.9f));
		}
		else if (fileIcon != 0) {
			drawList->AddImage(
				fileIcon,
				ImVec2(iconPos.x + iconSize * 0.1, iconPos.y + iconSize * 0.1),
				ImVec2(iconPos.x + iconSize * 0.9, iconPos.y + iconSize * 0.9)
			);
		}

		bool isHovered = ImGui::IsItemHovered();
		bool isDbClicked = isHovered && ImGui::IsMouseDoubleClicked(0);
		bool isRightClicked = isHovered && ImGui::IsMouseClicked(1);

		if (isHovered)
		{
			anyItemHovered = true;
			drawList->AddRectFilled(iconPos, ImVec2(iconPos.x + iconSize, iconPos.y + iconSize),
				IM_COL32(70, 130, 200, 150));
			if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None))
			{
				if (isAssetFile)
				{
					AssetGUID str = meta.guid;
					ImGui::SetDragDropPayload("ASSET_GUID", str.c_str(), str.size() + 1);
				}
				else
				{
					std::string str = fullFilePath.string();
					ImGui::SetDragDropPayload("ASSET_FILE", str.c_str(), str.size() + 1);
				}

				ImGui::Image(fileIcon, ImVec2(iconSize * 0.8, iconSize * 0.8));
				ImGui::Text("%s", item.name.c_str());
				ImGui::EndDragDropSource();
			}
		}

		auto OpenFile = [projectManager](AssetMeta* meta, const fs::path& fullFilePath)
			{
				bool isAssetFile = meta != nullptr;
				if (isAssetFile && meta->type == AssetType::Scene)
				{
					// 切换场景：统一走 RequestOpenScene（运行态先停、切换前询问是否保存当前场景）
					ImguiLayout::RequestOpenScene(projectManager, meta->guid);
					return;
				}
				if (isAssetFile && meta->type == AssetType::Audio)
				{
					AudioAssetEditor::Open(meta->guid);
					return;
				}
				if (isAssetFile && meta->type == AssetType::Material)
				{
					ImguiLayout::OpenMaterialEditor(meta->guid);
					return;
				}
				if (isAssetFile && meta->type == AssetType::ParticleEmitter)
				{
					ParticleEmitterEditor::Open(meta->guid);
					return;
				}
				if (isAssetFile && meta->type == AssetType::AnimationGraph)
				{
					AnimationGraphEditor::Open(meta->guid);
					return;
				}
				if (isAssetFile && meta->type == AssetType::Sprite)
				{
					Sprite2DEditor::OpenSpriteEditor(meta->guid);
					return;
				}
				if (isAssetFile && meta->type == AssetType::AnimatedImage)
				{
					Sprite2DEditor::OpenAnimatedImageViewer(meta->guid);
					return;
				}

				if (fullFilePath.empty())
					return;

				// .ui / .uistyle / .lua：用内置文本编辑器打开（VS Code、记事本、系统默认程序在右键菜单里）
				// 调用方总是传 &meta（不是资产时 type 为 Unknown），所以按类型或扩展名任一命中都算
				const std::string itemExtension = fullFilePath.extension().string();
				const bool codeEditable = (isAssetFile && IsCodeEditableAsset(meta->type)) || IsCodeEditableExtension(itemExtension);
				if (codeEditable)
				{
					TextAssetEditor::Open(fullFilePath);
					return;
				}

				auto strPath = fullFilePath.string();
				OpenWithSystemDefault(strPath);
			};

		if (isDbClicked)
		{
			OpenFile(&meta, fullFilePath);
		}

		if (isRightClicked) {
		}

		if (ImGui::BeginPopupContextItem("file_context_menu"))
		{
			if (!fullFilePath.empty())
			{
				const std::string itemExtension = fullFilePath.extension().string();
				const bool codeEditable = (isAssetFile && IsCodeEditableAsset(meta.type)) || IsCodeEditableExtension(itemExtension);

				// 顺序：内置打开 > 指定程序（VS Code、记事本） > 系统默认程序
				if (ImGui::MenuItem("打开"))
				{
					OpenFile(&meta, fullFilePath);
				}
				if (codeEditable)
				{
					if (ImGui::MenuItem("用 VS Code 打开"))
					{
						OpenWithVSCode(fullFilePath.string());
					}
					if (ImGui::MenuItem("用记事本打开"))
					{
						OpenWithNotePad(fullFilePath.string());
					}
					if (ImGui::MenuItem("用系统默认程序打开", nullptr, false, HasShellAssociation(fullFilePath.string())))
					{
						OpenWithSystemDefault(fullFilePath.string());
					}
				}
			}
			else if (ImGui::MenuItem("打开"))
			{
				OpenFile(&meta, fullFilePath);
			}

			// 非资产文件：原地导入。弹窗里的源路径和导入路径默认都是这个文件本身，类型/配置沿用弹窗那一套
			if (!isAssetFile && !fullFilePath.empty() && AssetImportPopup::IsImportableFile(fullFilePath.string()))
			{
				ImGui::Separator();
				if (ImGui::MenuItem("导入"))
					ImguiLayout::RequestInPlaceImport(fullFilePath.string(), projectManager);
				if (ImGui::IsItemHovered())
					ImGui::SetTooltip("原地导入这个文件为资产（不复制文件，类型按扩展名检测）");
			}

			if (isAssetFile && meta.type == AssetType::Texture && ImGui::MenuItem("生成精灵"))
				RequestSpriteFromTexture(meta.guid, projectManager);
			if (isAssetFile && meta.type == AssetType::Sprite && ImGui::MenuItem("生成贴图"))
				RequestTextureFromSprite(meta.guid, projectManager);
			if (isAssetFile && meta.type == AssetType::HdrEnvironment && ImGui::MenuItem("设为当前天空盒"))
			{
				if (auto editorApp = EditorApp::Instance())
				{
					auto asset = projectManager ? projectManager->LoadAsset(meta.guid) : nullptr;
					auto environment = asset ? asset->AsEnvironment() : nullptr;
					auto cube = environment ? environment->GetBackground() : nullptr;
					if (auto world = editorApp->GetWorld())
					{
						world->SubmitCommand([guid = meta.guid, cube](World& w)
							{
								for (Entity entity : w.getAllEntity())
								{
									if (auto* skybox = entity.tryGetComponent<SkyBox>())
									{
										skybox->environmentGuid = guid;
										skybox->cube = cube;
										return;
									}
								}
								Entity entity = w.createEntity();
								auto& skybox = entity.addComponent<SkyBox>();
								skybox.environmentGuid = guid;
								skybox.cube = cube;
								if (!entity.hasComponent<TagEditorName>())
								{
									auto& tag = entity.addComponent<TagEditorName>();
									tag.name = "SkyBox";
								}
							}).get();
					}
				}
			}

			ImGui::Separator();

			if (ImGui::MenuItem("复制路径")) {
				ImGui::SetClipboardText(fullFilePath.string().c_str());
			}
			{
				// 资产路径 = 资产库里登记的 AssetMeta::path（图片资产就是它的 .meta），统一成正斜杠、UTF-8。
				// .ui / .uistyle 里写这个，引擎按资产库查，导入配置、Sprite 区域都生效
				std::string assetPath;
				if (isAssetFile && !meta.path.empty())
				{
					const std::u8string u8 = fs::path(meta.path).generic_u8string();
					assetPath.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
				}
				if (ImGui::MenuItem("复制资产路径", nullptr, false, !assetPath.empty()))
					ImGui::SetClipboardText(assetPath.c_str());
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					if (!assetPath.empty())
						ImGui::SetTooltip("%s\n（.ui / .uistyle 里引用图片、样式时直接写这个）", assetPath.c_str());
					else
						ImGui::SetTooltip("还不是资产（没有导入），没有资产路径");
				}
			}
			// 只有登记过的资产才有 GUID。.ui 里引用图片写 GUID，图片重命名、移动后也不会失效；样式引用只认路径
			if (isAssetFile && !meta.guid.empty())
			{
				if (ImGui::MenuItem("复制 GUID"))
					ImGui::SetClipboardText(meta.guid.c_str());
				if (ImGui::IsItemHovered())
					ImGui::SetTooltip("%s\n（.ui 里引用图片时可以写 GUID，重命名、移动后也不会失效；样式引用只认路径）", meta.guid.c_str());
			}
			if (ImGui::MenuItem("复制文件名")) {
				ImGui::SetClipboardText(item.name.c_str());
			}

			ImGui::Separator();

			const bool canRenameFile = isAssetFile || !projectManager || !projectManager->IsProjectOpen();
			if (ImGui::MenuItem("重命名", nullptr, false, canRenameFile)) {
				m_renameTarget = fullFilePath.string();
				m_renameGuid = isAssetFile ? meta.guid : std::string();
				m_renameError.clear();
				m_renameIsFolder = false;
				strncpy_s(m_renameBuffer, item.name.c_str(), sizeof(m_renameBuffer) - 1);
				m_showRenamePopup = true;
			}
			if (!canRenameFile && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				ImGui::SetTooltip("未登记文件可能是已导入资源的源文件，暂不允许直接改名。");

			std::string deleteStr = isAssetFile ? "删除资产" : "删除文件";
			if (ImGui::MenuItem(deleteStr.c_str()))
			{
				pendingDeletePath = fullFilePath.string();
				pendingDeleteIsAsset = isAssetFile;
				pendingDeleteGuid = isAssetFile ? meta.guid : AssetGUID{};
				pendingDeleteName = item.name;
			}

			ImGui::Separator();

			if (ImGui::MenuItem("属性")) { /*ShowFileProperties*/ }

			ImGui::EndPopup();
		}

		ImVec2 textPos = ImGui::GetCursorScreenPos();
		ImVec2 textSize = ImGui::CalcTextSize(item.name.c_str(), nullptr, false, iconSize);
		drawList->AddText(
			ImGui::GetFont(),
			ImGui::GetFontSize(),
			textPos,
			ImGui::GetColorU32(ImGuiCol_Text),
			item.name.c_str(),
			nullptr,
			iconSize,
			nullptr
		);
		ImGui::Dummy(ImVec2(iconSize, textSize.y));

		ImGui::NextColumn();
		ImGui::PopID();
		};


	// ==========================================================
	// 绘制网格内容
	// ==========================================================
	ImGuiListClipper clipper;
	clipper.Begin(totalRows, rowHeight);
	while (clipper.Step())
	{
		for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++)
		{
			int startIndex = row * columns;
			int endIndex = std::min(startIndex + columns, totalItems);

			for (int i = startIndex; i < endIndex; i++)
			{
				const auto& item = items[i];
				if (item.isFolder)
					DrawFolder(item);
				else
					DrawFile(item);
			}
		}
	}

	ImGui::Columns(1);

	bool windowHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);

	if (windowHovered && !anyItemHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
	{
		ImGui::OpenPopup("blank_context_menu");
	}

	if (ImGui::BeginPopup("blank_context_menu"))
	{
		if (ImGui::BeginMenu("创建资产"))
		{
			auto beginCreateAsset = [&](CreateAssetKind kind)
				{
					s_createAssetKind = kind;
					s_createAssetParentPath = currentPath.string();
					s_createAssetName[0] = '\0';
					s_createAssetError.clear();
					s_requestCreateAssetPopup = true;
				};
			if (ImGui::MenuItem("材质"))
				beginCreateAsset(CreateAssetKind::Material);
			if (ImGui::MenuItem("粒子发射器"))
				beginCreateAsset(CreateAssetKind::ParticleEmitter);
			if (ImGui::MenuItem("动画状态机"))
				beginCreateAsset(CreateAssetKind::AnimationGraph);
			if (ImGui::MenuItem("场景"))
				beginCreateAsset(CreateAssetKind::Scene);
			if (ImGui::MenuItem("脚本"))
				beginCreateAsset(CreateAssetKind::Script);
			if (ImGui::MenuItem("UI 文档"))
				beginCreateAsset(CreateAssetKind::UIDocument);
			if (ImGui::MenuItem("UI 样式"))
				beginCreateAsset(CreateAssetKind::UIStyle);
			ImGui::EndMenu();
		}

		ImGui::Separator();

		if (ImGui::MenuItem("新建文件夹"))
		{
			m_showNewFolderPopup = true;
			m_newFolderBuffer[0] = '\0';
			m_newFolderParentPath = currentPath.string();
		}

		ImGui::Separator();

		if (ImGui::MenuItem("刷新")) {
			// 下一帧自动重新读取
		}

		ImGui::EndPopup();
	}

	if (s_requestCreateAssetPopup)
	{
		ImGui::OpenPopup("创建资产");
		s_requestCreateAssetPopup = false;
		s_showCreateAssetPopup = true;
	}
	if (ImGui::BeginPopupModal("创建资产", &s_showCreateAssetPopup, ImGuiWindowFlags_AlwaysAutoResize))
	{
		const char* assetTypeName = "";
		const char* extension = "";
		switch (s_createAssetKind)
		{
		case CreateAssetKind::Material: assetTypeName = "材质"; break;
		case CreateAssetKind::ParticleEmitter: assetTypeName = "粒子发射器"; break;
		case CreateAssetKind::AnimationGraph: assetTypeName = "动画状态机"; break;
		case CreateAssetKind::Scene: assetTypeName = "场景"; extension = ".scene"; break;
		case CreateAssetKind::Script: assetTypeName = "脚本"; extension = ".lua"; break;
		case CreateAssetKind::UIDocument: assetTypeName = "UI 文档"; extension = ".ui"; break;
		case CreateAssetKind::UIStyle: assetTypeName = "UI 样式"; extension = ".uistyle"; break;
		default: break;
		}
		ImGui::Text("创建%s", assetTypeName);
		ImGui::Text("目录: %s", s_createAssetParentPath.c_str());
		ImGui::InputText("名称", s_createAssetName, sizeof(s_createAssetName));
		if (extension[0] != '\0')
			ImGui::SameLine(), ImGui::Text("%s", extension);

		std::string name = s_createAssetName;
		const bool validName = !name.empty() && name != "." && name != ".."
			&& fs::path(name).filename().string() == name
			&& name.find_first_of("/\\") == std::string::npos;
		fs::path targetPath = fs::path(s_createAssetParentPath) / (name + extension);
		fs::path metaTargetPath = fs::path(s_createAssetParentPath) / (name + ".meta");
		bool canCreate = validName && !fs::exists(targetPath) && !fs::exists(metaTargetPath);
		if (validName && fs::exists(targetPath))
			ImGui::TextColored(ImVec4(1.f, 0.35f, 0.35f, 1.f), "同名文件已存在");
		else if (validName && fs::exists(metaTargetPath))
			ImGui::TextColored(ImVec4(1.f, 0.35f, 0.35f, 1.f), "同名资产 (.meta) 已存在");
		if (validName)
		{
			const auto projectRoot = projectManager->GetProjectFolderFullPath();
			auto database = projectManager->GetDatabase();
			bool existsInDb = false;
			for (const auto& checkPath : { targetPath, metaTargetPath })
			{
				const auto relativePath = fs::relative(checkPath, projectRoot).string();
				if (database && database->GetAssetMetaByPath(relativePath))
				{
					existsInDb = true;
					break;
				}
			}
			if (existsInDb)
			{
				canCreate = false;
				ImGui::TextColored(ImVec4(1.f, 0.35f, 0.35f, 1.f), "资产数据库中已存在同路径资产");
			}
		}
		if (!s_createAssetError.empty())
			ImGui::TextColored(ImVec4(1.f, 0.35f, 0.35f, 1.f), "%s", s_createAssetError.c_str());

		ImGui::BeginDisabled(!canCreate);
		if (ImGui::Button("创建", ImVec2(120, 0)))
		{
			bool created = false;
			std::vector<AssetMeta> createdMetas;
			try
			{
				if (s_createAssetKind == CreateAssetKind::Material)
				{
					created = projectManager->ImportMaterialAsset(targetPath.string(), MaterialProperties{}, {}, &createdMetas, true, false);
				}
				else if (s_createAssetKind == CreateAssetKind::ParticleEmitter)
				{
					EmitterParams defaultParams;
					FillDefaultParticleEmitterParams(defaultParams);
					created = projectManager->ImportParticleEmitterAsset(targetPath.string(), defaultParams, &createdMetas, true, false);
				}
				else if (s_createAssetKind == CreateAssetKind::AnimationGraph)
				{
					AnimationGraph defaultGraph;
					created = projectManager->ImportAnimationGraphAsset(targetPath.string(), defaultGraph, &createdMetas, true, false);
				}
				else if (s_createAssetKind == CreateAssetKind::Scene)
				{
					auto scene = SceneEditor::CreateDefaultSceneCodec();
					if (!scene)
						s_createAssetError = "无法生成引擎默认世界场景。";
					else
					{
						scene->SetName(name);
						if (auto runtimeApp = EditorApp::Instance())
							runtimeApp->Runtime().CaptureSceneRenderOption(*scene);
						AssetMeta sceneMeta;
						created = projectManager->CreateSceneAsset(targetPath.string(), *scene, &sceneMeta);
						if (created)
							createdMetas.push_back(sceneMeta);
					}
				}
				else if (s_createAssetKind == CreateAssetKind::Script)
				{
					std::ofstream scriptFile(targetPath, std::ios::binary | std::ios::out);
					if (scriptFile)
					{
						scriptFile.close();
						created = projectManager->ImportScriptAsset(targetPath.string(), targetPath.string(), &createdMetas, true);
						if (!created)
							fs::remove(targetPath);
					}
				}
				else if (s_createAssetKind == CreateAssetKind::UIDocument || s_createAssetKind == CreateAssetKind::UIStyle)
				{
					// 先生成一份能被解析器接受的最小默认内容，再走与导入相同的导入流程登记资产数据库。
					nlohmann::json root;
					if (s_createAssetKind == CreateAssetKind::UIDocument)
					{
						root = {
							{"version", 1},
							{"docType", "UIDocument"},
							{"name", name},
							{"space", 1000},
							{"aspectMode", "stretch"},
							{"layer", 0},
							{"styles", nlohmann::json::object()},
							{"root", {
								{"type", "panel"},
								{"name", "Root"},
								{"rect", {{"x", 0}, {"y", 0}, {"w", 1000}, {"h", 1000}}},
								{"children", nlohmann::json::array()}
							}}
						};
					}
					else
					{
						root = {
							{"name", name},
							{"background", {{"tint", {0.10, 0.11, 0.14, 0.92}}, {"cornerRadius", 8}}},
							{"text", {{"fontSize", 24}, {"color", {0.95, 0.95, 0.95, 1.0}}}}
						};
					}
					std::ofstream assetFile(targetPath, std::ios::binary | std::ios::out);
					if (assetFile)
					{
						assetFile << root.dump(2) << '\n';
						assetFile.close();
						if (s_createAssetKind == CreateAssetKind::UIDocument)
							created = projectManager->ImportUIDocumentAsset(targetPath.string(), targetPath.string(), &createdMetas, true);
						else
							created = projectManager->ImportUIStyleAsset(targetPath.string(), targetPath.string(), &createdMetas, true);
						if (!created)
							fs::remove(targetPath);
					}
				}
			}
			catch (const std::exception& exception)
			{
				s_createAssetError = exception.what();
			}

			if (created)
			{
				s_showCreateAssetPopup = false;
				ImGui::CloseCurrentPopup();
			}
			else if (s_createAssetError.empty())
			{
				s_createAssetError = "创建资产失败。";
			}
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("取消", ImVec2(120, 0)))
		{
			s_showCreateAssetPopup = false;
			s_createAssetError.clear();
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}

	// ==========================================================
	// 新建文件夹弹窗
	// ==========================================================
	if (m_showNewFolderPopup)
	{
		ImGui::OpenPopup("新建文件夹");
	}
	if (ImGui::BeginPopupModal("新建文件夹", &m_showNewFolderPopup, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::Text("父目录: %s", m_newFolderParentPath.c_str());
		ImGui::Separator();

		ImGui::InputText("文件夹名", m_newFolderBuffer, sizeof(m_newFolderBuffer));

		bool valid = m_newFolderBuffer[0] != '\0';

		if (valid) {
			fs::path newPath = fs::path(m_newFolderParentPath) / m_newFolderBuffer;
			if (fs::exists(newPath)) {
				ImGui::TextColored(ImVec4(1, 0.3f, 0.3f, 1), "已存在同名文件/文件夹");
				valid = false;
			}
		}

		if (valid && ImGui::Button("创建", ImVec2(120, 0)))
		{
			try {
				fs::create_directory(fs::path(m_newFolderParentPath) / m_newFolderBuffer);
				m_showNewFolderPopup = false;
				ImGui::CloseCurrentPopup();
			}
			catch (const fs::filesystem_error& e) {
				// 可以弹一个错误提示
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("取消", ImVec2(120, 0))) {
			m_showNewFolderPopup = false;
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	// ==========================================================
	// 重命名弹窗
	// ==========================================================
	if (m_showRenamePopup)
	{
		ImGui::OpenPopup("重命名");
	}
	if (ImGui::BeginPopupModal("重命名", &m_showRenamePopup, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::Text("目标: %s", m_renameTarget.c_str());
		ImGui::Separator();
		if (!m_renameError.empty())
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.25f, 1.0f), "%s", m_renameError.c_str());

		ImGui::InputText("新名称", m_renameBuffer, sizeof(m_renameBuffer));

		bool valid = m_renameBuffer[0] != '\0';

		if (valid && ImGui::Button("确定", ImVec2(120, 0)))
		{
			try {
				fs::path oldPath(m_renameTarget);
				fs::path newPath = oldPath.parent_path() / m_renameBuffer;
				if (fs::exists(newPath)) {
					m_renameError = "目标名称已存在。";
				}
				else if (m_renameIsFolder && projectManager && projectManager->IsProjectOpen()) {
					m_renameError = "工程内文件夹改名会影响其内部资产和源文件路径，目前暂不支持。";
				}
				else if (!m_renameGuid.empty() && projectManager && projectManager->IsProjectOpen()) {
					const fs::path projectRoot(projectManager->GetProjectFolderFullPath());
					const std::string relativePath = fs::relative(newPath, projectRoot).generic_string();
					if (projectManager->RenameAsset(m_renameGuid, relativePath)) {
						m_showRenamePopup = false;
						m_renameError.clear();
						ImGui::CloseCurrentPopup();
					}
					else {
						m_renameError = "重命名失败，资源路径或工程数据库未能更新。";
					}
				}
				else if (!m_renameGuid.empty()) {
					m_renameError = "当前没有打开的工程，无法重命名已登记资源。";
				}
				else {
					fs::rename(oldPath, newPath);
					m_showRenamePopup = false;
					m_renameError.clear();
					ImGui::CloseCurrentPopup();
				}
			}
			catch (const fs::filesystem_error& error) {
				m_renameError = error.what();
			}
		}
		ImGui::SameLine();
		if (ImGui::Button("取消", ImVec2(120, 0))) {
			m_showRenamePopup = false;
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	// ==========================================================
	// 延迟删除处理（遍历结束后执行）
	// ==========================================================
	if (!pendingDeletePath.empty())
	{
		try {
			auto path = fs::path(pendingDeletePath);
			if (fs::exists(path))
			{
				if (fs::is_directory(path))
				{
					projectManager->DeleteAssetsInFolder(path);
					fs::remove_all(path);
				}
				else
				{
					fs::remove_all(path);
					if (pendingDeleteIsAsset && !pendingDeleteGuid.empty())
						projectManager->DeleteAsset(pendingDeleteGuid);
				}
			}
		}
		catch (const fs::filesystem_error& e) {
			// 可以记录日志 / 弹窗
		}
	}

	ImGui::EndChild();	// ##FolderItems
}
void ImguiLayout::DrawAssetBrowser(ProjectManager* projectManager)
{
	{
		ImGui::Begin("Folder Tree");
		ImGui::Text("文件树");
		ImGui::Separator();

		if (!projectManager->IsProjectOpen()) {
			ImGui::Text("未打开项目");
		}
		else
		{
			// 递归显示文件夹
			auto projectPath = projectManager->GetProjectFolderFullPath();
			DrawFolderTree(projectPath, projectPath, projectPath);

		}
		ImGui::End();
	}

	{

		ImGui::Begin("Folder");

		if (!projectManager->IsProjectOpen()) {
			ImGui::Text("未打开文件夹");
			ImGui::Separator();
		}
		else
		{
			fs::path selectedFullFolderPath = fs::path(projectManager->GetProjectAssetFullPath(m_selectedFolder));
			if (fs::exists(selectedFullFolderPath))
			{
				DrawFolderContent(projectManager, selectedFullFolderPath.string());
			}
			else
				ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "No Folders open");
		}

		ImGui::End();
	}
	DrawMaterialEditor(projectManager);
	ParticleEmitterEditor::Draw(projectManager);
	AnimationGraphEditor::Draw(projectManager);
	AudioAssetEditor::Draw(projectManager);
	Sprite2DEditor::DrawWindows(projectManager);
	TextAssetEditor::DrawWindows(projectManager);
}
