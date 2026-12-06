#pragma once

// Script graphs built in the editor, see Graph.cpp for the file format

#include "Catalog.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Graph
{
	// Node 0 is the script's start, it has one output port (StartPortID) that fires when the script is started
	constexpr int StartNodeID = 0;
	constexpr uint32_t StartPortID = 0x5EB87A8B; // CRC32("Start")

	// Nodes of this class are a script variable (Node::Variable) instead of an operator. Their one data pin is ValuePinID.
	constexpr uint32_t VariableNodeClassID = Catalog::DominoVariableID;
	constexpr uint32_t ValuePinID = 0xDCB67730; // CRC32("Value")

	// Inner scripts of scoped operators (loops, EmbeddedScript). Their start node's ports are the anchors the operator
	// triggers (its outputs, a loop's Start and Break), the end node's ports the anchors that return to the operator
	// (its inputs, a loop's Loop and Broken). The start node also has the data the operator passes in (a loop's Index).
	constexpr int EndNodeID = -1;

	enum class ScopeKind : uint8_t
	{
		None,
		// Fixed anchors, the operator holds handles to them
		Loop,
		// Anchors named in the inner script, each one is a port of the operator (DominoScopedOperator::
		// InternalPortConnections)
		Embedded,
	};

	struct ScopeAnchor
	{
		std::string Name;
		// CRC32 of the name: the port on the start or end node, and the operator's port of an embedded script
		uint32_t ID = 0;
		// Loops: offset of the operator's handle to the inner anchor port
		uint32_t HandleOffset = 0;
	};

	struct ScopeArgument
	{
		std::string Name;
		uint32_t ID = 0;
		// Offset of the operator's handle to the DominoScriptArgument
		uint32_t HandleOffset = 0;
		// Not set: picked in the inner script (Script::ArgumentTypes), ForEach's Item is an element of any array
		Catalog::DominoTypeInfo Type;
	};

	// Data passed between a scoped operator's script and its inner script, defined in the inner script. Outside it is a
	// data pin of the operator, inside a DominoScriptArgument: read from the start node (In) and written through the
	// Return node (Out), InOut has both.
	struct ScopeData
	{
		std::string Name;
		Catalog::ArgumentDirection Direction = Catalog::ArgumentDirection::In;
		// Type and the value used while the operator's pin isn't linked, dynamic value text
		std::string Value;

		uint32_t GetID() const { return Catalog::Crc32(Name.c_str()); }
	};

	struct ScopeInfo
	{
		ScopeKind Kind = ScopeKind::None;
		// Offset of the operator's DominoScriptContent pointer
		uint32_t ContentOffset = 0;
		// Loops only, an embedded script's anchors are Script::Inputs and Outputs
		std::vector<ScopeAnchor> Inputs;
		std::vector<ScopeAnchor> Outputs;
		std::vector<ScopeArgument> Arguments;
	};

	// The inner script of an operator class, nullptr for operators without one (or one the module doesn't support)
	const ScopeInfo* GetScope(uint32_t classID);

	// DominoSubScriptOperator runs another script file (Node::SubScript) like an embedded script: the file's start node
	// anchors are its inputs, its Return node's its outputs and its data its data pins. The operator holds a reference to
	// the file's DominoScriptDefinition at +0x40.
	constexpr uint32_t SubScriptClassID = 0x563DF12D;
	constexpr uint32_t SubScriptReferenceOffset = 0x40;
	// DominoScopedOperatorData::Arguments, the values of the inner script's data, filled by the builder
	constexpr uint32_t ScopedDataArgumentsOffset = 0x50;

	struct Script;

	struct Node
	{
		int ID = 0;
		uint32_t ClassID = 0;
		float X = 0.0f;
		float Y = 0.0f;
		// Variable nodes: the variable's name
		std::string Variable;
		// Values set in the editor, everything else keeps the class's default. Key: "o:" (operator) or "d:" (operator
		// data) followed by the property path, see MakeValueKey. Value: text, see Values.
		std::map<std::string, std::string> Values;
		// Port direction overrides, port id -> direction
		std::map<uint32_t, Catalog::PortDirection> Directions;
		// Data properties shown as data pins (operator arguments), property id -> direction
		std::map<uint32_t, Catalog::ArgumentDirection> Pins;
		// Scoped operators: the inner script, empty until it is edited (0 or 1 elements, Script is incomplete here). SubScript
		// nodes only get one from ResolveSubScripts.
		std::vector<Script> Inner;
		// SubScript nodes: the script file it runs, its name without .domino, and the values of its In data while their pins
		// aren't linked (data name -> dynamic value text, the file's value when missing)
		std::string SubScript;
		std::map<std::string, std::string> Arguments;

		bool IsVariable() const { return ClassID == VariableNodeClassID; }
		bool IsSubScript() const { return ClassID == SubScriptClassID; }
		Script* GetInner() { return Inner.empty() ? nullptr : Inner.data(); }
		const Script* GetInner() const { return Inner.empty() ? nullptr : Inner.data(); }
		// Creates the inner script if the node doesn't have one yet
		Script& EnsureInner();
	};

	struct Link
	{
		int FromNode = 0;
		uint32_t FromPort = 0;
		int ToNode = 0;
		uint32_t ToPort = 0;
		// Data link between two data pins (FromPort/ToPort are property ids or ValuePinID), otherwise a flow link
		// between ports
		bool Data = false;

		bool operator==(const Link& other) const = default;
	};

	struct Variable
	{
		std::string Name;
		// Type and initial value, dynamic value text (see Values::MakeDynamicText)
		std::string Value;
	};

	struct Script
	{
		std::string Name = "New script";
		std::vector<Node> Nodes;
		std::vector<Link> Links;
		std::vector<Variable> Variables;
		int NextNodeID = 1;
		float StartX = 40.0f;
		float StartY = 80.0f;
		// Entity the script runs on (DominoScriptInstance::Owner, operators read the world and position from it): "player",
		// an object id or "none"
		std::string Owner = "player";

		// Inner scripts: the operator class it belongs to (0 for a script file), the end node's position, an embedded
		// script's anchors and the types of arguments without a fixed one (argument name -> dynamic value text). A script
		// file's Inputs (next to Start), Outputs and Data are what a SubScript node running it has.
		uint32_t ScopeClassID = 0;
		float EndX = 600.0f;
		float EndY = 80.0f;
		std::vector<std::string> Inputs;
		std::vector<std::string> Outputs;
		std::map<std::string, std::string> ArgumentTypes;
		std::vector<ScopeData> Data;

		ScopeData* FindData(const std::string& name);

		Node* FindNode(int id);
		const Node* FindNode(int id) const;
		Variable* FindVariable(const std::string& name);
		const Variable* FindVariable(const std::string& name) const;
		Node& AddNode(uint32_t classID, float x, float y);
		void RemoveNode(int id);
		// Duplicates are ignored
		void AddLink(const Link& link);
		void RemoveLinksOf(int node, uint32_t port, bool data);
		// Removes the variable, its nodes and their links
		void RemoveVariable(const std::string& name);
		void RenameVariable(const std::string& from, const std::string& to);
	};

	// Direction of a node's port, with the node's override
	Catalog::PortDirection GetDirection(const Node& node, const Catalog::PortInfo& port);

	// Ports of an operator node: its class's, or an embedded script's inputs and outputs (Offset 0, they aren't members)
	std::vector<Catalog::PortInfo> GetPorts(const Node& node);
	const Catalog::PortInfo* FindPort(const std::vector<Catalog::PortInfo>& ports, uint32_t id);

	// The start node's ports (a script file's are Start and its Inputs), the end node's ports and the data the start node
	// provides, with the types picked in the script
	std::vector<ScopeAnchor> GetInputs(const Script& script);
	std::vector<ScopeAnchor> GetOutputs(const Script& script);
	std::vector<ScopeArgument> GetArguments(const Script& script);
	// Inner scripts always have one, a script file once it has outputs or data going out
	bool HasEndNode(const Script& script);

	// The inner script's data of a scoped or SubScript operator node, the node's data pins next to Pins (by
	// ScopeData::GetID)
	std::vector<ScopeData> GetScopeData(const Node& node);

	// The script file a SubScript node runs, its inner script if it was resolved, otherwise the file (cached, reloaded when
	// it changes). nullptr if it doesn't load.
	std::shared_ptr<const Script> GetSubScript(const Node& node);
	// Loads the files of all SubScript nodes, at every level, into their Inner for building
	bool ResolveSubScripts(Script& script, std::string& error);

	// Anchor names are one word in the file, like variable names
	std::string SanitizeAnchorName(const std::string& name);

	// Property paths are property names joined with '.', unknown names are written as #XXXXXXXX
	std::string MakeValueKey(bool data, const std::vector<uint32_t>& path);
	bool ParseValueKey(const std::string& key, bool& data, std::vector<uint32_t>& path);

	// Variable names have no spaces (they're one word in the file)
	std::string SanitizeVariableName(const std::string& name);

	bool Save(const Script& script, const std::filesystem::path& path);
	bool Load(Script& script, const std::filesystem::path& path, std::string& error);

	// CommunityPatches\data\Domino\Scripts
	std::filesystem::path GetScriptDirectory();
	std::vector<std::filesystem::path> ListScripts();
}
