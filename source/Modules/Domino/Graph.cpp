// Script graph model and file format.
//
// Files are text, one entry per line, in CommunityPatches\data\Domino\Scripts\*.domino:
//
//     DominoScript 1
//     Name <name>
//     Start <x> <y>
//     Owner player|none|<object id>
//     End <x> <y>                     the Return node, when the script has outputs or data going out
//     Input <name> / Output <name>    the anchors a SubScript node running this file has as ports (next to Start)
//     Data <name> In|Out|InOut <type and default value>   the data pins it has
//     Variable <name> <type and initial value>
//     Node <id> <operator class> <x> <y>
//     SubScript <node> <file name without .domino>   the file a SubScript node runs
//     Argument <node> <data> <type and value>        a SubScript node's value of the file's data
//     VariableNode <id> <variable> <x> <y>
//     Value <node> <key> <value...>
//     Direction <node> <port> In|Out
//     Pin <node> <data property> In|Out|InOut
//     Link <from node> <from port> <to node> <to port>
//     DataLink <from node> <from property> <to node> <to property>
//     Scope <node>          the inner script of a scoped operator node, up to the matching EndScope:
//       Start <x> <y> / End <x> <y>     its start and end nodes (node -1)
//       Input <name> / Output <name>    an embedded script's anchors
//       ArgumentType <name> <type>      the type of a loop argument without a fixed one (ForEach's Item)
//       Data <name> In|Out|InOut <type and default value>   data passed in and out, a data pin of the operator
//       Variable, Node, ..., Scope      as above
//     EndScope
//
// Classes, ports and properties are written by name (#XXXXXXXX for hashes without a name), so the files keep working
// with or without the hash list. Node 0 is the script's start, a variable node's pin is "Value". Types and values of
// dynamic values and variables are written as in Values::MakeDynamicText.

