#include "Theme.h"

#include <algorithm>
#include <cstring>

namespace Theme
{
	namespace
	{
		ImVec4 Color(int r, int g, int b, float a = 1.0f)
		{
			return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a);
		}

		ImU32 WithAlpha(ImU32 color, int alpha)
		{
			return (color & ~IM_COL32_A_MASK) | ((ImU32)alpha << IM_COL32_A_SHIFT);
		}

		// Quad with a color per corner: top left, top right, bottom right, bottom left
		void GradientQuad(ImDrawList* drawList, ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d, ImU32 ca, ImU32 cb, ImU32 cc, ImU32 cd)
		{
			ImVec2 uv = ImGui::GetFontTexUvWhitePixel();

			// Read the index after reserving, PrimReserve can start a new draw command
			drawList->PrimReserve(6, 4);
			ImDrawIdx index = (ImDrawIdx)drawList->_VtxCurrentIdx;
			drawList->PrimWriteIdx(index);
			drawList->PrimWriteIdx((ImDrawIdx)(index + 1));
			drawList->PrimWriteIdx((ImDrawIdx)(index + 2));
			drawList->PrimWriteIdx(index);
			drawList->PrimWriteIdx((ImDrawIdx)(index + 2));
			drawList->PrimWriteIdx((ImDrawIdx)(index + 3));
			drawList->PrimWriteVtx(a, uv, ca);
			drawList->PrimWriteVtx(b, uv, cb);
			drawList->PrimWriteVtx(c, uv, cc);
			drawList->PrimWriteVtx(d, uv, cd);
		}

		// Horizontal gradient line, fading in and out at both ends
		void FadedLine(ImDrawList* drawList, float x0, float x1, float y, float thickness, ImU32 color)
		{
			float middle = (x0 + x1) * 0.5f;
			ImU32 clear = WithAlpha(color, 0);
			drawList->AddRectFilledMultiColor(ImVec2(x0, y), ImVec2(middle, y + thickness), clear, color, color, clear);
			drawList->AddRectFilledMultiColor(ImVec2(middle, y), ImVec2(x1, y + thickness), color, clear, clear, color);
		}

		// The part of a label before "##"
		const char* LabelEnd(const char* label)
		{
			const char* end = std::strstr(label, "##");

			return end ? end : label + std::strlen(label);
		}

