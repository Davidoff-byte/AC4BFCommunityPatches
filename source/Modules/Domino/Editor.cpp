// Script editor.
//
// The panel lists the script files and the running scripts, the editor is its own window (drawn as an overlay while the
// Community Patches window is open, it needs the GUI's input). The canvas is drawn with the window's draw list and hit
// tested by hand: left drag a node to move it, from a pin to another pin to link them, on empty space to pan (middle
// drag pans too), right click for the add node menu (empty space), node menu or pin menu, Delete removes the selected
// node. Node 0, Start, fires when the script starts.
//
// Nodes have two kinds of pins: ports (circles, control flow: an output triggers the inputs it is linked to) and data
// pins (squares, operator arguments: an input reads the value of what it is linked to before the operator runs, an
// output writes the operator's value to what it is linked to after it ran). Data pins are the operator's data
// properties picked in the inspector. Variable nodes have one data pin that can be read and written.
//
// The inspector shows the selected node's ports (direction: learned from a loaded script, guessed from the name, or
// set here), its data pins and the properties of the operator and of its data class. Values that aren't set keep the
// class default, read from an object the runtime constructs for the class on the game thread. With nothing selected it
// lists the script's variables.

#include "Editor.h"
#include "Catalog.h"
#include "Graph.h"
#include "Runtime.h"
#include "Values.h"
#include <CommunityPatches/Module.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <optional>
#include <thread>

namespace Editor
{
	namespace
	{
		// Colors of the game's menus (see the core's Theme.h)
		constexpr ImU32 Gold = IM_COL32(216, 207, 148, 255);
		constexpr ImU32 TextDim = IM_COL32(168, 182, 187, 255);
		constexpr ImU32 NodeBackground = IM_COL32(16, 34, 38, 240);
		constexpr ImU32 NodeHeader = IM_COL32(34, 66, 72, 255);
		constexpr ImU32 StartHeader = IM_COL32(92, 86, 46, 255);
		constexpr ImU32 VariableHeader = IM_COL32(52, 74, 46, 255);
		constexpr ImU32 NodeBorder = IM_COL32(70, 100, 104, 255);
		constexpr ImU32 ActiveBorder = IM_COL32(120, 220, 140, 255);
		constexpr ImU32 InputPin = IM_COL32(110, 200, 210, 255);
		constexpr ImU32 OutputPin = Gold;
		constexpr ImU32 DataPin = IM_COL32(150, 210, 120, 255);
		constexpr ImU32 LinkColor = IM_COL32(200, 196, 150, 220);
		constexpr ImU32 DataLinkColor = IM_COL32(150, 210, 120, 200);
		constexpr ImU32 GridColor = IM_COL32(60, 80, 84, 60);
		constexpr ImU32 Separator = IM_COL32(70, 100, 104, 160);

		constexpr float HeaderHeight = 22.0f;
		constexpr float RowHeight = 20.0f;
		constexpr float PinRadius = 5.0f;
		constexpr float PinHitRadius = 9.0f;
		constexpr float MinNodeWidth = 150.0f;
		constexpr float InspectorWidth = 400.0f;
		constexpr float LabelWidth = 150.0f;

		struct PinLayout
		{
			uint32_t Port;
			std::string Name;
			ImVec2 Position;
			bool Output;
			bool Data;
		};

		struct NodeLayout
		{
			int ID;
			ImVec2 Min;
			ImVec2 Max;
			std::vector<PinLayout> Pins;

			const PinLayout* FindPin(uint32_t port, bool output, bool data) const
			{
				for (const PinLayout& pin : Pins)
				{
					if (pin.Port == port && pin.Output == output && pin.Data == data)
					{
						return &pin;
					}
				}

				return nullptr;
			}
		};

		enum class DragMode
		{
			None,
			Node,
			Link,
			Pan,
		};

		struct Hit
		{
			const NodeLayout* Node = nullptr;
			const PinLayout* Pin = nullptr;
		};

		bool WindowOpen = false;
		bool LoadStarted = false;

		// SelectedNode when nothing is (node 0 is the start, -1 an inner script's end)
		constexpr int NoNode = INT_MIN;

		Graph::Script Current;
		std::filesystem::path CurrentPath;
		bool Dirty = false;
		// The inner script being edited: node ids from Current down, empty for the script itself
		std::vector<int> ScopePath;
		int SelectedNode = NoNode;
		int LastRunID = 0;
		std::string Message;

		ImVec2 Scroll = { 0.0f, 0.0f };
		DragMode Dragging = DragMode::None;
		int DragNode = 0;
		uint32_t DragPort = 0;
		bool DragFromOutput = false;
		bool DragData = false;

		int PopupNode = 0;
		uint32_t PopupPort = 0;
		bool PopupData = false;
		// The link clicked (Delete removes it) and the one the link menu is for
		std::optional<Graph::Link> SelectedLink;
		Graph::Link PopupLink;
		ImVec2 AddPosition;
		char AddFilter[64] = {};

		ImVec2 operator+(ImVec2 a, ImVec2 b) { return { a.x + b.x, a.y + b.y }; }
		ImVec2 operator-(ImVec2 a, ImVec2 b) { return { a.x - b.x, a.y - b.y }; }

		float DistanceSquared(ImVec2 a, ImVec2 b)
		{
			float x = a.x - b.x, y = a.y - b.y;

			return x * x + y * y;
		}

		bool ContainsInsensitive(const std::string& text, const char* filter)
		{
			if (!*filter)
			{
				return true;
			}

			auto lower = [](char c) { return (char)tolower((unsigned char)c); };
			std::string a = text, b = filter;
			std::transform(a.begin(), a.end(), a.begin(), lower);
			std::transform(b.begin(), b.end(), b.begin(), lower);

			return a.find(b) != std::string::npos;
		}

		const Catalog::EnumInfo* GetOperatorStateEnum()
		{
			static const Catalog::EnumInfo* stateEnum = nullptr;
			static bool searched = false;

			if (!searched)
			{
				searched = true;

				if (const Catalog::ClassInfo* data = Catalog::FindClass(Catalog::DominoOperatorDataID))
				{
					for (const Catalog::PropertyInfo& property : data->Properties)
					{
						if (property.Type == Catalog::Type_Enum)
						{
							stateEnum = Catalog::FindEnum(property.TypeID);
							break;
						}
					}
				}
			}

			return stateEnum;
		}

		std::string EnumValueName(const Catalog::EnumInfo* info, int32_t value)
		{
			if (info)
			{
				for (const Catalog::EnumValue& entry : info->Values)
				{
					if (entry.Value == value)
					{
						return entry.Name;
					}
				}
			}

			return std::to_string(value);
		}

		// The value part of a dynamic value text, for showing it short
		std::string DynamicValueOnly(const std::string& text)
		{
			Catalog::DominoTypeInfo type;
			std::string value;

			return Values::ParseDynamicText(text, type, value) ? value : text;
		}

		std::string SanitizeFileName(const std::string& name)
		{
			std::string result;

			for (char c : name)
			{
				result += (isalnum((unsigned char)c) || c == '-' || c == '_' || c == ' ') ? c : '_';
			}

			return result.empty() ? "Script" : result;
		}

		// After an operator node's title: whether it has an inner script, the file a SubScript runs
		std::string TitleSuffix(const Graph::Node& node)
		{
			if (node.IsSubScript())
			{
				return "  [" + (node.SubScript.empty() ? std::string("no script") : node.SubScript) + "]";
			}

			return node.GetInner() ? "  [inner]" : "";
		}

		// The script at a depth of ScopePath (0 = Current), the path is cut where a node no longer exists
		Graph::Script& ViewAt(size_t depth)
		{
			Graph::Script* script = &Current;

			for (size_t i = 0; i < depth && i < ScopePath.size(); i++)
			{
				Graph::Node* node = script->FindNode(ScopePath[i]);

				if (!node || !Graph::GetScope(node->ClassID))
				{
					ScopePath.resize(i);
					break;
				}

				script = &node->EnsureInner();
			}

			return *script;
		}

		// The script the canvas and inspector edit
		Graph::Script& View()
		{
			return ViewAt(ScopePath.size());
		}

		// Canvas scroll of each level above the one being edited, restored when going back up
		std::vector<ImVec2> ScopeScroll;

		void OpenScope(size_t depth, int node)
		{
			depth = std::min(depth, ScopePath.size());
			ScopeScroll.resize(ScopePath.size());
			ScopeScroll.push_back(Scroll);
			Scroll = depth < ScopeScroll.size() ? ScopeScroll[depth] : ImVec2(0.0f, 0.0f);
			ScopePath.resize(depth);
			ScopeScroll.resize(depth);

			if (node != NoNode)
			{
				ScopeScroll.push_back(Scroll);
				ScopePath.push_back(node);
				View();
				Scroll = { 0.0f, 0.0f };
			}

			SelectedNode = NoNode;
			SelectedLink.reset();
		}

		void NewScript()
		{
			Current = Graph::Script();
			CurrentPath.clear();
			ScopePath.clear();
			ScopeScroll.clear();
			Dirty = false;
			SelectedNode = NoNode;
			SelectedLink.reset();
			Scroll = { 0.0f, 0.0f };
			LastRunID = 0;
		}

		void LoadScript(const std::filesystem::path& path)
		{
			std::string error;
			Graph::Script script;

			if (!Graph::Load(script, path, error))
			{
				Message = "Can't load " + path.filename().string() + ": " + error;

				return;
			}

			Current = std::move(script);
			CurrentPath = path;
			ScopePath.clear();
			ScopeScroll.clear();
			Dirty = false;
			SelectedNode = NoNode;
			SelectedLink.reset();
			Scroll = { 0.0f, 0.0f };
			LastRunID = 0;
			Message = "Loaded " + path.filename().string();
		}

		void SaveScript()
		{
			if (CurrentPath.empty())
			{
				CurrentPath = Graph::GetScriptDirectory() / (SanitizeFileName(Current.Name) + ".domino");
			}

			if (Graph::Save(Current, CurrentPath))
			{
				Dirty = false;
				Message = "Saved " + CurrentPath.filename().string();
			}
			else
			{
				Message = "Can't save " + CurrentPath.string();
			}
		}

		void RunScript()
		{
			LastRunID = Runtime::Run(Current);
			Message = Runtime::IsRunning() ? "Started " + Current.Name : "Queued " + Current.Name + ", it starts with the game's next Domino update";
		}

		const Runtime::RunStatus* FindRun(const std::vector<Runtime::RunStatus>& runs, int id)
		{
			for (const Runtime::RunStatus& run : runs)
			{
				if (run.ID == id)
				{
					return &run;
				}
			}

			return nullptr;
		}