#include "Graph.h"
#include "Values.h"
#include <CommunityPatches/Module.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace Graph
{
	namespace
	{
		std::string HashToText(uint32_t hash)
		{
			return Catalog::GetNameOrHash(hash);
		}

		uint32_t TextToHash(const std::string& text)
		{
			if (text.size() == 9 && text[0] == '#')
			{
				return (uint32_t)strtoul(text.c_str() + 1, nullptr, 16);
			}

			return Catalog::Crc32(text.c_str());
		}

		std::string PortToText(const Script& script, int node, uint32_t port)
		{
			if (node == StartNodeID || node == EndNodeID)
			{
				for (const ScopeAnchor& anchor : node == StartNodeID ? GetInputs(script) : GetOutputs(script))
				{
					if (anchor.ID == port)
					{
						return anchor.Name;
					}
				}

				for (const ScopeArgument& argument : GetArguments(script))
				{
					if (argument.ID == port)
					{
						return argument.Name;
					}
				}

				for (const ScopeData& data : script.Data)
				{
					if (data.GetID() == port)
					{
						return data.Name;
					}
				}
			}

			if (port == ValuePinID)
			{
				return "Value";
			}

			// Embedded script anchors and inner script data usually aren't in the hash list
			if (const Node* found = script.FindNode(node))
			{
				if (const Catalog::PortInfo* info = FindPort(GetPorts(*found), port))
				{
					return info->Name;
				}

				for (const ScopeData& entry : GetScopeData(*found))
				{
					if (entry.GetID() == port)
					{
						return entry.Name;
					}
				}
			}

			return HashToText(port);
		}

		const char* ArgumentDirectionText(Catalog::ArgumentDirection direction)
		{
			switch (direction)
			{
			case Catalog::ArgumentDirection::In: return "In";
			case Catalog::ArgumentDirection::Out: return "Out";
			case Catalog::ArgumentDirection::InOut: return "InOut";
			default: return "None";
			}
		}

		Catalog::ArgumentDirection ParseArgumentDirection(const std::string& text)
		{
			if (text == "In")
			{
				return Catalog::ArgumentDirection::In;
			}

			if (text == "Out")
			{
				return Catalog::ArgumentDirection::Out;
			}

			if (text == "InOut")
			{
				return Catalog::ArgumentDirection::InOut;
			}

			return Catalog::ArgumentDirection::None;
		}

		ScopeInfo MakeLoop(std::vector<ScopeArgument> arguments, bool done)
		{
			// DominoLoopBaseOperator: InnerLoopContent +0xD0, handles to the inner anchors: ContentStart +0xD4 (triggered
			// by Start), +0xD8 (triggered by Break), +0xDC (returns as Broken), ContentLoop +0xE0 (next iteration).
			// DoWhileOperator's ContentDone +0xE4 returns as Done. Reaching none of them ends the loop with Done.
			ScopeInfo scope;
			scope.Kind = ScopeKind::Loop;
			scope.ContentOffset = 0xD0;
			scope.Inputs = { { "Start", StartPortID, 0xD4 }, { "Break", Catalog::Crc32("Break"), 0xD8 } };
			scope.Outputs = { { "Loop", Catalog::Crc32("Loop"), 0xE0 }, { "Broken", Catalog::Crc32("Broken"), 0xDC } };

			if (done)
			{
				scope.Outputs.push_back({ "Done", Catalog::Crc32("Done"), 0xE4 });
			}

			for (ScopeArgument& argument : arguments)
			{
				argument.ID = Catalog::Crc32(argument.Name.c_str());
			}

			scope.Arguments = std::move(arguments);

			return scope;
		}

		const std::unordered_map<uint32_t, ScopeInfo>& GetScopes()
		{
			static const std::unordered_map<uint32_t, ScopeInfo> scopes = []()
			{
				constexpr Catalog::DominoTypeInfo Int = { 0, 0, Catalog::Type_S32, Catalog::NoBaseType };

				std::unordered_map<uint32_t, ScopeInfo> map;
				// ForLoopOperator: CurrentIndex +0xE4
				map[0x52CB4061] = MakeLoop({ { "Index", 0, 0xE4, Int } }, false);
				// ForEachOperator: CurrentIterator +0xE4 (an element of the Array data property), CurrentIndex +0xE8
				map[0x90305111] = MakeLoop({ { "Item", 0, 0xE4, {} }, { "Index", 0, 0xE8, Int } }, false);
				// DoWhileOperator
				map[0xAAFE9FEF] = MakeLoop({}, true);

				// EmbeddedScriptOperator: InnerContent +0x40
				ScopeInfo embedded;
				embedded.Kind = ScopeKind::Embedded;
				embedded.ContentOffset = 0x40;
				map[0x2E41EFF3] = embedded;

				return map;
			}();

			return scopes;
		}

		std::vector<ScopeAnchor> MakeAnchors(const std::vector<std::string>& names)
		{
			std::vector<ScopeAnchor> anchors;

			for (const std::string& name : names)
			{
				anchors.push_back({ name, Catalog::Crc32(name.c_str()), 0 });
			}

			return anchors;
		}
	}

	const ScopeInfo* GetScope(uint32_t classID)
	{
		auto found = GetScopes().find(classID);

		return found != GetScopes().end() ? &found->second : nullptr;
	}

	Script& Node::EnsureInner()
	{
		if (Inner.empty())
		{
			Script& inner = Inner.emplace_back();
			inner.Name = Catalog::GetNameOrHash(ClassID);
			inner.ScopeClassID = ClassID;

			if (const ScopeInfo* scope = GetScope(ClassID))
			{
				for (const ScopeArgument& argument : scope->Arguments)
				{
					if (!argument.Type.IsSet())
					{
						// Entities are what scripts iterate over the most
						const Catalog::DominoTypeInfo& type = Values::GetTypeOptions()[9].Type;
						inner.ArgumentTypes[argument.Name] = Values::MakeDynamicText(type, Values::GetDefaultValue(type));
					}
				}

				if (scope->Kind == ScopeKind::Embedded)
				{
					inner.Inputs = { "In" };
					inner.Outputs = { "Out" };
				}
			}
		}

		return Inner.front();
	}

	std::vector<Catalog::PortInfo> GetPorts(const Node& node)
	{
		std::vector<Catalog::PortInfo> ports;

		if (const Catalog::OperatorInfo* info = Catalog::FindOperator(node.ClassID))
		{
			ports = info->Ports;
		}

		const ScopeInfo* scope = GetScope(node.ClassID);
		std::shared_ptr<const Script> subScript = node.IsSubScript() ? GetSubScript(node) : nullptr;
		const Script* inner = subScript ? subScript.get() : scope && scope->Kind == ScopeKind::Embedded ? node.GetInner() : nullptr;

		if (inner)
		{
			for (const ScopeAnchor& anchor : GetInputs(*inner))
			{
				ports.push_back({ anchor.ID, anchor.Name, 0, Catalog::PortDirection::In, Catalog::PortSource::Code });
			}

			for (const ScopeAnchor& anchor : GetOutputs(*inner))
			{
				ports.push_back({ anchor.ID, anchor.Name, 0, Catalog::PortDirection::Out, Catalog::PortSource::Code });
			}
		}

		return ports;
	}

	const Catalog::PortInfo* FindPort(const std::vector<Catalog::PortInfo>& ports, uint32_t id)
	{
		for (const Catalog::PortInfo& port : ports)
		{
			if (port.ID == id)
			{
				return &port;
			}
		}

		return nullptr;
	}

	std::vector<ScopeAnchor> GetInputs(const Script& script)
	{
		if (!script.ScopeClassID)
		{
			// Start first, it's the one the script starts with when it's run on its own
			std::vector<ScopeAnchor> inputs = { { "Start", StartPortID, 0 } };

			for (const ScopeAnchor& anchor : MakeAnchors(script.Inputs))
			{
				if (anchor.ID != StartPortID)
				{
					inputs.push_back(anchor);
				}
			}

			return inputs;
		}

		const ScopeInfo* scope = GetScope(script.ScopeClassID);

		if (!scope)
		{
			return {};
		}

		return scope->Kind == ScopeKind::Embedded ? MakeAnchors(script.Inputs) : scope->Inputs;
	}

	std::vector<ScopeAnchor> GetOutputs(const Script& script)
	{
		if (!script.ScopeClassID)
		{
			return MakeAnchors(script.Outputs);
		}

		const ScopeInfo* scope = GetScope(script.ScopeClassID);

		if (!scope)
		{
			return {};
		}

		return scope->Kind == ScopeKind::Embedded ? MakeAnchors(script.Outputs) : scope->Outputs;
	}

	std::vector<ScopeArgument> GetArguments(const Script& script)
	{
		const ScopeInfo* scope = script.ScopeClassID ? GetScope(script.ScopeClassID) : nullptr;

		if (!scope)
		{
			return {};
		}

		std::vector<ScopeArgument> arguments = scope->Arguments;

		for (ScopeArgument& argument : arguments)
		{
			if (auto type = script.ArgumentTypes.find(argument.Name); !argument.Type.IsSet() && type != script.ArgumentTypes.end())
			{
				std::string value;
				Values::ParseDynamicText(type->second, argument.Type, value);
			}
		}

		return arguments;
	}

	bool HasEndNode(const Script& script)
	{
		return script.ScopeClassID != 0 || !script.Outputs.empty() ||
			std::any_of(script.Data.begin(), script.Data.end(), [](const ScopeData& data) { return ((uint8_t)data.Direction & 2) != 0; });
	}

	std::vector<ScopeData> GetScopeData(const Node& node)
	{
		if (node.IsSubScript())
		{
			std::shared_ptr<const Script> subScript = GetSubScript(node);

			return subScript ? subScript->Data : std::vector<ScopeData>();
		}

		const Script* inner = node.GetInner();

		return inner && GetScope(node.ClassID) ? inner->Data : std::vector<ScopeData>();
	}

	namespace
	{
		struct CachedSubScript
		{
			std::shared_ptr<const Script> Script;
			std::filesystem::file_time_type Time;
			std::chrono::steady_clock::time_point Checked;
		};

		// The editor asks for them every frame, files are checked for changes once a second
		std::mutex SubScriptLock;
		std::unordered_map<std::string, CachedSubScript> SubScripts;

		std::filesystem::path GetSubScriptPath(const std::string& name)
		{
			return GetScriptDirectory() / (name + ".domino");
		}

		bool ResolveSubScripts(Script& script, std::vector<std::string>& files, std::string& error)
		{
			for (Node& node : script.Nodes)
			{
				if (!node.IsSubScript())
				{
					if (Script* inner = node.GetInner(); inner && !ResolveSubScripts(*inner, files, error))
					{
						return false;
					}

					continue;
				}

				std::string where = script.Name + ", node " + std::to_string(node.ID);

				if (node.SubScript.empty())
				{
					error = where + ": no script file picked for the SubScript";

					return false;
				}

				if (std::find(files.begin(), files.end(), node.SubScript) != files.end())
				{
					error = where + ": " + node.SubScript + " runs itself";

					return false;
				}

				Script loaded;
				std::string loadError;

				if (!Load(loaded, GetSubScriptPath(node.SubScript), loadError))
				{
					error = where + ": can't load " + node.SubScript + ": " + loadError;

					return false;
				}

				files.push_back(node.SubScript);

				if (!ResolveSubScripts(loaded, files, error))
				{
					return false;
				}

				files.pop_back();
				node.Inner.clear();
				node.Inner.push_back(std::move(loaded));
			}

			return true;
		}
	}

	std::shared_ptr<const Script> GetSubScript(const Node& node)
	{
		if (const Script* inner = node.GetInner())
		{
			// Resolved for building, not owned
			return std::shared_ptr<const Script>(std::shared_ptr<const Script>(), inner);
		}

		if (node.SubScript.empty())
		{
			return nullptr;
		}

		std::lock_guard lock(SubScriptLock);
		CachedSubScript& cached = SubScripts[node.SubScript];
		auto now = std::chrono::steady_clock::now();

		if (cached.Checked.time_since_epoch().count() && now - cached.Checked < std::chrono::seconds(1))
		{
			return cached.Script;
		}

		cached.Checked = now;
		std::error_code error;
		std::filesystem::path path = GetSubScriptPath(node.SubScript);
		std::filesystem::file_time_type time = std::filesystem::last_write_time(path, error);

		if (error)
		{
			cached.Script = nullptr;

			return nullptr;
		}

		if (cached.Script && time == cached.Time)
		{
			return cached.Script;
		}

		auto loaded = std::make_shared<Script>();
		std::string loadError;
		cached.Script = Load(*loaded, path, loadError) ? loaded : nullptr;
		cached.Time = time;

		return cached.Script;
	}

	bool ResolveSubScripts(Script& script, std::string& error)
	{
		std::vector<std::string> files;

		return ResolveSubScripts(script, files, error);
	}

	ScopeData* Script::FindData(const std::string& name)
	{
		for (ScopeData& data : Data)
		{
			if (data.Name == name)
			{
				return &data;
			}
		}

		return nullptr;
	}

	std::string SanitizeAnchorName(const std::string& name)
	{
		std::string result = SanitizeVariableName(name);

		return result == "Variable" && name.empty() ? "Anchor" : result;
	}

	Node* Script::FindNode(int id)
	{
		for (Node& node : Nodes)
		{
			if (node.ID == id)
			{
				return &node;
			}
		}

		return nullptr;
	}

	const Node* Script::FindNode(int id) const
	{
		return const_cast<Script*>(this)->FindNode(id);
	}

	Variable* Script::FindVariable(const std::string& name)
	{
		for (Variable& variable : Variables)
		{
			if (variable.Name == name)
			{
				return &variable;
			}
		}

		return nullptr;
	}

	const Variable* Script::FindVariable(const std::string& name) const
	{
		return const_cast<Script*>(this)->FindVariable(name);
	}

	Node& Script::AddNode(uint32_t classID, float x, float y)
	{
		Node node;
		node.ID = NextNodeID++;
		node.ClassID = classID;
		node.X = x;
		node.Y = y;
		Nodes.push_back(node);

		return Nodes.back();
	}

	void Script::RemoveNode(int id)
	{
		std::erase_if(Nodes, [id](const Node& node) { return node.ID == id; });
		std::erase_if(Links, [id](const Link& link) { return link.FromNode == id || link.ToNode == id; });
	}

	void Script::AddLink(const Link& link)
	{
		if (std::find(Links.begin(), Links.end(), link) == Links.end())
		{
			Links.push_back(link);
		}
	}

	void Script::RemoveLinksOf(int node, uint32_t port, bool data)
	{
		std::erase_if(Links, [node, port, data](const Link& link)
		{
			return link.Data == data && ((link.FromNode == node && link.FromPort == port) || (link.ToNode == node && link.ToPort == port));
		});
	}

	void Script::RemoveVariable(const std::string& name)
	{
		std::vector<int> nodes;

		for (const Node& node : Nodes)
		{
			if (node.IsVariable() && node.Variable == name)
			{
				nodes.push_back(node.ID);
			}
		}

		for (int id : nodes)
		{
			RemoveNode(id);
		}

		std::erase_if(Variables, [&name](const Variable& variable) { return variable.Name == name; });
	}

	void Script::RenameVariable(const std::string& from, const std::string& to)
	{
		if (Variable* variable = FindVariable(from))
		{
			variable->Name = to;
		}

		for (Node& node : Nodes)
		{
			if (node.IsVariable() && node.Variable == from)
			{
				node.Variable = to;
			}
		}
	}

	Catalog::PortDirection GetDirection(const Node& node, const Catalog::PortInfo& port)
	{
		if (auto found = node.Directions.find(port.ID); found != node.Directions.end())
		{
			return found->second;
		}

		return port.Direction;
	}

	std::string MakeValueKey(bool data, const std::vector<uint32_t>& path)
	{
		std::string key = data ? "d:" : "o:";

		for (size_t i = 0; i < path.size(); i++)
		{
			if (i)
			{
				key += '.';
			}

			key += HashToText(path[i]);
		}

		return key;
	}

	bool ParseValueKey(const std::string& key, bool& data, std::vector<uint32_t>& path)
	{
		if (key.size() < 3 || key[1] != ':' || (key[0] != 'o' && key[0] != 'd'))
		{
			return false;
		}

		data = key[0] == 'd';
		path.clear();

		size_t start = 2;

		while (start <= key.size())
		{
			size_t end = key.find('.', start);

			if (end == std::string::npos)
			{
				end = key.size();
			}

			if (end == start)
			{
				return false;
			}

			path.push_back(TextToHash(key.substr(start, end - start)));
			start = end + 1;
		}

		return !path.empty();
	}

	std::string SanitizeVariableName(const std::string& name)
	{
		std::string result;

		for (char c : name)
		{
			result += (isalnum((unsigned char)c) || c == '_') ? c : '_';
		}

		return result.empty() ? "Variable" : result;
	}

	namespace
	{
		void WriteBody(std::ofstream& file, const Script& script)
		{
			// A script file's start is written by Save
			if (script.ScopeClassID)
			{
				file << "Start " << script.StartX << " " << script.StartY << "\n";
			}

			if (HasEndNode(script))
			{
				file << "End " << script.EndX << " " << script.EndY << "\n";
			}

			for (const std::string& input : script.Inputs)
			{
				file << "Input " << input << "\n";
			}

			for (const std::string& output : script.Outputs)
			{
				file << "Output " << output << "\n";
			}

			for (auto& [name, type] : script.ArgumentTypes)
			{
				file << "ArgumentType " << name << " " << type << "\n";
			}

			for (const ScopeData& data : script.Data)
			{
				file << "Data " << data.Name << " " << ArgumentDirectionText(data.Direction) << " " << data.Value << "\n";
			}

			for (const Variable& variable : script.Variables)
			{
				file << "Variable " << variable.Name << " " << variable.Value << "\n";
			}

			for (const Node& node : script.Nodes)
			{
				if (node.IsVariable())
				{
					file << "VariableNode " << node.ID << " " << node.Variable << " " << node.X << " " << node.Y << "\n";
					continue;
				}

				const Catalog::ClassInfo* info = Catalog::FindClass(node.ClassID);
				file << "Node " << node.ID << " " << (info ? info->Name : HashToText(node.ClassID)) << " " << node.X << " " << node.Y << "\n";

				if (node.IsSubScript() && !node.SubScript.empty())
				{
					file << "SubScript " << node.ID << " " << node.SubScript << "\n";
				}

				for (auto& [name, value] : node.Arguments)
				{
					file << "Argument " << node.ID << " " << name << " " << value << "\n";
				}

				for (auto& [key, value] : node.Values)
				{
					file << "Value " << node.ID << " " << key << " " << value << "\n";
				}

				for (auto& [port, direction] : node.Directions)
				{
					file << "Direction " << node.ID << " " << PortToText(script, node.ID, port) << " " << (direction == Catalog::PortDirection::Out ? "Out" : "In") << "\n";
				}

				for (auto& [property, direction] : node.Pins)
				{
					file << "Pin " << node.ID << " " << HashToText(property) << " " << ArgumentDirectionText(direction) << "\n";
				}
			}

			for (const Link& link : script.Links)
			{
				file << (link.Data ? "DataLink " : "Link ") << link.FromNode << " " << PortToText(script, link.FromNode, link.FromPort) << " " << link.ToNode << " "
					<< PortToText(script, link.ToNode, link.ToPort) << "\n";
			}

			for (const Node& node : script.Nodes)
			{
				if (const Script* inner = node.GetInner())
				{
					file << "Scope " << node.ID << "\n";
					WriteBody(file, *inner);
					file << "EndScope\n";
				}
			}
		}

		struct Line
		{
			int Number;
			std::string Text;
		};

		// The lines of a script body, until EndScope (inner scripts) or the end of the file. Ports are written by name and
		// read back as hashes, custom anchor names hash the same as their text.
		bool ReadBody(const std::vector<Line>& lines, size_t& index, Script& loaded, std::string& error)
		{
			auto bad = [&](const std::string& kind, int number)
			{
				error = "bad " + kind + " on line " + std::to_string(number);

				return false;
			};

			while (index < lines.size())
			{
				const Line& line = lines[index++];
				std::istringstream stream(line.Text);
				std::string kind;
				stream >> kind;

				if (kind == "EndScope")
				{
					if (!loaded.ScopeClassID)
					{
						return bad(kind, line.Number);
					}

					return true;
				}

				if (kind == "Name")
				{
					std::getline(stream >> std::ws, loaded.Name);
				}
				else if (kind == "Start")
				{
					stream >> loaded.StartX >> loaded.StartY;
				}
				else if (kind == "End")
				{
					stream >> loaded.EndX >> loaded.EndY;
				}
				else if (kind == "Owner")
				{
					stream >> loaded.Owner;
				}
				else if (kind == "Input" || kind == "Output")
				{
					std::string name;
					stream >> name;
					(kind == "Input" ? loaded.Inputs : loaded.Outputs).push_back(name);
				}
				else if (kind == "Data")
				{
					ScopeData data;
					std::string direction;
					stream >> data.Name >> direction;
					std::getline(stream >> std::ws, data.Value);
					data.Direction = ParseArgumentDirection(direction);

					if (data.Direction == Catalog::ArgumentDirection::None)
					{
						return bad(kind, line.Number);
					}

					loaded.Data.push_back(data);
				}
				else if (kind == "ArgumentType")
				{
					std::string name, type;
					stream >> name;
					std::getline(stream >> std::ws, type);
					loaded.ArgumentTypes[name] = type;
				}
				else if (kind == "Variable")
				{
					Variable variable;
					stream >> variable.Name;
					std::getline(stream >> std::ws, variable.Value);
					loaded.Variables.push_back(variable);
				}
				else if (kind == "Node" || kind == "VariableNode")
				{
					Node node;
					std::string name;
					stream >> node.ID >> name >> node.X >> node.Y;

					if (!stream || node.ID <= 0)
					{
						return bad(kind, line.Number);
					}

					if (kind == "VariableNode")
					{
						node.ClassID = VariableNodeClassID;
						node.Variable = name;
					}
					else
					{
						node.ClassID = TextToHash(name);
					}

					loaded.Nodes.push_back(node);
					loaded.NextNodeID = std::max(loaded.NextNodeID, node.ID + 1);
				}
				else if (kind == "Value")
				{
					int nodeID = 0;
					std::string key, value;
					stream >> nodeID >> key;
					std::getline(stream >> std::ws, value);

					if (Node* node = loaded.FindNode(nodeID))
					{
						node->Values[key] = value;
					}
				}
				else if (kind == "SubScript")
				{
					int nodeID = 0;
					std::string name;
					stream >> nodeID;
					std::getline(stream >> std::ws, name);

					if (Node* node = loaded.FindNode(nodeID))
					{
						node->SubScript = name;
					}
				}
				else if (kind == "Argument")
				{
					int nodeID = 0;
					std::string name, value;
					stream >> nodeID >> name;
					std::getline(stream >> std::ws, value);

					if (Node* node = loaded.FindNode(nodeID))
					{
						node->Arguments[name] = value;
					}
				}
				else if (kind == "Direction")
				{
					int nodeID = 0;
					std::string port, direction;
					stream >> nodeID >> port >> direction;

					if (Node* node = loaded.FindNode(nodeID))
					{
						node->Directions[TextToHash(port)] = direction == "Out" ? Catalog::PortDirection::Out : Catalog::PortDirection::In;
					}
				}
				else if (kind == "Pin")
				{
					int nodeID = 0;
					std::string property, direction;
					stream >> nodeID >> property >> direction;
					Catalog::ArgumentDirection value = ParseArgumentDirection(direction);

					if (Node* node = loaded.FindNode(nodeID); node && value != Catalog::ArgumentDirection::None)
					{
						node->Pins[TextToHash(property)] = value;
					}
				}
				else if (kind == "Link" || kind == "DataLink")
				{
					Link link;
					std::string fromPort, toPort;
					stream >> link.FromNode >> fromPort >> link.ToNode >> toPort;

					if (!stream)
					{
						return bad(kind, line.Number);
					}

					link.Data = kind == "DataLink";
					link.FromPort = TextToHash(fromPort);
					link.ToPort = TextToHash(toPort);
					loaded.Links.push_back(link);
				}
				else if (kind == "Scope")
				{
					int nodeID = 0;
					stream >> nodeID;
					Node* node = loaded.FindNode(nodeID);

					if (!node || !GetScope(node->ClassID))
					{
						return bad(kind, line.Number);
					}

					// The file has the anchors and types, not the defaults of a new inner script
					node->Inner.clear();
					Script& inner = node->EnsureInner();
					inner.Inputs.clear();
					inner.Outputs.clear();
					inner.ArgumentTypes.clear();

					if (!ReadBody(lines, index, inner, error))
					{
						return false;
					}
				}
			}

			if (loaded.ScopeClassID)
			{
				error = "missing EndScope";

				return false;
			}

			return true;
		}
	}

	bool Save(const Script& script, const std::filesystem::path& path)
	{
		std::error_code error;
		std::filesystem::create_directories(path.parent_path(), error);

		std::ofstream file(path, std::ios::trunc);

		if (!file)
		{
			cp::LogError("Can't write %s", path.string().c_str());

			return false;
		}

		file << "DominoScript 1\n";
		file << "Name " << script.Name << "\n";
		file << "Start " << script.StartX << " " << script.StartY << "\n";
		file << "Owner " << script.Owner << "\n";
		WriteBody(file, script);

		return (bool)file;
	}

	bool Load(Script& script, const std::filesystem::path& path, std::string& error)
	{
		std::ifstream file(path);

		if (!file)
		{
			error = "can't open the file";

			return false;
		}

		std::vector<Line> lines;
		std::string text;
		int lineNumber = 0;

		while (std::getline(file, text))
		{
			lineNumber++;

			if (!text.empty() && text.back() == '\r')
			{
				text.pop_back();
			}

			if (!text.empty() && text[0] != '#')
			{
				lines.push_back({ lineNumber, text });
			}
		}

		if (lines.empty())
		{
			error = "empty file";

			return false;
		}

		std::istringstream header(lines[0].Text);
		std::string kind;
		int version = 0;
		header >> kind >> version;

		if (kind != "DominoScript" || version != 1)
		{
			error = "not a DominoScript 1 file";

			return false;
		}

		Script loaded;
		size_t index = 1;

		if (!ReadBody(lines, index, loaded, error))
		{
			return false;
		}

		script = std::move(loaded);

		return true;
	}

	std::filesystem::path GetScriptDirectory()
	{
		return cp::GetDirectory() / "data" / "Domino" / "Scripts";
	}

	std::vector<std::filesystem::path> ListScripts()
	{
		std::vector<std::filesystem::path> scripts;
		std::error_code error;

		for (auto& entry : std::filesystem::directory_iterator(GetScriptDirectory(), error))
		{
			if (entry.is_regular_file() && entry.path().extension() == ".domino")
			{
				scripts.push_back(entry.path());
			}
		}

		std::sort(scripts.begin(), scripts.end());

		return scripts;
	}
}