		// The game's selection: dark on the left, gold towards the slanted right end, a gold line with a glint on top
		void DrawSelectionBar(ImDrawList* drawList, ImVec2 min, ImVec2 max)
		{
			float width = max.x - min.x;
			float height = max.y - min.y;

			const ImU32 dark = IM_COL32(10, 27, 32, 235);
			const ImU32 olive = IM_COL32(110, 114, 76, 245);
			const ImU32 gold = IM_COL32(196, 198, 129, 250);

			float stops[] = { min.x, min.x + width * 0.5f, min.x + width * 0.8f, min.x + width * 0.93f, max.x };
			ImU32 colors[] = { dark, dark, olive, gold, GoldBright };

			// The right end slants like the game's, the bottom reaching further than the top
			float slant = std::min(height * 0.35f, stops[4] - stops[3]);

			for (int i = 0; i < 4; i++)
			{
				float topRight = i == 3 ? stops[4] - slant : stops[i + 1];
				GradientQuad(drawList, ImVec2(stops[i], min.y), ImVec2(topRight, min.y), ImVec2(stops[i + 1], max.y), ImVec2(stops[i], max.y),
					colors[i], colors[i + 1], colors[i + 1], colors[i]);
			}

			FadedLine(drawList, min.x, max.x - slant, min.y, 1.0f, WithAlpha(GoldBorder, 200));
			FadedLine(drawList, min.x + width * 0.4f, min.x + width * 0.75f, min.y - 1.0f, 3.0f, WithAlpha(GoldBright, 180));
			FadedLine(drawList, min.x, max.x, max.y - 1.0f, 1.0f, WithAlpha(GoldBorder, 120));
		}
	}

	void Apply(ImGuiStyle& style)
	{
		style.WindowPadding = ImVec2(14.0f, 12.0f);
		style.FramePadding = ImVec2(8.0f, 4.0f);
		style.ItemSpacing = ImVec2(10.0f, 6.0f);
		style.ItemInnerSpacing = ImVec2(8.0f, 4.0f);
		style.ScrollbarSize = 12.0f;
		style.GrabMinSize = 12.0f;

		// Sharp panels like the game's, the key boxes are slightly rounded
		style.WindowRounding = 0.0f;
		style.ChildRounding = 0.0f;
		style.PopupRounding = 0.0f;
		style.FrameRounding = 3.0f;
		style.GrabRounding = 2.0f;
		style.ScrollbarRounding = 0.0f;
		style.TabRounding = 0.0f;

		style.WindowBorderSize = 1.0f;
		style.ChildBorderSize = 1.0f;
		style.PopupBorderSize = 1.0f;
		style.FrameBorderSize = 1.0f;
		style.SeparatorTextBorderSize = 1.0f;
		style.SeparatorTextPadding = ImVec2(12.0f, 4.0f);

		ImVec4* colors = style.Colors;

		colors[ImGuiCol_Text] = Color(240, 244, 244);
		colors[ImGuiCol_TextDisabled] = Color(120, 136, 140);
		colors[ImGuiCol_WindowBg] = Color(14, 30, 35, 0.94f);
		colors[ImGuiCol_ChildBg] = Color(0, 0, 0, 0.0f);
		colors[ImGuiCol_PopupBg] = Color(10, 22, 26, 0.97f);
		colors[ImGuiCol_Border] = Color(174, 167, 109, 0.8f);
		colors[ImGuiCol_BorderShadow] = Color(0, 0, 0, 0.0f);

		// Frames look like the game's key boxes: near black with a gold edge
		colors[ImGuiCol_FrameBg] = Color(5, 15, 19, 0.85f);
		colors[ImGuiCol_FrameBgHovered] = Color(24, 42, 44, 0.9f);
		colors[ImGuiCol_FrameBgActive] = Color(40, 52, 44, 0.95f);

		colors[ImGuiCol_TitleBg] = Color(10, 22, 26, 0.95f);
		colors[ImGuiCol_TitleBgActive] = Color(10, 22, 26, 0.98f);
		colors[ImGuiCol_TitleBgCollapsed] = Color(10, 22, 26, 0.8f);
		colors[ImGuiCol_MenuBarBg] = Color(10, 22, 26, 0.95f);

		colors[ImGuiCol_ScrollbarBg] = Color(0, 0, 0, 0.0f);
		colors[ImGuiCol_ScrollbarGrab] = Color(174, 167, 109, 0.3f);
		colors[ImGuiCol_ScrollbarGrabHovered] = Color(174, 167, 109, 0.5f);
		colors[ImGuiCol_ScrollbarGrabActive] = Color(216, 207, 148, 0.7f);

		colors[ImGuiCol_CheckMark] = Color(216, 207, 148);
		colors[ImGuiCol_SliderGrab] = Color(174, 167, 109);
		colors[ImGuiCol_SliderGrabActive] = Color(254, 255, 193);

		colors[ImGuiCol_Button] = Color(5, 15, 19, 0.85f);
		colors[ImGuiCol_ButtonHovered] = Color(52, 58, 42, 0.95f);
		colors[ImGuiCol_ButtonActive] = Color(110, 114, 76, 1.0f);

		colors[ImGuiCol_Header] = Color(174, 167, 109, 0.22f);
		colors[ImGuiCol_HeaderHovered] = Color(174, 167, 109, 0.32f);
		colors[ImGuiCol_HeaderActive] = Color(196, 198, 129, 0.45f);

		colors[ImGuiCol_Separator] = Color(174, 167, 109, 0.45f);
		colors[ImGuiCol_SeparatorHovered] = Color(216, 207, 148, 0.7f);
		colors[ImGuiCol_SeparatorActive] = Color(254, 255, 193, 0.9f);

		colors[ImGuiCol_ResizeGrip] = Color(174, 167, 109, 0.2f);
		colors[ImGuiCol_ResizeGripHovered] = Color(174, 167, 109, 0.5f);
		colors[ImGuiCol_ResizeGripActive] = Color(216, 207, 148, 0.8f);
		colors[ImGuiCol_InputTextCursor] = Color(254, 255, 193);

		colors[ImGuiCol_Tab] = Color(10, 22, 26, 0.9f);
		colors[ImGuiCol_TabHovered] = Color(110, 114, 76, 0.8f);
		colors[ImGuiCol_TabSelected] = Color(52, 58, 42, 1.0f);
		colors[ImGuiCol_TabSelectedOverline] = Color(216, 207, 148);
		colors[ImGuiCol_TabDimmed] = Color(10, 22, 26, 0.9f);
		colors[ImGuiCol_TabDimmedSelected] = Color(30, 40, 36, 1.0f);
		colors[ImGuiCol_TabDimmedSelectedOverline] = Color(174, 167, 109, 0.6f);

		colors[ImGuiCol_PlotLines] = Color(216, 207, 148);
		colors[ImGuiCol_PlotLinesHovered] = Color(254, 255, 193);
		colors[ImGuiCol_PlotHistogram] = Color(174, 167, 109);
		colors[ImGuiCol_PlotHistogramHovered] = Color(254, 255, 193);

		colors[ImGuiCol_TableHeaderBg] = Color(10, 27, 32, 0.95f);
		colors[ImGuiCol_TableBorderStrong] = Color(174, 167, 109, 0.5f);
		colors[ImGuiCol_TableBorderLight] = Color(174, 167, 109, 0.2f);
		colors[ImGuiCol_TableRowBg] = Color(0, 0, 0, 0.0f);
		colors[ImGuiCol_TableRowBgAlt] = Color(255, 255, 255, 0.03f);

		colors[ImGuiCol_TextLink] = Color(216, 207, 148);
		colors[ImGuiCol_TextSelectedBg] = Color(174, 167, 109, 0.35f);
		colors[ImGuiCol_TreeLines] = Color(174, 167, 109, 0.4f);
		colors[ImGuiCol_DragDropTarget] = Color(254, 255, 193, 0.9f);
		colors[ImGuiCol_NavCursor] = Color(216, 207, 148);
		colors[ImGuiCol_NavWindowingHighlight] = Color(254, 255, 193, 0.7f);
		colors[ImGuiCol_NavWindowingDimBg] = Color(0, 0, 0, 0.4f);
		colors[ImGuiCol_ModalWindowDimBg] = Color(0, 0, 0, 0.5f);
	}

	void BeginMenu(const char* id, ImVec2 size)
	{
		ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(4, 14, 18, 150));
		ImGui::BeginChild(id, size, ImGuiChildFlags_ResizeX | ImGuiChildFlags_AlwaysUseWindowPadding);
		ImGui::PopStyleColor();
	}

	void EndMenu()
	{
		// A gold edge on the right towards the panel, fading out at both ends
		ImVec2 min = ImGui::GetWindowPos();
		ImVec2 size = ImGui::GetWindowSize();
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		float x = min.x + size.x - 1.0f;
		float middle = min.y + size.y * 0.5f;

		drawList->PushClipRectFullScreen();
		drawList->AddRectFilledMultiColor(ImVec2(x, min.y), ImVec2(x + 1.0f, middle), WithAlpha(GoldBorder, 0), WithAlpha(GoldBorder, 0),
			WithAlpha(GoldBorder, 160), WithAlpha(GoldBorder, 160));
		drawList->AddRectFilledMultiColor(ImVec2(x, middle), ImVec2(x + 1.0f, min.y + size.y), WithAlpha(GoldBorder, 160), WithAlpha(GoldBorder, 160),
			WithAlpha(GoldBorder, 0), WithAlpha(GoldBorder, 0));
		drawList->PopClipRect();

		ImGui::EndChild();
	}

	bool MenuItem(const char* label, bool selected)
	{
		ImGuiStyle& style = ImGui::GetStyle();
		ImVec2 pos = ImGui::GetCursorScreenPos();
		float width = ImGui::GetContentRegionAvail().x;
		float height = ImGui::GetTextLineHeight() + style.FramePadding.y * 3.0f;

		ImGui::PushID(label);
		bool pressed = ImGui::InvisibleButton("##MenuItem", ImVec2(width, height));
		bool hovered = ImGui::IsItemHovered();
		ImGui::PopID();

		// Like the game's, the bar spans the whole list from edge to edge
		ImVec2 windowMin = ImGui::GetWindowPos();
		ImVec2 barMin(windowMin.x, pos.y);
		ImVec2 barMax(windowMin.x + ImGui::GetWindowWidth(), pos.y + height);

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		ImU32 textColor = ImGui::GetColorU32(ImGuiCol_Text);

		// Past the window padding but not outside the window itself, a scrolled out item draws nothing
		ImVec2 windowMax(windowMin.x + ImGui::GetWindowWidth(), windowMin.y + ImGui::GetWindowHeight());
		drawList->PushClipRect(ImVec2(barMin.x, std::max(barMin.y, windowMin.y)), ImVec2(barMax.x, std::min(barMax.y, windowMax.y)), false);

		if (selected)
		{
			DrawSelectionBar(drawList, barMin, barMax);
			textColor = Gold;
		}
		else if (hovered)
		{
			drawList->AddRectFilledMultiColor(barMin, barMax, IM_COL32(10, 27, 32, 220), IM_COL32(10, 27, 32, 40), IM_COL32(10, 27, 32, 40),
				IM_COL32(10, 27, 32, 220));
			FadedLine(drawList, barMin.x, barMax.x, barMin.y, 1.0f, WithAlpha(GoldBorder, 110));
		}

		drawList->PopClipRect();

		ImVec2 textPos(pos.x + style.FramePadding.x, pos.y + (height - ImGui::GetTextLineHeight()) * 0.5f);
		drawList->AddText(textPos, textColor, label, LabelEnd(label));

		return pressed;
	}

	void MenuHeader(const char* label)
	{
		ImGui::Dummy(ImVec2(0.0f, ImGui::GetStyle().ItemSpacing.y));
		ImGui::PushStyleColor(ImGuiCol_Text, TextDim);
		ImGui::TextUnformatted(label, LabelEnd(label));
		ImGui::PopStyleColor();

		ImVec2 min = ImGui::GetItemRectMin();
		ImVec2 max = ImGui::GetItemRectMax();
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		float right = min.x + ImGui::GetContentRegionAvail().x;
		float y = (min.y + max.y) * 0.5f;

		if (max.x + 10.0f < right)
		{
			drawList->AddRectFilledMultiColor(ImVec2(max.x + 10.0f, y), ImVec2(right, y + 1.0f), WithAlpha(GoldBorder, 120), WithAlpha(GoldBorder, 0),
				WithAlpha(GoldBorder, 0), WithAlpha(GoldBorder, 120));
		}
	}

	void Title(const char* label)
	{
		ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.4f);
		ImGui::PushStyleColor(ImGuiCol_Text, Gold);
		ImGui::TextUnformatted(label, LabelEnd(label));
		ImGui::PopStyleColor();
		ImGui::PopFont();

		ImVec2 min = ImGui::GetItemRectMin();
		ImVec2 max = ImGui::GetItemRectMax();
		float right = min.x + ImGui::GetContentRegionAvail().x;
		ImDrawList* drawList = ImGui::GetWindowDrawList();

		drawList->AddRectFilledMultiColor(ImVec2(min.x, max.y + 4.0f), ImVec2(right, max.y + 5.0f), WithAlpha(GoldBorder, 220), WithAlpha(GoldBorder, 0),
			WithAlpha(GoldBorder, 0), WithAlpha(GoldBorder, 220));
		ImGui::Dummy(ImVec2(0.0f, 8.0f));
	}

	bool KeyHint(const char* text, const char* key)
	{
		ImGuiStyle& style = ImGui::GetStyle();
		ImVec2 textSize = ImGui::CalcTextSize(text, LabelEnd(text));
		ImVec2 keySize = ImGui::CalcTextSize(key, LabelEnd(key));
		ImVec2 boxSize(keySize.x + style.FramePadding.x * 2.0f, keySize.y + style.FramePadding.y * 2.0f);
		float width = textSize.x + style.ItemInnerSpacing.x * 1.5f + boxSize.x;

		float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
		ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right - width));

		ImVec2 pos = ImGui::GetCursorScreenPos();
		ImGui::PushID(text);
		bool pressed = ImGui::InvisibleButton("##KeyHint", ImVec2(width, boxSize.y));
		bool hovered = ImGui::IsItemHovered();
		ImGui::PopID();

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddText(ImVec2(pos.x, pos.y + (boxSize.y - textSize.y) * 0.5f), hovered ? ImGui::GetColorU32(ImGuiCol_Text) : TextDim, text, LabelEnd(text));

		ImVec2 boxMin(pos.x + textSize.x + style.ItemInnerSpacing.x * 1.5f, pos.y);
		ImVec2 boxMax(boxMin.x + boxSize.x, boxMin.y + boxSize.y);
		drawList->AddRectFilled(boxMin, boxMax, IM_COL32(9, 14, 16, 235), 4.0f);
		drawList->AddRect(boxMin, boxMax, hovered ? GoldBright : GoldBorder, 4.0f, 0, 1.5f);
		drawList->AddText(ImVec2(boxMin.x + style.FramePadding.x, boxMin.y + style.FramePadding.y), IM_COL32_WHITE, key, LabelEnd(key));

		return pressed;
	}
}