		std::string UniqueVariableName(const std::string& base)
		{
			std::string name = Graph::SanitizeVariableName(base);

			for (int i = 2; View().FindVariable(name); i++)
			{
				name = Graph::SanitizeVariableName(base) + std::to_string(i);
			}

			return name;
		}

		const Catalog::PropertyInfo* FindDataProperty(const Catalog::OperatorInfo* info, uint32_t propertyID)
		{
			if (!info || !info->DataClass)
			{
				return nullptr;
			}

			std::vector<const Catalog::PropertyInfo*> properties;
			Values::GetDataProperties(info->DataClass, properties);

			for (const Catalog::PropertyInfo* property : properties)
			{
				if (property->ID == propertyID)
				{
					return property;
				}
			}

			return nullptr;
		}

		// --- Value editors ---

		bool EditValue(const Catalog::PropertyInfo& property, std::string& text);

		// Type combo and value of a dynamic value text. suggested is the type the game's scripts use, offered first.
		bool EditDynamic(std::string& text, const Catalog::DominoTypeInfo* suggested)
		{
			Catalog::DominoTypeInfo type;
			std::string value;

			if (!Values::ParseDynamicText(text, type, value))
			{
				type = Catalog::DominoTypeInfo();
				value.clear();
			}

			bool changed = false;
			float width = ImGui::CalcItemWidth();
			float typeWidth = std::max(90.0f, width * 0.35f);
			ImGui::SetNextItemWidth(typeWidth);

			if (ImGui::BeginCombo("##Type", Values::GetTypeName(type).c_str()))
			{
				auto option = [&](const char* label, const Catalog::DominoTypeInfo& optionType)
				{
					if (ImGui::Selectable(label, optionType == type) && !(optionType == type))
					{
						type = optionType;
						value = Values::GetDefaultValue(type);
						changed = true;
					}
				};

				if (suggested && suggested->IsSet())
				{
					std::string label = Values::GetTypeName(*suggested) + " (used by the game)";
					option(label.c_str(), *suggested);
					ImGui::Separator();
				}

				for (const Values::TypeOption& entry : Values::GetTypeOptions())
				{
					option(entry.Name, entry.Type);
				}

				ImGui::EndCombo();
			}

			if (type.IsSet())
			{
				ImGui::SameLine();
				ImGui::SetNextItemWidth(std::max(40.0f, width - typeWidth - ImGui::GetStyle().ItemSpacing.x));
				ImGui::PushID("DynamicValue");
				changed |= EditValue(Values::MakeValueProperty(type), value);
				ImGui::PopID();
			}

			if (changed)
			{
				text = type.IsSet() ? Values::MakeDynamicText(type, value) : "";
			}

			return changed;
		}

		bool EditValue(const Catalog::PropertyInfo& property, std::string& text)
		{
			switch (property.Type)
			{
			case Catalog::Type_Bool:
			{
				bool value = text == "1";

				// On the right, where the other value editors end
				float right = ImGui::GetCursorPosX() + ImGui::CalcItemWidth() - ImGui::GetFrameHeight();
				ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right));

				if (ImGui::Checkbox("##Value", &value))
				{
					text = value ? "1" : "0";

					return true;
				}

				return false;
			}

			case Catalog::Type_Enum:
			{
				int32_t value = (int32_t)strtol(text.c_str(), nullptr, 0);
				const Catalog::EnumInfo* info = Catalog::FindEnum(property.TypeID);

				if (!info || info->Values.empty())
				{
					if (ImGui::InputInt("##Value", &value))
					{
						text = std::to_string(value);

						return true;
					}

					return false;
				}

				bool changed = false;

				if (ImGui::BeginCombo("##Value", EnumValueName(info, value).c_str()))
				{
					for (const Catalog::EnumValue& entry : info->Values)
					{
						if (ImGui::Selectable(entry.Name.c_str(), entry.Value == value))
						{
							text = std::to_string(entry.Value);
							changed = true;
						}
					}

					ImGui::EndCombo();
				}

				return changed;
			}

			case Catalog::Type_S8:
			case Catalog::Type_S8b:
			case Catalog::Type_U8:
			case Catalog::Type_S16:
			case Catalog::Type_U16:
			case Catalog::Type_S32:
			case Catalog::Type_U32:
			case Catalog::Type_S64:
			{
				int64_t value = strtoll(text.c_str(), nullptr, 0);

				if (ImGui::InputScalar("##Value", ImGuiDataType_S64, &value))
				{
					text = std::to_string(value);

					return true;
				}

				return false;
			}

			case Catalog::Type_U64:
			case Catalog::Type_U64b:
			{
				uint64_t value = strtoull(text.c_str(), nullptr, 0);

				if (ImGui::InputScalar("##Value", ImGuiDataType_U64, &value))
				{
					text = std::to_string(value);

					return true;
				}

				return false;
			}

			case Catalog::Type_Float:
			case Catalog::Type_Vector2:
			case Catalog::Type_Vector3:
			case Catalog::Type_Vector4:
			case Catalog::Type_Quaternion:
			{
				int count = property.Type == Catalog::Type_Float ? 1 : property.Type == Catalog::Type_Vector2 ? 2 : property.Type == Catalog::Type_Vector3 ? 3 : 4;
				float values[4] = {};
				const char* cursor = text.c_str();

				for (int i = 0; i < count; i++)
				{
					char* end = nullptr;
					values[i] = strtof(cursor, &end);
					cursor = end;
				}

				if (ImGui::DragScalarN("##Value", ImGuiDataType_Float, values, count, 0.01f, nullptr, nullptr, "%.3f"))
				{
					char buffer[128];
					int length = 0;

					for (int i = 0; i < count; i++)
					{
						length += sprintf_s(buffer + length, sizeof(buffer) - length, i ? " %.9g" : "%.9g", values[i]);
					}

					text = buffer;

					return true;
				}

				return false;
			}

			case Catalog::Type_Handle:
			{
				int mode = text == "player" ? 1 : (text.empty() || text == "none") ? 0 : 2;
				const char* modes[] = { "None", "Player", "Object ID" };
				bool changed = false;

				ImGui::SetNextItemWidth(mode == 2 ? ImGui::GetContentRegionAvail().x * 0.45f : ImGui::GetContentRegionAvail().x);

				if (ImGui::Combo("##Mode", &mode, modes, 3))
				{
					text = mode == 0 ? "none" : mode == 1 ? "player" : "0";
					changed = true;
				}

				if (mode == 2)
				{
					ImGui::SameLine();
					uint64_t id = strtoull(text.c_str(), nullptr, 0);
					ImGui::SetNextItemWidth(-FLT_MIN);

					if (ImGui::InputScalar("##ID", ImGuiDataType_U64, &id))
					{
						text = std::to_string(id);
						changed = true;
					}
				}

				return changed;
			}

			case Catalog::Type_String:
			{
				char buffer[512];
				strncpy_s(buffer, text.c_str(), _TRUNCATE);

				if (ImGui::InputText("##Value", buffer, sizeof(buffer)))
				{
					text = buffer;

					return true;
				}

				return false;
			}

			case Catalog::Type_Object:
				if (Values::IsDynamic(property))
				{
					return EditDynamic(text, nullptr);
				}

				return false;

			default:
				return false;
			}
		}

		// --- Canvas ---

		NodeLayout LayoutVariableNode(const Graph::Node& node, ImVec2 origin)
		{
			NodeLayout layout;
			layout.ID = node.ID;
			std::string title = "Variable " + node.Variable;
			float width = std::max(MinNodeWidth, ImGui::CalcTextSize(title.c_str()).x + 24.0f);
			layout.Min = origin + ImVec2(node.X, node.Y);
			layout.Max = layout.Min + ImVec2(width, HeaderHeight + RowHeight * 2 + 4.0f);

			float y = layout.Min.y + HeaderHeight + RowHeight * 0.5f;
			layout.Pins.push_back({ Graph::ValuePinID, "Set", { layout.Min.x, y }, false, true });
			layout.Pins.push_back({ Graph::ValuePinID, "Get", { layout.Max.x, y }, true, true });

			return layout;
		}

		NodeLayout LayoutOperatorNode(const Graph::Node& node, ImVec2 origin)
		{
			const Catalog::OperatorInfo* info = Catalog::FindOperator(node.ClassID);
			std::string title = info ? info->Label : Catalog::GetNameOrHash(node.ClassID);

			// Same title as RenderCanvas draws
			title += TitleSuffix(node);

			struct Row
			{
				uint32_t ID;
				std::string Name;
			};

			std::vector<Row> inputs, outputs, dataInputs, dataOutputs;

			for (const Catalog::PortInfo& port : Graph::GetPorts(node))
			{
				(Graph::GetDirection(node, port) == Catalog::PortDirection::Out ? outputs : inputs).push_back({ port.ID, port.Name });
			}

			for (auto& [propertyID, direction] : node.Pins)
			{
				std::string name = Catalog::GetNameOrHash(propertyID);

				if ((uint8_t)direction & 1)
				{
					dataInputs.push_back({ propertyID, name });
				}

				if ((uint8_t)direction & 2)
				{
					dataOutputs.push_back({ propertyID, name });
				}
			}

			// A scoped operator's inner script data
			for (const Graph::ScopeData& data : Graph::GetScopeData(node))
			{
				if ((uint8_t)data.Direction & 1)
				{
					dataInputs.push_back({ data.GetID(), data.Name });
				}

				if ((uint8_t)data.Direction & 2)
				{
					dataOutputs.push_back({ data.GetID(), data.Name });
				}
			}

			auto widest = [](const std::vector<Row>& rows)
			{
				float width = 0.0f;

				for (const Row& row : rows)
				{
					width = std::max(width, ImGui::CalcTextSize(row.Name.c_str()).x);
				}

				return width;
			};

			float width = std::max({ MinNodeWidth, ImGui::CalcTextSize(title.c_str()).x + 24.0f, widest(inputs) + widest(outputs) + 48.0f,
				widest(dataInputs) + widest(dataOutputs) + 48.0f });
			size_t flowRows = std::max<size_t>({ inputs.size(), outputs.size(), 1 });
			size_t dataRows = std::max(dataInputs.size(), dataOutputs.size());
			float dataTop = HeaderHeight + RowHeight * flowRows + (dataRows ? 6.0f : 0.0f);

			NodeLayout layout;
			layout.ID = node.ID;
			layout.Min = origin + ImVec2(node.X, node.Y);
			// One extra row for the live state
			layout.Max = layout.Min + ImVec2(width, dataTop + RowHeight * (dataRows + 1) + 4.0f);

			auto addRows = [&](const std::vector<Row>& rows, float top, bool output, bool data)
			{
				for (size_t i = 0; i < rows.size(); i++)
				{
					float x = output ? layout.Max.x : layout.Min.x;
					layout.Pins.push_back({ rows[i].ID, rows[i].Name, { x, layout.Min.y + top + RowHeight * (i + 0.5f) }, output, data });
				}
			};

			addRows(inputs, HeaderHeight, false, false);
			addRows(outputs, HeaderHeight, true, false);
			addRows(dataInputs, dataTop, false, true);
			addRows(dataOutputs, dataTop, true, true);

			return layout;
		}

		std::vector<NodeLayout> ComputeLayouts(ImVec2 origin)
		{
			std::vector<NodeLayout> layouts;
			const Graph::Script& script = View();

			struct Row
			{
				uint32_t ID;
				std::string Name;
			};

			// Flow rows, then data rows below a gap, all on one side
			auto layoutAnchors = [&](int id, float x, float y, const std::vector<Row>& flow, const std::vector<Row>& data, bool output)
			{
				NodeLayout layout;
				layout.ID = id;
				layout.Min = origin + ImVec2(x, y);
				float width = 110.0f;

				for (const std::vector<Row>* rows : { &flow, &data })
				{
					for (const Row& row : *rows)
					{
						width = std::max(width, ImGui::CalcTextSize(row.Name.c_str()).x + 40.0f);
					}
				}

				float pinX = output ? layout.Min.x + width : layout.Min.x;
				float pinY = layout.Min.y + HeaderHeight + RowHeight * 0.5f;

				for (const Row& row : flow)
				{
					layout.Pins.push_back({ row.ID, row.Name, { pinX, pinY }, output, false });
					pinY += RowHeight;
				}

				if (!data.empty())
				{
					pinY += 6.0f;
				}

				for (const Row& row : data)
				{
					layout.Pins.push_back({ row.ID, row.Name, { pinX, pinY }, output, true });
					pinY += RowHeight;
				}

				layout.Max = ImVec2(layout.Min.x + width, std::max(pinY - RowHeight * 0.5f + 6.0f, layout.Min.y + HeaderHeight + RowHeight + 6.0f));

				return layout;
			};

			// Start: the anchors the operator triggers and the data it passes in, all outputs
			std::vector<Row> startFlow, startData;

			for (const Graph::ScopeAnchor& input : Graph::GetInputs(script))
			{
				startFlow.push_back({ input.ID, input.Name });
			}

			for (const Graph::ScopeArgument& argument : Graph::GetArguments(script))
			{
				startData.push_back({ argument.ID, argument.Name });
			}

			for (const Graph::ScopeData& data : script.Data)
			{
				if ((uint8_t)data.Direction & 1)
				{
					startData.push_back({ data.GetID(), data.Name });
				}
			}

			layouts.push_back(layoutAnchors(Graph::StartNodeID, script.StartX, script.StartY, startFlow, startData, true));

			// Return: the anchors that return to the operator and the data written back, all inputs
			if (Graph::HasEndNode(script))
			{
				std::vector<Row> endFlow, endData;

				for (const Graph::ScopeAnchor& output : Graph::GetOutputs(script))
				{
					endFlow.push_back({ output.ID, output.Name });
				}

				for (const Graph::ScopeData& data : script.Data)
				{
					if ((uint8_t)data.Direction & 2)
					{
						endData.push_back({ data.GetID(), data.Name });
					}
				}

				layouts.push_back(layoutAnchors(Graph::EndNodeID, script.EndX, script.EndY, endFlow, endData, false));
			}

			for (const Graph::Node& node : script.Nodes)
			{
				layouts.push_back(node.IsVariable() ? LayoutVariableNode(node, origin) : LayoutOperatorNode(node, origin));
			}

			return layouts;
		}

		const NodeLayout* FindLayout(const std::vector<NodeLayout>& layouts, int id)
		{
			for (const NodeLayout& layout : layouts)
			{
				if (layout.ID == id)
				{
					return &layout;
				}
			}

			return nullptr;
		}

		Hit HitTest(const std::vector<NodeLayout>& layouts, ImVec2 mouse)
		{
			// Last drawn is on top
			for (auto layout = layouts.rbegin(); layout != layouts.rend(); ++layout)
			{
				for (const PinLayout& pin : layout->Pins)
				{
					if (DistanceSquared(pin.Position, mouse) <= PinHitRadius * PinHitRadius)
					{
						return { &*layout, &pin };
					}
				}

				if (mouse.x >= layout->Min.x && mouse.x <= layout->Max.x && mouse.y >= layout->Min.y && mouse.y <= layout->Max.y)
				{
					return { &*layout, nullptr };
				}
			}

			return {};
		}

		// The control points of a link's curve
		void GetLinkCurve(ImVec2 from, ImVec2 to, ImVec2 (&points)[4])
		{
			float offset = std::max(40.0f, std::fabs(to.x - from.x) * 0.5f);
			points[0] = from;
			points[1] = from + ImVec2(offset, 0.0f);
			points[2] = to - ImVec2(offset, 0.0f);
			points[3] = to;
		}

		void DrawLink(ImDrawList* drawList, ImVec2 from, ImVec2 to, ImU32 color, float thickness = 2.0f)
		{
			ImVec2 points[4];
			GetLinkCurve(from, to, points);
			drawList->AddBezierCubic(points[0], points[1], points[2], points[3], color, thickness);
		}

		// Distance from the mouse to a link's curve, sampled
		float LinkDistanceSquared(ImVec2 from, ImVec2 to, ImVec2 mouse)
		{
			constexpr int Segments = 24;
			ImVec2 points[4];
			GetLinkCurve(from, to, points);
			ImVec2 previous = from;
			float best = FLT_MAX;

			for (int i = 1; i <= Segments; i++)
			{
				float t = (float)i / Segments, u = 1.0f - t;
				float a = u * u * u, b = 3.0f * u * u * t, c = 3.0f * u * t * t, d = t * t * t;
				ImVec2 point(a * points[0].x + b * points[1].x + c * points[2].x + d * points[3].x,
					a * points[0].y + b * points[1].y + c * points[2].y + d * points[3].y);

				// Closest point on the segment
				ImVec2 segment = point - previous;
				float length = segment.x * segment.x + segment.y * segment.y;
				float along = length > 0.0f ? std::clamp(((mouse.x - previous.x) * segment.x + (mouse.y - previous.y) * segment.y) / length, 0.0f, 1.0f) : 0.0f;
				best = std::min(best, DistanceSquared(previous + ImVec2(segment.x * along, segment.y * along), mouse));
				previous = point;
			}

			return best;
		}

		// The link under the mouse (within a few pixels of its curve), nullptr if none
		const Graph::Link* HitLink(const std::vector<NodeLayout>& layouts, ImVec2 mouse)
		{
			constexpr float LinkHitDistance = 6.0f;
			const Graph::Link* hit = nullptr;
			float best = LinkHitDistance * LinkHitDistance;

			for (const Graph::Link& link : View().Links)
			{
				const NodeLayout* from = FindLayout(layouts, link.FromNode);
				const NodeLayout* to = FindLayout(layouts, link.ToNode);
				const PinLayout* fromPin = from ? from->FindPin(link.FromPort, true, link.Data) : nullptr;
				const PinLayout* toPin = to ? to->FindPin(link.ToPort, false, link.Data) : nullptr;

				if (fromPin && toPin)
				{
					float distance = LinkDistanceSquared(fromPin->Position, toPin->Position, mouse);

					if (distance <= best)
					{
						best = distance;
						hit = &link;
					}
				}
			}

			return hit;
		}

		void RemoveLink(const Graph::Link& link)
		{
			std::erase(View().Links, link);
			Dirty = true;
		}

		void DrawPin(ImDrawList* drawList, const PinLayout& pin)
		{
			if (pin.Data)
			{
				ImVec2 half(PinRadius - 0.5f, PinRadius - 0.5f);
				drawList->AddRectFilled(pin.Position - half, pin.Position + half, DataPin);
			}
			else
			{
				drawList->AddCircleFilled(pin.Position, PinRadius, pin.Output ? OutputPin : InputPin);
			}
		}

		void MoveNode(int id, float dx, float dy)
		{
			if (id == Graph::StartNodeID)
			{
				View().StartX += dx;
				View().StartY += dy;
			}
			else if (id == Graph::EndNodeID)
			{
				View().EndX += dx;
				View().EndY += dy;
			}
			else if (Graph::Node* node = View().FindNode(id))
			{
				node->X += dx;
				node->Y += dy;
			}

			Dirty = true;
		}

		void BringToFront(int id)
		{
			auto found = std::find_if(View().Nodes.begin(), View().Nodes.end(), [id](const Graph::Node& node) { return node.ID == id; });

			if (found != View().Nodes.end() && found + 1 != View().Nodes.end())
			{
				Graph::Node node = std::move(*found);
				View().Nodes.erase(found);
				View().Nodes.push_back(std::move(node));
			}
		}

		void FinishLink(const Hit& hit)
		{
			if (!hit.Pin || hit.Node->ID == DragNode || hit.Pin->Output == DragFromOutput || hit.Pin->Data != DragData)
			{
				return;
			}

			Graph::Link link;
			link.Data = DragData;

			if (DragFromOutput)
			{
				link.FromNode = DragNode;
				link.FromPort = DragPort;
				link.ToNode = hit.Node->ID;
				link.ToPort = hit.Pin->Port;
			}
			else
			{
				link.FromNode = hit.Node->ID;
				link.FromPort = hit.Pin->Port;
				link.ToNode = DragNode;
				link.ToPort = DragPort;
			}

			View().AddLink(link);
			Dirty = true;
		}

		void RenderAddPopup()
		{
			if (!ImGui::BeginPopup("AddNode"))
			{
				return;
			}

			if (ImGui::IsWindowAppearing())
			{
				AddFilter[0] = '\0';
				ImGui::SetKeyboardFocusHere();
			}

			ImGui::SetNextItemWidth(320.0f);
			ImGui::InputTextWithHint("##Filter", "Search operators and variables", AddFilter, sizeof(AddFilter));

			ImGui::BeginChild("Operators", ImVec2(320.0f, 380.0f));

			if (!View().Variables.empty())
			{
				ImGui::TextDisabled("Variables");

				for (const Graph::Variable& variable : View().Variables)
				{
					if (!ContainsInsensitive(variable.Name, AddFilter))
					{
						continue;
					}

					std::string label = "Variable " + variable.Name + "##Variable";

					if (ImGui::Selectable(label.c_str()))
					{
						Graph::Node& node = View().AddNode(Graph::VariableNodeClassID, AddPosition.x, AddPosition.y);
						node.Variable = variable.Name;
						SelectedNode = node.ID;
						Dirty = true;
						ImGui::CloseCurrentPopup();
					}
				}

				ImGui::Separator();
				ImGui::TextDisabled("Operators");
			}

			for (const Catalog::OperatorInfo& op : Catalog::GetOperators())
			{
				if (!ContainsInsensitive(op.Class->Name, AddFilter))
				{
					continue;
				}

				ImGui::PushID((int)op.Class->ID);

				if (ImGui::Selectable(op.Label.c_str()))
				{
					Graph::Node& node = View().AddNode(op.Class->ID, AddPosition.x, AddPosition.y);
					SelectedNode = node.ID;
					Dirty = true;
					ImGui::CloseCurrentPopup();
				}

				if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
				{
					ImGui::SetTooltip("%s\n%u ports, data %s", op.Class->Name.c_str(), (unsigned)op.Ports.size(), op.DataClass ? op.DataClass->Name.c_str() : "-");
				}

				ImGui::PopID();
			}

			ImGui::EndChild();
			ImGui::EndPopup();
		}

		void RenderNodePopup()
		{
			if (!ImGui::BeginPopup("NodeMenu"))
			{
				return;
			}

			if (PopupNode > 0)
			{
				Graph::Node* scoped = View().FindNode(PopupNode);

				if (scoped && Graph::GetScope(scoped->ClassID) && ImGui::MenuItem("Open inner script"))
				{
					OpenScope(ScopePath.size(), PopupNode);
					ImGui::EndPopup();

					return;
				}

				if (ImGui::MenuItem("Duplicate"))
				{
					if (Graph::Node* node = View().FindNode(PopupNode))
					{
						Graph::Node copy = *node;
						Graph::Node& added = View().AddNode(copy.ClassID, copy.X + 30.0f, copy.Y + 30.0f);
						added.Variable = copy.Variable;
						added.Values = copy.Values;
						added.Directions = copy.Directions;
						added.Pins = copy.Pins;
						added.Inner = copy.Inner;
						added.SubScript = copy.SubScript;
						added.Arguments = copy.Arguments;
						SelectedNode = added.ID;
						Dirty = true;
					}
				}

				if (ImGui::MenuItem("Delete", "Del"))
				{
					View().RemoveNode(PopupNode);
					SelectedNode = NoNode;
					Dirty = true;
				}
			}

			if (ImGui::MenuItem("Disconnect all"))
			{
				std::erase_if(View().Links, [](const Graph::Link& link) { return link.FromNode == PopupNode || link.ToNode == PopupNode; });
				Dirty = true;
			}

			ImGui::EndPopup();
		}

		void RenderPinPopup()
		{
			if (!ImGui::BeginPopup("PinMenu"))
			{
				return;
			}

			if (ImGui::MenuItem("Disconnect"))
			{
				View().RemoveLinksOf(PopupNode, PopupPort, PopupData);
				Dirty = true;
			}

			Graph::Node* node = View().FindNode(PopupNode);

			if (PopupData && node && !node->IsVariable() && ImGui::MenuItem("Remove data pin"))
			{
				node->Pins.erase(PopupPort);
				View().RemoveLinksOf(PopupNode, PopupPort, true);
				Dirty = true;
			}

			ImGui::EndPopup();
		}

		void RenderCanvas(ImVec2 size, const Runtime::RunStatus* live)
		{
			ImGui::BeginChild("Canvas", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove);

			ImDrawList* drawList = ImGui::GetWindowDrawList();
			ImVec2 canvasMin = ImGui::GetCursorScreenPos();
			ImVec2 canvasSize = ImGui::GetContentRegionAvail();
			ImVec2 canvasMax = canvasMin + canvasSize;

			ImGui::InvisibleButton("##Canvas", ImVec2(std::max(canvasSize.x, 1.0f), std::max(canvasSize.y, 1.0f)),
				ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
			bool hovered = ImGui::IsItemHovered();
			ImGuiIO& io = ImGui::GetIO();
			ImVec2 origin = canvasMin + Scroll;

			drawList->PushClipRect(canvasMin, canvasMax, true);

			constexpr float GridStep = 32.0f;

			for (float x = fmodf(Scroll.x, GridStep); x < canvasSize.x; x += GridStep)
			{
				drawList->AddLine(ImVec2(canvasMin.x + x, canvasMin.y), ImVec2(canvasMin.x + x, canvasMax.y), GridColor);
			}

			for (float y = fmodf(Scroll.y, GridStep); y < canvasSize.y; y += GridStep)
			{
				drawList->AddLine(ImVec2(canvasMin.x, canvasMin.y + y), ImVec2(canvasMax.x, canvasMin.y + y), GridColor);
			}

			std::vector<NodeLayout> layouts = ComputeLayouts(origin);
			Hit hit = hovered ? HitTest(layouts, io.MousePos) : Hit();
			// Links are under the nodes, only picked on empty canvas and not while dragging something
			const Graph::Link* hitLink = hovered && !hit.Node && Dragging == DragMode::None ? HitLink(layouts, io.MousePos) : nullptr;

			// Input
			if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			{
				SelectedLink.reset();

				if (hitLink)
				{
					SelectedLink = *hitLink;
					SelectedNode = NoNode;
				}
				else if (hit.Pin)
				{
					Dragging = DragMode::Link;
					DragNode = hit.Node->ID;
					DragPort = hit.Pin->Port;
					DragFromOutput = hit.Pin->Output;
					DragData = hit.Pin->Data;
				}
				else if (hit.Node)
				{
					Dragging = DragMode::Node;
					DragNode = hit.Node->ID;
					SelectedNode = hit.Node->ID;
					BringToFront(hit.Node->ID);
				}
				else
				{
					Dragging = DragMode::Pan;
					SelectedNode = NoNode;
				}
			}
			else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
			{
				Dragging = DragMode::Pan;
			}

			// Double click a scoped operator to edit its inner script, after this frame's drawing
			int openScope = NoNode;

			if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hit.Node && !hit.Pin && hit.Node->ID > 0)
			{
				if (const Graph::Node* node = View().FindNode(hit.Node->ID); node && Graph::GetScope(node->ClassID))
				{
					openScope = node->ID;
				}
			}

			if (Dragging == DragMode::Node && ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)
				{
					MoveNode(DragNode, io.MouseDelta.x, io.MouseDelta.y);
				}
			}
			else if (Dragging == DragMode::Pan && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)))
			{
				Scroll = Scroll + io.MouseDelta;
			}
			else if (Dragging == DragMode::Link && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
			{
				FinishLink(HitTest(layouts, io.MousePos));
				Dragging = DragMode::None;
			}
			else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle) && Dragging != DragMode::Link)
			{
				Dragging = DragMode::None;
			}

			if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::GetMouseDragDelta(ImGuiMouseButton_Right).x == 0.0f)
			{
				if (hit.Pin)
				{
					PopupNode = hit.Node->ID;
					PopupPort = hit.Pin->Port;
					PopupData = hit.Pin->Data;
					ImGui::OpenPopup("PinMenu");
				}
				else if (hit.Node)
				{
					PopupNode = hit.Node->ID;
					SelectedNode = hit.Node->ID;
					ImGui::OpenPopup("NodeMenu");
				}
				else if (hitLink)
				{
					PopupLink = *hitLink;
					SelectedLink = *hitLink;
					ImGui::OpenPopup("LinkMenu");
				}
				else
				{
					AddPosition = io.MousePos - origin;
					ImGui::OpenPopup("AddNode");
				}
			}

			if (ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Delete))
			{
				if (SelectedLink)
				{
					RemoveLink(*SelectedLink);
					SelectedLink.reset();
					hitLink = nullptr;
				}
				else if (SelectedNode > 0)
				{
					View().RemoveNode(SelectedNode);
					SelectedNode = NoNode;
					Dirty = true;
					hitLink = nullptr;
					layouts = ComputeLayouts(origin);
				}
			}

			// Links, the hovered and the selected one highlighted
			for (const Graph::Link& link : View().Links)
			{
				const NodeLayout* from = FindLayout(layouts, link.FromNode);
				const NodeLayout* to = FindLayout(layouts, link.ToNode);
				const PinLayout* fromPin = from ? from->FindPin(link.FromPort, true, link.Data) : nullptr;
				const PinLayout* toPin = to ? to->FindPin(link.ToPort, false, link.Data) : nullptr;

				if (fromPin && toPin)
				{
					bool selected = SelectedLink && *SelectedLink == link;
					bool highlighted = selected || (hitLink && *hitLink == link);
					DrawLink(drawList, fromPin->Position, toPin->Position, selected ? Gold : link.Data ? DataLinkColor : LinkColor, highlighted ? 3.5f : 2.0f);
				}
			}

			if (hitLink)
			{
				ImGui::SetTooltip("Click to select, Delete or right click to remove");
			}

			if (Dragging == DragMode::Link)
			{
				if (const NodeLayout* from = FindLayout(layouts, DragNode))
				{
					if (const PinLayout* pin = from->FindPin(DragPort, DragFromOutput, DragData))
					{
						if (pin->Output)
						{
							DrawLink(drawList, pin->Position, io.MousePos, Gold);
						}
						else
						{
							DrawLink(drawList, io.MousePos, pin->Position, Gold);
						}
					}
				}
			}

			// Nodes
			const Catalog::EnumInfo* stateEnum = GetOperatorStateEnum();

			for (const NodeLayout& layout : layouts)
			{
				bool isStart = layout.ID == Graph::StartNodeID;
				bool isEnd = layout.ID == Graph::EndNodeID;
				bool inner = !ScopePath.empty();
				const Graph::Node* node = isStart || isEnd ? nullptr : View().FindNode(layout.ID);
				bool isVariable = node && node->IsVariable();
				const Catalog::OperatorInfo* info = node && !isVariable ? Catalog::FindOperator(node->ClassID) : nullptr;
				const Runtime::NodeStatus* status = nullptr;

				if (live && node)
				{
					if (auto found = live->Nodes.find(node->ID); found != live->Nodes.end())
					{
						status = &found->second;
					}
				}

				bool active = status && status->State > 0;
				ImU32 border = active ? ActiveBorder : layout.ID == SelectedNode ? Gold : NodeBorder;
				ImU32 header = isStart || isEnd ? StartHeader : isVariable ? VariableHeader : NodeHeader;

				drawList->AddRectFilled(layout.Min, layout.Max, NodeBackground, 4.0f);
				drawList->AddRectFilled(layout.Min, ImVec2(layout.Max.x, layout.Min.y + HeaderHeight), header, 4.0f, ImDrawFlags_RoundCornersTop);
				drawList->AddRect(layout.Min, layout.Max, border, 4.0f, 0, layout.ID == SelectedNode || active ? 2.0f : 1.0f);

				std::string title = isStart ? (inner ? "Inner start" : "Script start") : isEnd ? "Return" : isVariable ? "Variable " + node->Variable
					: info ? info->Label : "Unknown operator";

				if (node)
				{
					title += TitleSuffix(*node);
				}

				drawList->AddText(layout.Min + ImVec2(8.0f, 4.0f), Gold, title.c_str());

				bool separatorDrawn = false;

				for (const PinLayout& pin : layout.Pins)
				{
					if (pin.Data && !separatorDrawn && !isVariable)
					{
						float y = pin.Position.y - RowHeight * 0.5f - 3.0f;
						drawList->AddLine(ImVec2(layout.Min.x + 4.0f, y), ImVec2(layout.Max.x - 4.0f, y), Separator);
						separatorDrawn = true;
					}

					DrawPin(drawList, pin);

					ImVec2 textSize = ImGui::CalcTextSize(pin.Name.c_str());
					ImVec2 textPosition = pin.Output ? ImVec2(pin.Position.x - 10.0f - textSize.x, pin.Position.y - textSize.y * 0.5f)
						: ImVec2(pin.Position.x + 10.0f, pin.Position.y - textSize.y * 0.5f);

					// The script's own start has one port, Start
					if (!isStart || inner)
					{
						drawList->AddText(textPosition, pin.Data ? IM_COL32(200, 230, 190, 255) : IM_COL32_WHITE, pin.Name.c_str());
					}
				}

				if (isVariable)
				{
					std::string value;

					if (live)
					{
						if (auto found = live->Variables.find(node->Variable); found != live->Variables.end())
						{
							value = "= " + DynamicValueOnly(found->second);
						}
					}
					else if (const Graph::Variable* variable = View().FindVariable(node->Variable))
					{
						value = "initial " + DynamicValueOnly(variable->Value);
					}
					else
					{
						value = "no such variable";
					}

					drawList->AddText(ImVec2(layout.Min.x + 8.0f, layout.Max.y - RowHeight), live ? ActiveBorder : TextDim, value.c_str());
				}
				else if (status && status->State >= 0)
				{
					char text[96];
					sprintf_s(text, "%s  x%u", EnumValueName(stateEnum, status->State).c_str(), status->ExecutionCount);
					drawList->AddText(ImVec2(layout.Min.x + 8.0f, layout.Max.y - RowHeight), active ? ActiveBorder : TextDim, text);
				}
			}

			if (hit.Pin && Dragging == DragMode::None)
			{
				ImGui::SetTooltip("%s (%s %s)\nDrag to another %s to link, right click for options", hit.Pin->Name.c_str(), hit.Pin->Data ? "data" : "flow",
					hit.Pin->Output ? "output" : "input", hit.Pin->Data ? "data pin" : "port");
			}

			drawList->PopClipRect();

			if (View().Nodes.empty())
			{
				drawList->AddText(canvasMin + ImVec2(12.0f, canvasSize.y - 24.0f), TextDim, ScopePath.empty()
					? "Right click to add an operator, drag from Start to an input to trigger it when the script starts"
					: "Inner script: link the start node's anchors to the operators to run, and their outputs to the Return node");
			}

			RenderAddPopup();
			RenderNodePopup();
			RenderPinPopup();

			if (ImGui::BeginPopup("LinkMenu"))
			{
				if (ImGui::MenuItem("Delete link", "Del"))
				{
					RemoveLink(PopupLink);
					SelectedLink.reset();
				}

				ImGui::EndPopup();
			}

			ImGui::EndChild();

			if (openScope != NoNode)
			{
				OpenScope(ScopePath.size(), openScope);
			}
		}

		// --- Inspector ---

		void PropertyLabel(const std::string& name, bool highlighted)
		{
			ImGui::AlignTextToFramePadding();

			if (highlighted)
			{
				ImGui::TextColored(ImColor(Gold), "%s", name.c_str());
			}
			else
			{
				ImGui::TextUnformatted(name.c_str());
			}

			// Values line up at LabelWidth, a label that reaches past it (long names, indented embedded properties) pushes
			// its value to the right instead of being drawn under it
			float labelEnd = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetScrollX() + ImGui::GetStyle().ItemSpacing.x;
			ImGui::SameLine(std::max(LabelWidth, labelEnd));
		}

		bool ResetButton(bool show)
		{
			if (!show)
			{
				return false;
			}

			ImGui::SameLine();
			bool clicked = ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.0f));
			cp::Gui::Tooltip("Back to the class default");

			return clicked;
		}

		void RenderProperties(Graph::Node& node, const Catalog::OperatorInfo* info, bool isData, const std::vector<const Catalog::PropertyInfo*>& properties,
			std::vector<uint32_t>& path, const uint8_t* prototype, int depth)
		{
			for (const Catalog::PropertyInfo* property : properties)
			{
				if (!(property->Flags & Catalog::PropertyPersistent) || (property->Flags & Catalog::PropertyVirtual))
				{
					continue;
				}

				ImGui::PushID((int)property->ID);
				path.push_back(property->ID);

				const uint8_t* address = prototype ? prototype + property->Offset : nullptr;

				if (Values::IsEmbeddedObject(*property))
				{
					const Catalog::ClassInfo* embedded = Catalog::FindClass(property->TypeID);

					if (depth < 6 && ImGui::TreeNode("##Embedded", "%s", property->Name.c_str()))
					{
						std::vector<const Catalog::PropertyInfo*> children;
						Values::GetEmbeddedProperties(embedded, children);
						RenderProperties(node, info, isData, children, path, address, depth + 1);
						ImGui::TreePop();
					}
				}
				else if (!Values::IsEditable(*property))
				{
					ImGui::TextDisabled("%s (not editable)", property->Name.c_str());
				}
				else
				{
					std::string key = Graph::MakeValueKey(isData, path);
					auto found = node.Values.find(key);
					bool overridden = found != node.Values.end();
					std::string text = overridden ? found->second : address ? Values::Read(address, *property) : "";

					PropertyLabel(property->Name, overridden);

					float resetWidth = overridden ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x : 0.0f;
					ImGui::BeginGroup();
					ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x - resetWidth);

					bool changed = false;

					if (Values::IsDynamic(*property))
					{
						Catalog::DominoTypeInfo learned;
						bool hasLearned = isData && depth == 0 && info && info->DataClass && Catalog::GetLearnedDynamicType(info->DataClass->ID, property->ID, learned);
						changed = EditDynamic(text, hasLearned ? &learned : nullptr);
					}
					else
					{
						changed = EditValue(*property, text);
					}

					ImGui::PopItemWidth();
					ImGui::EndGroup();

					if (changed)
					{
						node.Values[key] = text;
						Dirty = true;
					}

					if (ResetButton(overridden))
					{
						node.Values.erase(key);
						Dirty = true;
					}
				}

				path.pop_back();
				ImGui::PopID();
			}
		}

		void RenderDataPins(Graph::Node& node, const Catalog::OperatorInfo* info)
		{
			std::vector<const Catalog::PropertyInfo*> properties;
			Values::GetDataProperties(info->DataClass, properties);

			// The inner script's data are pins of their own
			if (Graph::GetScope(node.ClassID) || node.IsSubScript())
			{
				std::erase_if(properties, [](const Catalog::PropertyInfo* property) { return property->Offset == Graph::ScopedDataArgumentsOffset; });
			}

			if (!ImGui::BeginTable("DataPins", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
			{
				return;
			}

			// Name, then the direction on the right
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Pin", ImGuiTableColumnFlags_WidthFixed, 80.0f);

			for (const Catalog::PropertyInfo* property : properties)
			{
				Catalog::ArgumentDirection learned = Catalog::GetLearnedArgument(info->Class->ID, property->ID);
				Catalog::ArgumentDirection known = Catalog::GetKnownArgument(info->Class->ID, property->ID);

				// Results the operator produces (Delay's ElapsedSeconds, ForLoop's Current, ...) are read only and not
				// persistent, they are pins without a value to set
				bool settable = (property->Flags & Catalog::PropertyPersistent) && !(property->Flags & Catalog::PropertyVirtual);

				if (!settable && learned == Catalog::ArgumentDirection::None && known == Catalog::ArgumentDirection::None)
				{
					continue;
				}

				ImGui::PushID((int)property->ID);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::AlignTextToFramePadding();
				ImGui::TextUnformatted(property->Name.c_str());

				ImGui::TableNextColumn();
				auto pin = node.Pins.find(property->ID);
				int direction = pin != node.Pins.end() ? (int)pin->second : 0;
				const char* directions[] = { "-", "In", "Out", "In/Out" };
				ImGui::SetNextItemWidth(-FLT_MIN);

				if (ImGui::Combo("##Pin", &direction, directions, 4))
				{
					if (direction)
					{
						node.Pins[property->ID] = (Catalog::ArgumentDirection)direction;
					}
					else
					{
						node.Pins.erase(property->ID);
					}

					// Links that don't fit the new direction are dropped
					std::erase_if(View().Links, [&node, property, direction](const Graph::Link& link)
					{
						bool asTarget = link.Data && link.ToNode == node.ID && link.ToPort == property->ID;
						bool asSource = link.Data && link.FromNode == node.ID && link.FromPort == property->ID;

						return (asTarget && !(direction & 1)) || (asSource && !(direction & 2));
					});

					Dirty = true;
				}

				ImGui::PopID();
			}

			ImGui::EndTable();
		}

		void RenderVariableEditor(Graph::Variable& variable, const Runtime::RunStatus* live, bool showName)
		{
			ImGui::PushID(variable.Name.c_str());

			if (showName)
			{
				PropertyLabel("Name", false);
				char name[64];
				strncpy_s(name, variable.Name.c_str(), _TRUNCATE);
				ImGui::SetNextItemWidth(-FLT_MIN);

				if (ImGui::InputText("##Name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue))
				{
					std::string newName = Graph::SanitizeVariableName(name);

					if (newName != variable.Name && !View().FindVariable(newName))
					{
						View().RenameVariable(variable.Name, newName);
						Dirty = true;
					}
				}

				cp::Gui::Tooltip("Press Enter to rename");
			}

			PropertyLabel("Initial value", false);
			ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);
			bool changed = EditDynamic(variable.Value, nullptr);
			ImGui::PopItemWidth();

			if (changed)
			{
				Dirty = true;
			}

			if (live)
			{
				if (auto found = live->Variables.find(variable.Name); found != live->Variables.end())
				{
					PropertyLabel("Current value", false);
					ImGui::TextColored(ImColor(ActiveBorder), "%s", DynamicValueOnly(found->second).c_str());
				}
			}

			ImGui::PopID();
		}

		void RenderVariables(const Runtime::RunStatus* live)
		{
			ImGui::TextColored(ImColor(Gold), "Variables");

			std::string remove;

			for (Graph::Variable& variable : View().Variables)
			{
				ImGui::PushID(variable.Name.c_str());
				bool open = ImGui::TreeNodeEx("##Variable", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap, "%s  (%s)", variable.Name.c_str(),
					[&]() { Catalog::DominoTypeInfo type; std::string value; return Values::ParseDynamicText(variable.Value, type, value) ? Values::GetTypeName(type) : std::string("no type"); }().c_str());
				ImGui::SameLine(ImGui::GetContentRegionAvail().x - 40.0f);

				if (ImGui::SmallButton("Delete"))
				{
					remove = variable.Name;
				}

				if (open)
				{
					RenderVariableEditor(variable, live, true);
					ImGui::TreePop();
				}

				ImGui::PopID();
			}

			if (!remove.empty())
			{
				View().RemoveVariable(remove);
				Dirty = true;
			}

			if (ImGui::Button("Add variable"))
			{
				Graph::Variable variable;
				variable.Name = UniqueVariableName("Variable");
				variable.Value = Values::MakeDynamicText(Values::GetTypeOptions()[1].Type, "0");
				View().Variables.push_back(variable);
				Dirty = true;
			}

			ImGui::Spacing();
			ImGui::TextWrapped("Add a variable node from the canvas menu (right click) to read (Get) or write (Set) a variable with data pins.");
		}

		// An embedded script's anchor renamed (to the new id) or removed (to 0): the inner script's links to its start or
		// end node and the outer script's links to the operator's port follow
		void ChangeAnchor(bool input, uint32_t from, uint32_t to)
		{
			auto change = [from, to](Graph::Script& script, int node)
			{
				auto uses = [from, node](const Graph::Link& link, bool fromSide)
				{
					return !link.Data && (fromSide ? link.FromNode == node && link.FromPort == from : link.ToNode == node && link.ToPort == from);
				};

				if (!to)
				{
					std::erase_if(script.Links, [&uses](const Graph::Link& link) { return uses(link, true) || uses(link, false); });

					return;
				}

				for (Graph::Link& link : script.Links)
				{
					if (uses(link, true))
					{
						link.FromPort = to;
					}

					if (uses(link, false))
					{
						link.ToPort = to;
					}
				}
			};

			change(View(), input ? Graph::StartNodeID : Graph::EndNodeID);

			// A script file's anchors: the scripts running it as a SubScript keep their links, they're dropped when built
			if (!ScopePath.empty())
			{
				change(ViewAt(ScopePath.size() - 1), ScopePath.back());
			}

			Dirty = true;
		}

		void RenderAnchorList(std::vector<std::string>& anchors, bool input)
		{
			int remove = -1;

			for (size_t i = 0; i < anchors.size(); i++)
			{
				ImGui::PushID((int)i);
				char name[64];
				strncpy_s(name, anchors[i].c_str(), _TRUNCATE);
				ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 70.0f);

				if (ImGui::InputText("##Name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue))
				{
					std::string newName = Graph::SanitizeAnchorName(name);
					// A script file's Start is always there
					bool reserved = input && !View().ScopeClassID && newName == "Start";

					if (newName != anchors[i] && !reserved && std::find(anchors.begin(), anchors.end(), newName) == anchors.end())
					{
						uint32_t from = Catalog::Crc32(anchors[i].c_str());
						anchors[i] = newName;
						ChangeAnchor(input, from, Catalog::Crc32(newName.c_str()));
					}
				}

				cp::Gui::Tooltip("Press Enter to rename");
				ImGui::SameLine();

				if (ImGui::Button("Delete"))
				{
					remove = (int)i;
				}

				ImGui::PopID();
			}

			if (remove >= 0)
			{
				uint32_t from = Catalog::Crc32(anchors[remove].c_str());
				anchors.erase(anchors.begin() + remove);
				ChangeAnchor(input, from, 0);
			}

			if (ImGui::Button(input ? "Add input" : "Add output"))
			{
				std::string base = input ? "In" : "Out";
				std::string name = base;

				for (int i = 2; std::find(anchors.begin(), anchors.end(), name) != anchors.end(); i++)
				{
					name = base + std::to_string(i);
				}

				anchors.push_back(name);
				Dirty = true;
			}
		}

		// Anchors and loop data of the start or end node of an inner script
		void RenderScopeAnchors(bool start)
		{
			Graph::Script& script = View();
			const Graph::ScopeInfo* scope = Graph::GetScope(script.ScopeClassID);

			if (!scope)
			{
				return;
			}

			ImGui::TextColored(ImColor(Gold), start ? "Inner start" : "Return");

			if (scope->Kind == Graph::ScopeKind::Embedded)
			{
				ImGui::TextWrapped(start ? "Each input is an input port of the operator, triggering it starts what its anchor here is linked to."
										 : "Each output is an output port of the operator, an inner operator triggering it ends the inner script with that port.");
				ImGui::Spacing();
				RenderAnchorList(start ? script.Inputs : script.Outputs, start);

				return;
			}

			if (!start)
			{
				ImGui::TextWrapped("Loop: the next iteration. Broken: ends the loop with its Broken output.%s Finishing without one of them ends the loop with Done.",
					scope->Outputs.size() > 2 ? " Done: ends the loop with Done." : "");

				return;
			}

			ImGui::TextWrapped("Start is triggered at every iteration, Break when the loop's Break input is (link it to whatever has to stop, then to "
				"Broken on the Return node).");

			if (scope->Arguments.empty())
			{
				return;
			}

			ImGui::Spacing();
			ImGui::TextColored(ImColor(Gold), "Data");

			for (const Graph::ScopeArgument& argument : Graph::GetArguments(script))
			{
				ImGui::PushID(argument.Name.c_str());
				PropertyLabel(argument.Name, false);

				const Graph::ScopeArgument* fixed = nullptr;

				for (const Graph::ScopeArgument& own : scope->Arguments)
				{
					if (own.ID == argument.ID && own.Type.IsSet())
					{
						fixed = &own;
					}
				}

				if (fixed)
				{
					ImGui::TextUnformatted(Values::GetTypeName(argument.Type).c_str());
				}
				else
				{
					ImGui::SetNextItemWidth(-FLT_MIN);

					if (ImGui::BeginCombo("##Type", Values::GetTypeName(argument.Type).c_str()))
					{
						for (const Values::TypeOption& option : Values::GetTypeOptions())
						{
							if (ImGui::Selectable(option.Name, option.Type == argument.Type))
							{
								script.ArgumentTypes[argument.Name] = Values::MakeDynamicText(option.Type, Values::GetDefaultValue(option.Type));
								Dirty = true;
							}
						}

						ImGui::EndCombo();
					}

					cp::Gui::Tooltip("The type of the Array's elements");
				}

				ImGui::PopID();
			}
		}

		// Inner script data renamed (to the new id) or removed (to 0): the data links of the start and Return nodes and of
		// the operator's pin follow. Links that don't fit a changed direction are dropped (keep: the direction's bits).
		void ChangeData(uint32_t from, uint32_t to, uint8_t keep)
		{
			auto change = [from, to, keep](Graph::Script& script, int sourceNode, int targetNode, bool outer)
			{
				// Outer: links into the pin feed it (In), links out of it read it (Out). Inner: the start node gives the
				// value (In), the Return node takes it (Out).
				uint8_t sourceBit = outer ? 2 : 1;
				uint8_t targetBit = outer ? 1 : 2;

				std::erase_if(script.Links, [&](const Graph::Link& link)
				{
					bool asSource = link.Data && link.FromNode == sourceNode && link.FromPort == from;
					bool asTarget = link.Data && link.ToNode == targetNode && link.ToPort == from;

					return (asSource && (!to || !(keep & sourceBit))) || (asTarget && (!to || !(keep & targetBit)));
				});

				for (Graph::Link& link : script.Links)
				{
					if (link.Data && link.FromNode == sourceNode && link.FromPort == from)
					{
						link.FromPort = to;
					}

					if (link.Data && link.ToNode == targetNode && link.ToPort == from)
					{
						link.ToPort = to;
					}
				}
			};

			change(View(), Graph::StartNodeID, Graph::EndNodeID, false);

			if (!ScopePath.empty())
			{
				int outerNode = ScopePath.back();
				change(ViewAt(ScopePath.size() - 1), outerNode, outerNode, true);
			}

			Dirty = true;
		}

		// Names the data can't have: other data and the loop's own (Index, Item)
		bool IsDataNameFree(const Graph::Script& script, const std::string& name)
		{
			for (const Graph::ScopeArgument& argument : Graph::GetArguments(script))
			{
				if (argument.Name == name)
				{
					return false;
				}
			}

			return std::none_of(script.Data.begin(), script.Data.end(), [&name](const Graph::ScopeData& data) { return data.Name == name; });
		}

		// live: a running script file's data values
		void RenderScopeData(Graph::Script& script, const std::map<std::string, std::string>* live = nullptr)
		{
			ImGui::Spacing();
			ImGui::TextColored(ImColor(Gold), "Data in and out");
			ImGui::TextWrapped(script.ScopeClassID ? "Each one is a data pin of the operator. In: read it from this node. Out: write it through the Return "
				"node, it goes out after the inner script ran." : "The script's arguments, data pins of a SubScript running it. Run on its own, "
				"In data starts with the value set here. Out: write it through the Return node.");

			int remove = -1;

			for (size_t i = 0; i < script.Data.size(); i++)
			{
				Graph::ScopeData& data = script.Data[i];
				ImGui::PushID((int)i);
				ImGui::Separator();

				PropertyLabel("Name", false);
				char name[64];
				strncpy_s(name, data.Name.c_str(), _TRUNCATE);
				ImGui::SetNextItemWidth(-FLT_MIN);

				if (ImGui::InputText("##Name", name, sizeof(name), ImGuiInputTextFlags_EnterReturnsTrue))
				{
					std::string newName = Graph::SanitizeAnchorName(name);

					if (newName != data.Name && IsDataNameFree(script, newName))
					{
						uint32_t from = data.GetID();
						data.Name = newName;
						ChangeData(from, data.GetID(), (uint8_t)data.Direction);
					}
				}

				cp::Gui::Tooltip("Press Enter to rename");

				PropertyLabel("Direction", false);
				int direction = (int)data.Direction - 1;
				const char* directions[] = { "In", "Out", "In/Out" };
				ImGui::SetNextItemWidth(-FLT_MIN);

				if (ImGui::Combo("##Direction", &direction, directions, 3))
				{
					data.Direction = (Catalog::ArgumentDirection)(direction + 1);
					ChangeData(data.GetID(), data.GetID(), (uint8_t)data.Direction);
				}

				PropertyLabel("Value", false);
				ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);

				if (EditDynamic(data.Value, nullptr))
				{
					Dirty = true;
				}

				ImGui::PopItemWidth();
				cp::Gui::Tooltip(script.ScopeClassID ? "The type, and the value while the operator's pin isn't linked"
					: "The type, and the value while a SubScript's pin isn't linked or the script is run on its own");

				if (live)
				{
					if (auto found = live->find(data.Name); found != live->end())
					{
						PropertyLabel("Current value", false);
						ImGui::TextColored(ImColor(ActiveBorder), "%s", DynamicValueOnly(found->second).c_str());
					}
				}

				if (ImGui::SmallButton("Delete"))
				{
					remove = (int)i;
				}

				ImGui::PopID();
			}

			if (remove >= 0)
			{
				uint32_t id = script.Data[remove].GetID();
				script.Data.erase(script.Data.begin() + remove);
				ChangeData(id, 0, 0);
			}

			if (ImGui::Button("Add data"))
			{
				std::string name = "Data";

				for (int i = 2; !IsDataNameFree(script, name); i++)
				{
					name = "Data" + std::to_string(i);
				}

				Graph::ScopeData data;
				data.Name = name;
				data.Value = Values::MakeDynamicText(Values::GetTypeOptions()[1].Type, "0");
				script.Data.push_back(data);
				Dirty = true;
			}
		}

		// The start or end node of an inner script
		void RenderScopeNode(bool start)
		{
			RenderScopeAnchors(start);

			if (start)
			{
				RenderScopeData(View());
			}
			else if (!View().Data.empty())
			{
				ImGui::Spacing();
				ImGui::TextWrapped("Link to the data pins here to write the Out data, it's passed to the operator's pins after each execution.");
			}
		}

		// The values a SubScript node passes to the file's In data while their pins aren't linked, the file's own by default
		void RenderSubScriptArguments(Graph::Node& node, const Graph::Script& subScript)
		{
			bool any = false;

			for (const Graph::ScopeData& data : subScript.Data)
			{
				if (!((uint8_t)data.Direction & 1))
				{
					continue;
				}

				if (!any)
				{
					ImGui::Spacing();
					ImGui::TextColored(ImColor(Gold), "Script data");
					any = true;
				}

				Catalog::DominoTypeInfo fileType, ownType;
				std::string fileValue, ownValue;

				if (!Values::ParseDynamicText(data.Value, fileType, fileValue) || !fileType.IsSet())
				{
					continue;
				}

				// A value of another type is from before the file's type changed
				auto own = node.Arguments.find(data.Name);
				bool overridden = own != node.Arguments.end() && Values::ParseDynamicText(own->second, ownType, ownValue) && ownType == fileType;
				std::string value = overridden ? ownValue : fileValue;
				uint32_t id = data.GetID();
				bool linked = std::any_of(View().Links.begin(), View().Links.end(),
					[&](const Graph::Link& link) { return link.Data && link.ToNode == node.ID && link.ToPort == id; });

				ImGui::PushID(data.Name.c_str());
				PropertyLabel(data.Name, false);

				if (linked)
				{
					ImGui::TextDisabled("linked");
				}
				else
				{
					ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - (overridden ? 60.0f : 0.0f));

					if (EditValue(Values::MakeValueProperty(fileType), value))
					{
						node.Arguments[data.Name] = Values::MakeDynamicText(fileType, value);
						Dirty = true;
					}

					cp::Gui::Tooltip(Values::GetTypeName(fileType).c_str());

					if (overridden)
					{
						ImGui::SameLine();

						if (ImGui::Button("Reset"))
						{
							node.Arguments.erase(data.Name);
							Dirty = true;
						}

						cp::Gui::Tooltip(("Back to the value set in " + node.SubScript).c_str());
					}
				}

				ImGui::PopID();
			}
		}

		// The script file a SubScript node runs. True if that file was opened in place of the current one.
		bool RenderSubScriptPicker(Graph::Node& node)
		{
			PropertyLabel("Script", false);
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 60.0f);

			if (ImGui::BeginCombo("##SubScript", node.SubScript.empty() ? "(none)" : node.SubScript.c_str()))
			{
				for (const std::filesystem::path& path : Graph::ListScripts())
				{
					std::string name = path.stem().string();

					// It would run itself
					if (!CurrentPath.empty() && path == CurrentPath)
					{
						continue;
					}

					if (ImGui::Selectable(name.c_str(), name == node.SubScript))
					{
						node.SubScript = name;
						Dirty = true;
					}
				}

				ImGui::EndCombo();
			}

			ImGui::SameLine();
			ImGui::BeginDisabled(node.SubScript.empty());
			bool open = ImGui::Button("Open");
			ImGui::EndDisabled();

			std::shared_ptr<const Graph::Script> subScript = Graph::GetSubScript(node);

			if (!node.SubScript.empty() && !subScript)
			{
				ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s.domino doesn't load", node.SubScript.c_str());
			}
			else
			{
				ImGui::TextDisabled("Its start node's ports and data, and its Return node's, are this node's");
			}

			if (subScript)
			{
				RenderSubScriptArguments(node, *subScript);
			}

			if (!open)
			{
				return false;
			}

			if (Dirty)
			{
				Message = "Save this script before opening " + node.SubScript;

				return false;
			}

			LoadScript(Graph::GetScriptDirectory() / (node.SubScript + ".domino"));

			return true;
		}

		void RenderInspector(const Runtime::RunStatus* live)
		{
			ImGui::BeginChild("Inspector", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);

			Graph::Node* node = SelectedNode > 0 ? View().FindNode(SelectedNode) : nullptr;

			if ((SelectedNode == Graph::StartNodeID || SelectedNode == Graph::EndNodeID) && !ScopePath.empty())
			{
				RenderScopeNode(SelectedNode == Graph::StartNodeID);
				ImGui::EndChild();

				return;
			}

			if (SelectedNode == Graph::StartNodeID)
			{
				ImGui::TextColored(ImColor(Gold), "Script start");
				ImGui::TextWrapped("Fires once when the script starts. Link it to the inputs that should be triggered first.");
				ImGui::Spacing();

				Catalog::PropertyInfo owner = {};
				owner.Type = Catalog::Type_Handle;
				owner.TypeID = Catalog::EntityID;
				PropertyLabel("Owner entity", false);
				ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);
				ImGui::PushID("Owner");

				if (EditValue(owner, Current.Owner))
				{
					Dirty = true;
				}

				ImGui::PopID();
				ImGui::PopItemWidth();
				ImGui::TextWrapped("The entity the script runs on. Many operators take the world and positions from it without checking, "
					"keep it on the player unless the script needs another entity.");
				ImGui::Spacing();

				if (ImGui::CollapsingHeader("Inputs, outputs and data", Current.Data.empty() ? 0 : ImGuiTreeNodeFlags_DefaultOpen))
				{
					ImGui::TextWrapped("A SubScript node running this file has Start and these inputs as input ports, the outputs (on the Return "
						"node) as output ports and the data as data pins.");
					ImGui::Spacing();
					ImGui::PushID("Inputs");
					RenderAnchorList(Current.Inputs, true);
					ImGui::PopID();
					ImGui::Spacing();
					ImGui::PushID("Outputs");
					RenderAnchorList(Current.Outputs, false);
					ImGui::PopID();
					RenderScopeData(Current, live ? &live->Data : nullptr);
				}

				ImGui::EndChild();

				return;
			}

			if (SelectedNode == Graph::EndNodeID)
			{
				ImGui::TextColored(ImColor(Gold), "Return");
				ImGui::TextWrapped("Each output is an output port of a SubScript node running this file, an operator triggering it ends the script "
					"with that port. Out data linked here goes to the SubScript's pins.");
				ImGui::EndChild();

				return;
			}

			if (!node)
			{
				RenderVariables(live);
				ImGui::Separator();
				ImGui::TextDisabled("Select a node to edit it");
				ImGui::TextWrapped("Right click the canvas to add an operator. Drag from an output port (gold, right side) to an input port "
					"(blue, left side) to link them, click a link and press Delete (or right click it) to remove it. Data pins (green squares) are "
					"picked in a node's inspector and linked the same way. "
					"Drag empty space or use the middle mouse button to pan.");
				ImGui::EndChild();

				return;
			}

			if (node->IsVariable())
			{
				ImGui::TextColored(ImColor(Gold), "Variable node");
				ImGui::TextWrapped("Link its Get pin to data inputs to read the variable, link data outputs to its Set pin to write it.");

				PropertyLabel("Variable", false);
				ImGui::SetNextItemWidth(-FLT_MIN);

				if (ImGui::BeginCombo("##Variable", node->Variable.c_str()))
				{
					for (const Graph::Variable& variable : View().Variables)
					{
						if (ImGui::Selectable(variable.Name.c_str(), variable.Name == node->Variable))
						{
							node->Variable = variable.Name;
							Dirty = true;
						}
					}

					ImGui::EndCombo();
				}

				if (Graph::Variable* variable = View().FindVariable(node->Variable))
				{
					RenderVariableEditor(*variable, live, false);
				}
				else
				{
					ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "The script has no variable %s", node->Variable.c_str());
				}

				ImGui::EndChild();

				return;
			}

			const Catalog::OperatorInfo* info = Catalog::FindOperator(node->ClassID);

			if (!info)
			{
				ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Unknown operator %s", Catalog::GetNameOrHash(node->ClassID).c_str());
				ImGui::EndChild();

				return;
			}

			ImGui::TextColored(ImColor(Gold), "%s", info->Class->Name.c_str());
			ImGui::TextDisabled("Node %d, data %s", node->ID, info->DataClass ? info->DataClass->Name.c_str() : "-");

			if (const Graph::ScopeInfo* scope = Graph::GetScope(node->ClassID))
			{
				if (ImGui::Button(node->GetInner() ? "Open inner script" : "Create inner script"))
				{
					if (!node->GetInner())
					{
						node->EnsureInner();
						Dirty = true;
					}

					OpenScope(ScopePath.size(), node->ID);
					ImGui::EndChild();

					return;
				}

				ImGui::SameLine();
				ImGui::TextDisabled(scope->Kind == Graph::ScopeKind::Loop ? "(double click the node)" : "(its anchors are this node's ports)");
			}

			if (node->IsSubScript() && RenderSubScriptPicker(*node))
			{
				// Another file was opened, node is gone
				ImGui::EndChild();

				return;
			}

			if (live)
			{
				if (auto found = live->Nodes.find(node->ID); found != live->Nodes.end() && found->second.State >= 0)
				{
					ImGui::Text("State: %s, executed %u times", EnumValueName(GetOperatorStateEnum(), found->second.State).c_str(), found->second.ExecutionCount);
				}
			}

			if (ImGui::CollapsingHeader("Ports", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::BeginTable("Ports", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
				{
					ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
					ImGui::TableSetupColumn("Direction", ImGuiTableColumnFlags_WidthFixed, 70.0f);

					for (const Catalog::PortInfo& port : info->Ports)
					{
						ImGui::PushID((int)port.ID);
						ImGui::TableNextRow();
						ImGui::TableNextColumn();
						ImGui::AlignTextToFramePadding();
						ImGui::TextUnformatted(port.Name.c_str());

						ImGui::TableNextColumn();
						int direction = Graph::GetDirection(*node, port) == Catalog::PortDirection::Out ? 1 : 0;
						const char* directions[] = { "In", "Out" };
						ImGui::SetNextItemWidth(-FLT_MIN);

						if (ImGui::Combo("##Direction", &direction, directions, 2))
						{
							Catalog::PortDirection value = direction ? Catalog::PortDirection::Out : Catalog::PortDirection::In;

							if (value == port.Direction)
							{
								node->Directions.erase(port.ID);
							}
							else
							{
								node->Directions[port.ID] = value;
							}

							// Links that now go the wrong way are dropped
							View().RemoveLinksOf(node->ID, port.ID, false);
							Dirty = true;
						}

						ImGui::PopID();
					}

					ImGui::EndTable();
				}
			}

			if (info->DataClass && ImGui::CollapsingHeader("Data pins"))
			{
				RenderDataPins(*node, info);
			}

			std::vector<uint32_t> path;

			if (ImGui::CollapsingHeader("Operator", ImGuiTreeNodeFlags_DefaultOpen))
			{
				std::vector<const Catalog::PropertyInfo*> properties;
				Values::GetOperatorProperties(info->Class, properties);

				// The script reference is picked as a file
				if (node->IsSubScript())
				{
					std::erase_if(properties, [](const Catalog::PropertyInfo* property) { return property->Offset == Graph::SubScriptReferenceOffset; });
				}

				ImGui::PushID("Operator");

				if (properties.empty())
				{
					ImGui::TextDisabled("No properties");
				}

				RenderProperties(*node, info, false, properties, path, static_cast<const uint8_t*>(Runtime::GetPrototype(info->Class->ID)), 0);
				ImGui::PopID();
			}

			std::vector<const Catalog::PropertyInfo*> dataProperties;

			if (info->DataClass)
			{
				Values::GetDataProperties(info->DataClass, dataProperties);
			}

			// The inner script's data values are set through its data (Script data, the inner start node)
			bool scoped = Graph::GetScope(node->ClassID) || node->IsSubScript();

			if (scoped)
			{
				std::erase_if(dataProperties, [](const Catalog::PropertyInfo* property) { return property->Offset == Graph::ScopedDataArgumentsOffset; });
			}

			if (info->DataClass && !(scoped && dataProperties.empty()) && ImGui::CollapsingHeader("Data", ImGuiTreeNodeFlags_DefaultOpen))
			{
				std::vector<const Catalog::PropertyInfo*>& properties = dataProperties;
				ImGui::PushID("Data");

				if (properties.empty())
				{
					ImGui::TextDisabled("No properties");
				}

				RenderProperties(*node, info, true, properties, path, static_cast<const uint8_t*>(Runtime::GetPrototype(info->DataClass->ID)), 0);
				ImGui::PopID();
			}

			ImGui::EndChild();
		}

		// Script > ForLoop (3) > ..., each one goes back to that level
		void RenderBreadcrumb()
		{
			int open = -1;

			if (ImGui::SmallButton(Current.Name.c_str()))
			{
				open = 0;
			}

			const Graph::Script* script = &Current;

			for (size_t i = 0; i < ScopePath.size() && script; i++)
			{
				const Graph::Node* node = script->FindNode(ScopePath[i]);

				if (!node)
				{
					break;
				}

				const Catalog::OperatorInfo* info = Catalog::FindOperator(node->ClassID);
				char label[128];
				sprintf_s(label, "%s (%d)##Scope%u", info ? info->Label.c_str() : "Operator", node->ID, (unsigned)i);

				ImGui::SameLine();
				ImGui::TextDisabled(">");
				ImGui::SameLine();

				if (ImGui::SmallButton(label) && i + 1 < ScopePath.size())
				{
					open = (int)i + 1;
				}

				script = node->GetInner();
			}

			ImGui::SameLine();
			ImGui::TextDisabled("  inner script, runs in its own context: data passes in through the start node only");

			if (open >= 0)
			{
				OpenScope((size_t)open, NoNode);
			}
		}

		void RenderEditor()
		{
			ImGui::SetNextWindowSize(ImVec2(1250.0f, 720.0f), ImGuiCond_FirstUseEver);

			char title[192];
			sprintf_s(title, "Domino Script Editor - %s%s###DominoEditor", Current.Name.c_str(), Dirty ? " *" : "");

			if (!ImGui::Begin(title, &WindowOpen))
			{
				ImGui::End();

				return;
			}

			std::vector<Runtime::RunStatus> runs = Runtime::GetRuns();
			const Runtime::RunStatus* live = FindRun(runs, LastRunID);

			char name[128];
			strncpy_s(name, Current.Name.c_str(), _TRUNCATE);
			ImGui::SetNextItemWidth(260.0f);

			if (ImGui::InputTextWithHint("##Name", "Script name", name, sizeof(name)))
			{
				Current.Name = name;
				Dirty = true;
			}

			ImGui::SameLine();

			if (ImGui::Button("New"))
			{
				NewScript();
			}

			ImGui::SameLine();

			if (ImGui::Button("Save") || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)))
			{
				SaveScript();
			}

			ImGui::SameLine();
			ImGui::TextDisabled("|");
			ImGui::SameLine();

			if (ImGui::Button("Run"))
			{
				RunScript();
			}

			cp::Gui::Tooltip("Builds the script into the game's Domino objects and starts it. Every run builds a new instance.");
			ImGui::SameLine();

			bool canStop = live && live->Started && !live->Stopped;
			ImGui::BeginDisabled(!canStop);

			if (ImGui::Button("Stop"))
			{
				Runtime::Stop(LastRunID);
			}

			ImGui::EndDisabled();
			ImGui::SameLine();

			if (live)
			{
				const char* states[] = { "idle", "executing", "error" };
				const char* state = live->Stopped ? (live->Error.empty() ? "stopped" : "failed") : !live->Started ? "queued"
					: live->InstanceState >= 0 && live->InstanceState < 3 ? states[live->InstanceState] : "starting";
				ImGui::Text("Run %d: %s%s%s", live->ID, state, live->Error.empty() ? "" : " - ", live->Error.c_str());
			}
			else if (!Message.empty())
			{
				ImGui::TextDisabled("%s", Message.c_str());
			}

			if (!ScopePath.empty())
			{
				RenderBreadcrumb();
			}

			// Inner scripts run in their own contexts, the live state is the script's own level only
			const Runtime::RunStatus* shown = live && !live->Stopped && ScopePath.empty() ? live : nullptr;
			float canvasWidth = std::max(200.0f, ImGui::GetContentRegionAvail().x - InspectorWidth - ImGui::GetStyle().ItemSpacing.x);
			RenderCanvas(ImVec2(canvasWidth, 0.0f), shown);
			ImGui::SameLine();
			RenderInspector(shown);

			ImGui::End();
		}

		void StartLoading()
		{
			if (!LoadStarted)
			{
				LoadStarted = true;
				std::thread([]() { Catalog::Initialize(); }).detach();
			}
		}
	}

	void LoadSettings()
	{
		WindowOpen = cp::Config::GetBool("Editor", "WindowOpen", false);
	}

	void __cdecl RenderPanel(void*)
	{
		StartLoading();

		if (!Catalog::IsInitialized())
		{
			ImGui::TextDisabled("Reading the game's classes...");

			return;
		}

		Catalog::ApplyLearnedChanges();

		if (ImGui::Checkbox("Script editor window", &WindowOpen))
		{
			cp::Config::SetBool("Editor", "WindowOpen", WindowOpen);
		}

		cp::Gui::HelpMarker("Shown while the Community Patches window is open");

		ImGui::TextDisabled("%u operators. Learned from %u operator types in the loaded scripts.%s",
			(unsigned)Catalog::GetOperators().size(), Runtime::GetLearnedOperatorCount(), Runtime::IsRunning() ? "" : " Waiting for the engine.");

		ImGui::SeparatorText("Scripts");

		if (ImGui::Button("New script"))
		{
			NewScript();
			WindowOpen = true;
		}

		ImGui::SameLine();
		ImGui::TextDisabled("%s", Graph::GetScriptDirectory().string().c_str());

		for (const std::filesystem::path& path : Graph::ListScripts())
		{
			std::string fileName = path.stem().string();
			bool selected = path == CurrentPath;

			if (ImGui::Selectable(fileName.c_str(), selected))
			{
				LoadScript(path);
				WindowOpen = true;
			}

			if (ImGui::BeginPopupContextItem())
			{
				if (ImGui::MenuItem("Run"))
				{
					Graph::Script script;
					std::string error;

					if (Graph::Load(script, path, error))
					{
						Runtime::Run(script);
					}
				}

				ImGui::EndPopup();
			}
		}

		ImGui::SeparatorText("Runs");

		std::vector<Runtime::RunStatus> runs = Runtime::GetRuns();

		if (runs.empty())
		{
			ImGui::TextDisabled("Nothing ran yet");
		}
		else if (ImGui::BeginTable("Runs", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
		{
			for (const Runtime::RunStatus& run : runs)
			{
				ImGui::PushID(run.ID);
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::Text("%d", run.ID);
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(run.Name.c_str());
				ImGui::TableNextColumn();

				uint32_t executions = 0;

				for (auto& [node, status] : run.Nodes)
				{
					executions += status.ExecutionCount;
				}

				if (!run.Error.empty())
				{
					ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", run.Error.c_str());
				}
				else
				{
					ImGui::Text("%s, %u executions", run.Stopped ? "stopped" : run.IsActive ? "active" : run.Started ? "started" : "queued", executions);
				}

				ImGui::TableNextColumn();
				ImGui::BeginDisabled(run.Stopped);

				if (ImGui::SmallButton("Stop"))
				{
					Runtime::Stop(run.ID);
				}

				ImGui::EndDisabled();
				ImGui::PopID();
			}

			ImGui::EndTable();
		}

		if (ImGui::Button("Stop all"))
		{
			Runtime::StopAll();
		}

		ImGui::SameLine();

		if (ImGui::Button("Clear stopped"))
		{
			Runtime::ClearStopped();
		}
	}

	void __cdecl RenderOverlay(void*)
	{
		if (!WindowOpen || !cp::Gui::IsOpen())
		{
			return;
		}

		StartLoading();

		if (!Catalog::IsInitialized())
		{
			return;
		}

		Catalog::ApplyLearnedChanges();

		bool wasOpen = WindowOpen;
		RenderEditor();

		if (wasOpen != WindowOpen)
		{
			cp::Config::SetBool("Editor", "WindowOpen", WindowOpen);
		}
	}
}
