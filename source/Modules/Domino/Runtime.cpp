// Building and running scripts.
//
// Game thread: the engine loop's "DominoStep" task (EngineLoop::SetupTasks, 0x471185) calls DominoManager::Update
// (0x6476E0, thiscall on the manager) through a delegate. The delegate's function pointer is an immediate in
// SetupTasks, which runs after the modules load, so it is retargeted to UpdateHook. Everything that touches the game's
// Domino objects runs there, before the manager's own update.
//
// A built script, everything constructed with the classes' in place constructors in game memory, freed when the run is
// cleared (see Teardown):
//
//   DominoScriptDefinition (DominoScriptContent)
//     +0x10 Ports      one input anchor port (Direction 1), the script's start. DominoScriptInstance::Activate fires
//                      the first input port of the definition (GetDefaultInputPortAnchor, 0x7DD990).
//     +0x20 Operators  the operator nodes
//     +0x28 Variables  the variable nodes (DominoVariable, a data provider of a definition)
//     +0x30 VariableDefinitions  the script's variables
//   DominoOperator
//     +0x0C ScriptObjectParent = definition, +0x10 Ports = its embedded DominoPort members,
//     +0x18 AssociatedDataClassID, +0x1C Arguments, +0x24 ConstantData: a DominoOperatorData of that class. The per
//     context data of the operator is a Duplicate of ConstantData (DominoScriptInstanceData::CreateFATObject
//     <DominoOperator>), so values set in ConstantData are the operator's values.
//   DominoPort
//     +0x0C ScriptObjectParent = operator (the sequencer gets the operator to trigger from it), +0x10 Direction
//     (1 in, 2 out), +0x14 Connections: the input ports an output (or the start anchor) triggers, one way only,
//     +0x1C PropertyID = the port member's property hash, +0x20 IsAnchor.
//   DominoOperatorArgument (DominoDataProvider), one per data pin
//     +0x0C ScriptObjectParent = operator, +0x10 Connections (providers), +0x18 Direction (bit 0: pulled into the
//     operator's data, bit 1: pushed out of it), +0x1C PropertyID = the data property, +0x20 ArrayIndexInProperty
//     (-1 = all of it), +0x24 IndexInOperator (the bit in the data's dirty masks).
//     DominoScriptExecutionContext::PullArgumentsDataFromProviders reads an input argument from the providers in its
//     own Connections. A provider that gets written (an output argument after its operator ran, a variable) calls
//     PropagateDataPush on the providers in its Connections, which flags their operators to pull again. Data links are
//     therefore added to the Connections of both ends.
//   DominoVariableDefinition: +0x18 ContextIndex, +0x10 OwnerVariables, +0x1C InitialValue (DominoDataProviderData,
//     its DominoDynamic Value at +0x28 of the definition). DominoVariable: +0x18 Definition.
//   DominoScriptInstance
//     +0x1C ScriptDefinition (reference), +0x2C Owner (the entity the script runs on, the player by default: many
//     operators read Owner->AssociatedWorld without a null check; a plain pointer, kept up to date by UpdateOwners),
//     +0x30 ContextId, +0x39 Enabled.
//
// Then the same steps as a loaded script: DominoScriptDefinition's Initialize (DominoScriptContent::ScriptInitEngine
// 0x554B60: context indices for the operators, variable definitions and script arguments, IsAnchor for the
// definition's ports), the instance's Initialize (0x711320, DominoLoadedScriptGroup::AddScript) and
// DominoScriptInstance::StartScript (0x7178A0, DominoManager::AddScript). The manager's update activates it
// (DominoActiveScriptGroup::ActivateScript).
//
// Inner scripts (scoped operators): a DominoScriptContent of their own (initialized on its own, its context indices
// start at 0), ScriptObjectParent = the operator. On activation the operator creates an execution context for it
// (CreateExecutionContext<DominoSingleContextScopedOperatorData>), maps the activated port to an input anchor of the
// content (ConvertInputPortToDefinition) and runs it. The content's result port, an output anchor (Direction 2,
// IsAnchor) an inner operator triggered, is mapped back (ConvertOutputPortFromDefinition).
//   Loops (DominoLoopBaseOperator): InnerLoopContent +0xD0 and handles to the anchors, +0xD4 triggered by Start, +0xD8
//     triggered by Break, +0xDC returns as Broken, +0xE0 next iteration (DoWhile: +0xE4 returns as Done). Ending
//     without one of them ends the loop with Done. ForLoop's index (+0xE4) and ForEach's element (+0xE4) and index
//     (+0xE8) are handles to DominoScriptArguments of the content (+0x18 Direction, +0x1C ContextIndex, +0x20
//     IndexInScript, +0x28 InternalDataType, without a complete type it gets no data), the loop passes their values in.
//   EmbeddedScriptOperator: InnerContent +0x40, its ports aren't members: DominoPorts of their own in Ports, each with
//     a DominoPortConnection (+4 ExposedPort, +8 handle to the inner anchor) in InternalPortConnections (+0x30).
//   DominoSubScriptOperator: like EmbeddedScriptOperator, but +0x40 is a Reference to a DominoScriptDefinition (another
//     script file, built on its own).
//   Data in and out (any scoped operator): see BuildScopeData. The inner DominoScriptArgument's Direction says which
//     way it goes (1 in on activation, 2 out after an execution that wrote it), IndexInScript is its bit in the inner
//     context's dirty masks.
//
// Handle containers only give out their object while bit 31 of +8 is set (SetObjectNoLock sets it outside of the
// loading thread), the builder sets it for the containers it creates.
//
// Live state: DominoScriptInstance +0x28 ExecutionContext, its DominoScriptInstanceData's data array at +0x44 is
// indexed by context index: DominoOperatorData (+0xC OperatorState, +0x10 ExecutionCount) for operators,
// DominoDataProviderData (+0xC the variable's DominoDynamic value) for variable definitions.
//
// Learning: DominoManager +0x4 is the DominoLoadedScriptGroup, CreatedScripts (+0x4) and LoadedScripts (+0xC) are
// arrays of handles to the loaded DominoScriptInstances. From their operators: port directions, the data class
// (AssociatedDataClassID), the arguments (data properties scripts connect, and which way) and the types of the
// DominoDynamic values in their ConstantData.

#include "Runtime.h"
#include "Values.h"
#include <CommunityPatches/Module.h>
#include <AC4/ACHook.h>
#include <AC4/HandleManager.h>
#include <AC4/Memory.h>
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace Runtime
{
	namespace
	{
		// mov dword ptr [ebp - 8], offset DominoManager::Update in EngineLoop::SetupTasks, the immediate is at +3
		constexpr uintptr_t UpdateDelegateAddr = 0x471185;
		constexpr uintptr_t DominoManagerUpdateFunc = 0x6476E0;

		constexpr uintptr_t ScriptInstanceStartScriptFunc = 0x7178A0;
		constexpr uintptr_t ScriptInstanceStopScriptFunc = 0x711380;

		// SmallArray size word: low 14 bits capacity, 0x4000 = elements not owned, 0x8000 = memory not owned, high 16
		// bits count
		constexpr uint32_t ArrayNotOwned = 0xC000;

		// How often the loaded scripts are checked for new operators to learn from, in Domino updates
		constexpr uint32_t LearnInterval = 120;

		// The dirty masks of DominoOperatorData are 64 bit
		constexpr size_t MaxArguments = 64;

		namespace Offsets
		{
			constexpr uint32_t ScriptObjectParent = 0x0C;

			constexpr uint32_t ContentPorts = 0x10;
			constexpr uint32_t ContentArguments = 0x18;
			constexpr uint32_t ContentOperators = 0x20;
			constexpr uint32_t ContentVariables = 0x28;
			constexpr uint32_t ContentVariableDefinitions = 0x30;
			constexpr uint32_t ContentNextContextIndex = 0x40;

			constexpr uint32_t OperatorPorts = 0x10;
			constexpr uint32_t OperatorDataClassID = 0x18;
			constexpr uint32_t OperatorArguments = 0x1C;
			constexpr uint32_t OperatorConstantData = 0x24;
			constexpr uint32_t OperatorContextIndex = 0x28;

			constexpr uint32_t PortDirection = 0x10;
			constexpr uint32_t PortConnections = 0x14;
			constexpr uint32_t PortPropertyID = 0x1C;
			constexpr uint32_t PortIsAnchor = 0x20;

			constexpr uint32_t ScopedInternalPortConnections = 0x30;
			constexpr uint32_t ScopedInternalArgumentConnections = 0x38;
			constexpr uint32_t ArgumentConnectionExposedArg = 0x04;
			constexpr uint32_t ArgumentConnectionDefinitionArg = 0x08;
			constexpr uint32_t ScopedDataArguments = 0x50;
			constexpr uint32_t ArgumentsDataData = 0x04;
			constexpr uint32_t ArgumentsDataArgument = 0x08;
			constexpr uint32_t PortConnectionExposedPort = 0x04;
			constexpr uint32_t PortConnectionDefinitionPort = 0x08;

			constexpr uint32_t ScriptArgumentDirection = 0x18;
			constexpr uint32_t ScriptArgumentIndexInScript = 0x20;
			constexpr uint32_t ScriptArgumentDataType = 0x28;

			constexpr uint32_t ProviderConnections = 0x10;
			constexpr uint32_t ArgumentDirection = 0x18;
			constexpr uint32_t ArgumentPropertyID = 0x1C;
			constexpr uint32_t ArgumentIndex = 0x24;

			constexpr uint32_t VariableDefinition = 0x18;
			constexpr uint32_t DefinitionOwnerVariables = 0x10;
			constexpr uint32_t DefinitionContextIndex = 0x18;
			constexpr uint32_t DefinitionInitialValue = 0x28;

			constexpr uint32_t ParameterValue = 0x04;
			constexpr uint32_t ParameterArgument = 0x08;
			constexpr uint32_t ParameterGenerator = 0x0C;

			constexpr uint32_t DataOwner = 0x04;
			constexpr uint32_t DataState = 0x0C;
			constexpr uint32_t DataExecutionCount = 0x10;
			constexpr uint32_t ProviderDataValue = 0x0C;

			constexpr uint32_t InstanceState = 0x08;
			constexpr uint32_t InstanceDefinition = 0x1C;
			constexpr uint32_t InstanceParameters = 0x20;
			constexpr uint32_t InstanceContext = 0x28;
			constexpr uint32_t InstanceOwner = 0x2C;
			constexpr uint32_t InstanceContextID = 0x30;
			constexpr uint32_t InstanceEnabled = 0x39;
			constexpr uint32_t InstanceIsActive = 0x3D;

			constexpr uint32_t ContextDataArray = 0x44;

			constexpr uint32_t ManagerCreatedScripts = 0x04;
			constexpr uint32_t ManagerLoadedScripts = 0x0C;
		}

		// Everything the builder put in game memory for one run, freed by Teardown
		struct Allocations
		{
			// Constructed objects, in construction order
			std::vector<uint8_t*> Objects;
			uint8_t* Instance = nullptr;
			// SmallArrays the builder pointed at its own buffers
			std::vector<void*> Arrays;
			std::vector<void*> Buffers;
			// Pointer members holding a child the builder constructed, which the holder's destructor would delete
			std::vector<void**> Owned;
			// Reference members (hard references to a built object), released by Teardown instead of the holder
			std::vector<HandleContainer**> References;
			// References and handles the run itself holds
			std::vector<HandleContainer*> HardRefs;
			std::vector<HandleContainer*> SoftRefs;
		};

		// The allocations of the run being built, nullptr outside of Build
		Allocations* Tracking = nullptr;

		struct Built
		{
			int ID = 0;
			std::string Name;
			uint8_t* Definition = nullptr;
			uint8_t* Instance = nullptr;
			std::vector<std::pair<int, uint8_t*>> Operators;
			// Variable name, DominoVariableDefinition
			std::vector<std::pair<std::string, uint8_t*>> Variables;
			// Script data name, the DominoDataProviderData of its DominoScriptInstanceParameter
			std::vector<std::pair<std::string, uint8_t*>> Data;
			// Script::Owner, and the handle the owner is followed through when it isn't the player
			std::string Owner;
			HandleContainer* OwnerHandle = nullptr;
			bool Started = false;
			bool Stopped = false;
			// Unknown state after an access violation while building, its allocations are left alone
			bool Crashed = false;
			// Cleared from the list, freed once the game let go of it
			bool Clearing = false;
			uint32_t StoppedAt = 0;
			std::string Error;
			Allocations Allocated;
		};

		struct Command
		{
			enum class Type
			{
				Run,
				Stop,
				StopAll,
				ClearStopped,
			};

			Type Kind;
			int ID = 0;
			Graph::Script Script;
		};

		std::mutex CommandLock;
		std::vector<Command> Commands;
		std::atomic<int> NextRunID = 1;

		// Game thread only
		std::vector<Built> Runs;
		uint32_t UpdateCount = 0;
		uintptr_t LastLearnedScripts = 0;
		std::unordered_set<uint32_t> LearnedOperatorClasses;

		// Written by the game thread, read by the GUI
		std::mutex StatusLock;
		std::vector<RunStatus> Status;
		std::atomic<bool> Running = false;
		std::atomic<uint32_t> LearnedOperatorCount = 0;

		std::mutex PrototypeLock;
		std::unordered_map<uint32_t, void*> Prototypes;
		std::unordered_set<uint32_t> PrototypeRequests;

		template <typename T>
		T& At(void* object, uint32_t offset)
		{
			return *reinterpret_cast<T*>(static_cast<uint8_t*>(object) + offset);
		}

		uint8_t* Construct(const Catalog::ClassInfo* info)
		{
			ClassDescriptor* descriptor = info ? info->Descriptor : nullptr;

			if (!descriptor || !descriptor->m_InplaceConstructor || descriptor->m_ClassSize <= 0)
			{
				return nullptr;
			}

			uint8_t* object = static_cast<uint8_t*>(Memory::Allocate(descriptor->m_ClassSize, 16));

			if (!object)
			{
				return nullptr;
			}

			memset(object, 0, descriptor->m_ClassSize);
			descriptor->m_InplaceConstructor(object);

			if (Tracking)
			{
				Tracking->Objects.push_back(object);
			}

			return object;
		}

		// Points a SmallArray at a copy of the pointers. The flags say the game doesn't own the memory, but destructors
		// delete the elements of the arrays they own anyway (PtrArray::DeleteAll), Teardown empties them first.
		void SetArray(void* array, const std::vector<void*>& elements)
		{
			void** data = nullptr;

			if (!elements.empty())
			{
				data = static_cast<void**>(Memory::Allocate(elements.size() * sizeof(void*), 16));
				memcpy(data, elements.data(), elements.size() * sizeof(void*));
			}

			if (Tracking)
			{
				Tracking->Arrays.push_back(array);

				if (data)
				{
					Tracking->Buffers.push_back(data);
				}
			}

			uint32_t count = (uint32_t)elements.size();
			At<void**>(array, 0) = data;
			At<uint32_t>(array, 4) = (count << 16) | ArrayNotOwned | (count & 0x3FFF);
		}

		uint32_t GetArrayCount(const void* array)
		{
			return *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(array) + 4) >> 16;
		}

		void** GetArrayData(const void* array)
		{
			return *reinterpret_cast<void** const*>(array);
		}

		void SetLoaded(HandleContainer* container)
		{
			if (container && container->m_Object)
			{
				_InterlockedOr(reinterpret_cast<volatile long*>(&container->m_HardRefCount), (long)0x80000000);
			}
		}

		// A pointer member holding a constructed child (ConstantData, an inner script, a value)
		void SetOwned(void* object, uint32_t offset, void* child)
		{
			At<void*>(object, offset) = child;

			if (Tracking)
			{
				Tracking->Owned.push_back(&At<void*>(object, offset));
			}
		}

		void* GetObject(const HandleContainer* container)
		{
			return container && (container->m_HardRefCount & 0x80000000) ? container->m_Object : nullptr;
		}

		void Initialize(const Catalog::ClassInfo* info, void* object)
		{
			if (info->Descriptor->m_InitializeObject)
			{
				// InitType 0 (the load path, Definition::Initialize applies its fixups for it), InitInfo is unused
				uint8_t initInfo[64] = {};
				info->Descriptor->m_InitializeObject(object, (InitType)0, initInfo);
			}
		}

		const Catalog::PropertyInfo* FindDataProperty(const Catalog::ClassInfo* dataClass, uint32_t propertyID)
		{
			std::vector<const Catalog::PropertyInfo*> properties;
			Values::GetDataProperties(dataClass, properties);

			for (const Catalog::PropertyInfo* property : properties)
			{
				if (property->ID == propertyID)
				{
					return property;
				}
			}

			return nullptr;
		}

		// Everything a link end can be: a port (flow links) or a data provider (data links)
		struct Endpoint
		{
			uint8_t* Object = nullptr;
			// Flow: the port's direction. Data: which ways the provider can go.
			bool CanOutput = false;
			bool CanInput = false;
		};

		struct BuildClasses
		{
			const Catalog::ClassInfo* Definition;
			const Catalog::ClassInfo* Content;
			const Catalog::ClassInfo* Instance;
			const Catalog::ClassInfo* Port;
			const Catalog::ClassInfo* Argument;
			const Catalog::ClassInfo* ScriptArgument;
			const Catalog::ClassInfo* PortConnection;
			const Catalog::ClassInfo* ArgumentConnection;
			const Catalog::ClassInfo* ScopedArgument;
			const Catalog::ClassInfo* ScopedArgumentsData;
			const Catalog::ClassInfo* ProviderData;
			const Catalog::ClassInfo* Parameter;
			const Catalog::ClassInfo* Variable;
			const Catalog::ClassInfo* VariableDefinition;
		};

		// One DominoScriptContent: the script definition, or the inner script of a scoped operator
		struct BuildContext
		{
			const Graph::Script* Script;
			const BuildClasses* Classes;
			uint8_t* Content = nullptr;
			// Only the script file's operators get a live status, inner node ids repeat
			bool TopLevel = false;
			// Anchor ports of the start node (inputs of the content) and the end node (its outputs), by anchor id
			std::unordered_map<uint32_t, uint8_t*> StartAnchors;
			std::unordered_map<uint32_t, uint8_t*> EndAnchors;
			// Start node data: DominoScriptArgument by argument id
			std::unordered_map<uint32_t, uint8_t*> Arguments;
			std::unordered_map<int, uint8_t*> Operators;
			// Ports that aren't members of their operator (an embedded script's), (node, port) -> DominoPort
			std::map<std::pair<int, uint32_t>, uint8_t*> DynamicPorts;
			// (node, property) -> DominoOperatorArgument, (variable node, ValuePinID) -> DominoVariable,
			// (StartNodeID, argument id) -> DominoScriptArgument
			std::map<std::pair<int, uint32_t>, std::pair<uint8_t*, Catalog::ArgumentDirection>> Providers;
		};

		Endpoint GetPort(BuildContext& context, int node, uint32_t port)
		{
			if (node == Graph::StartNodeID || node == Graph::EndNodeID)
			{
				auto& anchors = node == Graph::StartNodeID ? context.StartAnchors : context.EndAnchors;
				auto found = anchors.find(port);
				bool start = node == Graph::StartNodeID;

				return found != anchors.end() ? Endpoint{ found->second, start, !start } : Endpoint{};
			}

			auto op = context.Operators.find(node);
			const Graph::Node* graphNode = context.Script->FindNode(node);

			if (op == context.Operators.end() || !graphNode)
			{
				return {};
			}

			std::vector<Catalog::PortInfo> ports = Graph::GetPorts(*graphNode);
			const Catalog::PortInfo* portInfo = Graph::FindPort(ports, port);

			if (!portInfo)
			{
				return {};
			}

			uint8_t* object = op->second + portInfo->Offset;

			if (!portInfo->Offset)
			{
				auto dynamic = context.DynamicPorts.find({ node, port });
				object = dynamic != context.DynamicPorts.end() ? dynamic->second : nullptr;
			}

			bool output = Graph::GetDirection(*graphNode, *portInfo) == Catalog::PortDirection::Out;

			return { object, output, !output };
		}

		Endpoint GetProvider(BuildContext& context, int node, uint32_t property)
		{
			auto found = context.Providers.find({ node, property });

			if (found == context.Providers.end())
			{
				return {};
			}

			uint8_t direction = (uint8_t)found->second.second;

			return { found->second.first, (direction & 2) != 0, (direction & 1) != 0 };
		}

		HandleContainer* MakeHandle(void* object)
		{
			HandleContainer* handle = HandleManager::GetInstance()->CreateHandle(0, object);
			SetLoaded(handle);

			return handle;
		}

		uint8_t* MakeAnchor(BuildContext& context, uint32_t id, Catalog::PortDirection direction)
		{
			uint8_t* anchor = Construct(context.Classes->Port);

			if (anchor)
			{
				At<void*>(anchor, Offsets::ScriptObjectParent) = context.Content;
				At<uint32_t>(anchor, Offsets::PortDirection) = (uint32_t)direction;
				At<uint32_t>(anchor, Offsets::PortPropertyID) = id;
				At<uint8_t>(anchor, Offsets::PortIsAnchor) = 1;
			}

			return anchor;
		}

		// The start and end node: anchor ports in the content's Ports (the first input is the one a script definition
		// starts with) and the DominoScriptArguments the operator fills (a loop's index)
		bool BuildAnchors(Built& built, BuildContext& context, std::vector<void*>& ports)
		{
			for (const Graph::ScopeAnchor& input : Graph::GetInputs(*context.Script))
			{
				uint8_t* anchor = MakeAnchor(context, input.ID, Catalog::PortDirection::In);

				if (!anchor)
				{
					built.Error = "can't construct an anchor port";

					return false;
				}

				context.StartAnchors[input.ID] = anchor;
				ports.push_back(anchor);
			}

			for (const Graph::ScopeAnchor& output : Graph::GetOutputs(*context.Script))
			{
				// An inner operator triggering it ends the content's execution with it as the result's port
				uint8_t* anchor = MakeAnchor(context, output.ID, Catalog::PortDirection::Out);

				if (!anchor)
				{
					built.Error = "can't construct an anchor port";

					return false;
				}

				context.EndAnchors[output.ID] = anchor;
				ports.push_back(anchor);
			}

			std::vector<void*> arguments;

			for (const Graph::ScopeArgument& argument : Graph::GetArguments(*context.Script))
			{
				if (!argument.Type.IsSet())
				{
					built.Error = context.Script->Name + ": " + argument.Name + " has no type, set one on the inner script's start node";

					return false;
				}

				uint8_t* object = Construct(context.Classes->ScriptArgument);

				if (!object)
				{
					built.Error = "can't construct a script argument";

					return false;
				}

				// Direction 1: passed into the script. Without a complete InternalDataType the argument has no data.
				At<void*>(object, Offsets::ScriptObjectParent) = context.Content;
				At<uint32_t>(object, Offsets::ScriptArgumentDirection) = 1;
				At<uint32_t>(object, Offsets::ScriptArgumentIndexInScript) = (uint32_t)arguments.size();
				memcpy(object + Offsets::ScriptArgumentDataType, &argument.Type, sizeof(argument.Type));
				context.Arguments[argument.ID] = object;
				context.Providers[{ Graph::StartNodeID, argument.ID }] = { object, Catalog::ArgumentDirection::Out };
				arguments.push_back(object);
			}

			// Data from and to the operator's script: read from the start node (In), written through the Return node (Out).
			// The operator copies an In argument's value in when the content is activated, an Out argument's value back
			// out after an execution that wrote it.
			for (const Graph::ScopeData& data : context.Script->Data)
			{
				Catalog::DominoTypeInfo type;
				std::string value;

				if (!Values::ParseDynamicText(data.Value, type, value) || !type.IsSet())
				{
					built.Error = context.Script->Name + ": data " + data.Name + " has no type";

					return false;
				}

				uint8_t* object = Construct(context.Classes->ScriptArgument);

				if (!object)
				{
					built.Error = "can't construct a script argument";

					return false;
				}

				uint32_t id = data.GetID();
				uint8_t direction = (uint8_t)data.Direction;
				At<void*>(object, Offsets::ScriptObjectParent) = context.Content;
				At<uint32_t>(object, Offsets::ScriptArgumentDirection) = direction;
				At<uint32_t>(object, Offsets::ScriptArgumentIndexInScript) = (uint32_t)arguments.size();
				memcpy(object + Offsets::ScriptArgumentDataType, &type, sizeof(type));
				context.Arguments[id] = object;

				if (direction & 1)
				{
					context.Providers[{ Graph::StartNodeID, id }] = { object, Catalog::ArgumentDirection::Out };
				}

				if (direction & 2)
				{
					context.Providers[{ Graph::EndNodeID, id }] = { object, Catalog::ArgumentDirection::In };
				}

				arguments.push_back(object);
			}

			SetArray(context.Content + Offsets::ContentArguments, arguments);

			return true;
		}

		bool BuildVariables(Built& built, BuildContext& context)
		{
			std::unordered_map<std::string, uint8_t*> definitions;
			std::vector<void*> definitionList;

			for (const Graph::Variable& variable : context.Script->Variables)
			{
				uint8_t* definition = Construct(context.Classes->VariableDefinition);

				if (!definition)
				{
					built.Error = "can't construct variable " + variable.Name;

					return false;
				}

				At<void*>(definition, Offsets::ScriptObjectParent) = context.Content;

				Catalog::PropertyInfo dynamic = {};
				dynamic.Type = Catalog::Type_Object;
				dynamic.TypeID = Catalog::DominoDynamicID;
				std::string error;

				if (!Values::Write(definition + Offsets::DefinitionInitialValue, dynamic, variable.Value, error))
				{
					built.Error = "variable " + variable.Name + ": " + error;

					return false;
				}

				definitions[variable.Name] = definition;
				definitionList.push_back(definition);

				if (context.TopLevel)
				{
					built.Variables.push_back({ variable.Name, definition });
				}
			}

			std::unordered_map<uint8_t*, std::vector<void*>> owners;
			std::vector<void*> variableList;

			for (const Graph::Node& node : context.Script->Nodes)
			{
				if (!node.IsVariable())
				{
					continue;
				}

				auto definition = definitions.find(node.Variable);

				if (definition == definitions.end())
				{
					built.Error = "node " + std::to_string(node.ID) + ": no variable " + node.Variable;

					return false;
				}

				uint8_t* variable = Construct(context.Classes->Variable);

				if (!variable)
				{
					built.Error = "can't construct a variable node";

					return false;
				}

				At<void*>(variable, Offsets::ScriptObjectParent) = context.Content;
				At<void*>(variable, Offsets::VariableDefinition) = definition->second;
				owners[definition->second].push_back(variable);
				variableList.push_back(variable);
				context.Providers[{ node.ID, Graph::ValuePinID }] = { variable, Catalog::ArgumentDirection::InOut };
			}

			for (auto& [definition, variables] : owners)
			{
				SetArray(definition + Offsets::DefinitionOwnerVariables, variables);
			}

			SetArray(context.Content + Offsets::ContentVariableDefinitions, definitionList);
			SetArray(context.Content + Offsets::ContentVariables, variableList);

			return true;
		}

		bool BuildContent(Built& built, BuildContext& context, const Catalog::ClassInfo* initializeAs);

		// A scoped operator's inner script: its own DominoScriptContent (with its own context indices, the operator
		// creates an execution context for it), the operator's pointer to it and how the operator finds the anchors:
		// handles for loops, DominoPortConnections (outer port <-> inner anchor) for an embedded script, whose outer
		// ports are DominoPorts of their own in the operator's Ports
		//
		// SubScript (scope nullptr): the inner script is the resolved script file, built as a DominoScriptDefinition of
		// its own like a script that's run, the operator references it (GetInnerScriptContent derefs the reference) and
		// connects to its anchors like an embedded script. Every SubScript node builds its own copy of the file.
		bool BuildScope(Built& built, BuildContext& context, const Graph::Node& node, uint8_t* op, const Graph::ScopeInfo* scope, std::vector<void*>& ports,
			std::unordered_map<uint32_t, uint8_t*>& innerArguments)
		{
			Graph::Node copy;
			const Graph::Script* inner = node.GetInner();

			if (!inner && !scope)
			{
				built.Error = "node " + std::to_string(node.ID) + ": SubScript " + node.SubScript + " wasn't loaded";

				return false;
			}

			if (!inner)
			{
				// Not edited yet: the default anchors, nothing linked to them
				copy.ClassID = node.ClassID;
				inner = &copy.EnsureInner();
			}

			const Catalog::ClassInfo* contentClass = scope ? context.Classes->Content : context.Classes->Definition;
			BuildContext innerContext;
			innerContext.Script = inner;
			innerContext.Classes = context.Classes;
			innerContext.Content = Construct(contentClass);

			if (!innerContext.Content)
			{
				built.Error = "can't construct an inner script";

				return false;
			}

			// A script definition belongs to no operator, the game's are shared by every SubScript running them
			if (scope)
			{
				At<void*>(innerContext.Content, Offsets::ScriptObjectParent) = op;
			}

			if (!BuildContent(built, innerContext, contentClass))
			{
				built.Error = "node " + std::to_string(node.ID) + (scope ? " inner script: " : " SubScript " + node.SubScript + ": ") + built.Error;

				return false;
			}

			if (scope)
			{
				SetOwned(op, scope->ContentOffset, innerContext.Content);
			}
			else
			{
				HandleContainer* reference = HandleManager::GetInstance()->CreateReference(0, innerContext.Content);
				SetLoaded(reference);
				At<HandleContainer*>(op, Graph::SubScriptReferenceOffset) = reference;

				if (Tracking)
				{
					Tracking->References.push_back(&At<HandleContainer*>(op, Graph::SubScriptReferenceOffset));
				}
			}

			innerArguments = innerContext.Arguments;

			if (scope && scope->Kind == Graph::ScopeKind::Loop)
			{
				for (const Graph::ScopeAnchor& anchor : scope->Inputs)
				{
					At<HandleContainer*>(op, anchor.HandleOffset) = MakeHandle(innerContext.StartAnchors[anchor.ID]);
				}

				for (const Graph::ScopeAnchor& anchor : scope->Outputs)
				{
					At<HandleContainer*>(op, anchor.HandleOffset) = MakeHandle(innerContext.EndAnchors[anchor.ID]);
				}

				for (const Graph::ScopeArgument& argument : scope->Arguments)
				{
					At<HandleContainer*>(op, argument.HandleOffset) = MakeHandle(innerContext.Arguments[argument.ID]);
				}

				return true;
			}

			std::vector<void*> connections;

			auto connect = [&](const Graph::ScopeAnchor& anchor, uint8_t* innerAnchor, Catalog::PortDirection direction)
			{
				uint8_t* port = Construct(context.Classes->Port);
				uint8_t* connection = Construct(context.Classes->PortConnection);

				if (!port || !connection)
				{
					return false;
				}

				At<void*>(port, Offsets::ScriptObjectParent) = op;
				At<uint32_t>(port, Offsets::PortDirection) = (uint32_t)direction;
				At<uint32_t>(port, Offsets::PortPropertyID) = anchor.ID;
				ports.push_back(port);
				context.DynamicPorts[{ node.ID, anchor.ID }] = port;

				// ConvertInputPortToDefinition / ConvertOutputPortFromDefinition look the ports up here
				SetOwned(connection, Offsets::PortConnectionExposedPort, port);
				At<HandleContainer*>(connection, Offsets::PortConnectionDefinitionPort) = MakeHandle(innerAnchor);
				connections.push_back(connection);

				return true;
			};

			for (const Graph::ScopeAnchor& anchor : Graph::GetInputs(*inner))
			{
				if (!connect(anchor, innerContext.StartAnchors[anchor.ID], Catalog::PortDirection::In))
				{
					built.Error = "can't construct an embedded script port";

					return false;
				}
			}

			for (const Graph::ScopeAnchor& anchor : Graph::GetOutputs(*inner))
			{
				if (!connect(anchor, innerContext.EndAnchors[anchor.ID], Catalog::PortDirection::Out))
				{
					built.Error = "can't construct an embedded script port";

					return false;
				}
			}

			SetArray(op + Offsets::ScopedInternalPortConnections, connections);

			return true;
		}

		// The inner script's data on the operator's side: a DominoScopedOperatorArgument per entry in the operator's
		// Arguments (linked like any data pin), its value in the operator data's Arguments (DominoScopedOperatorArgumentsData:
		// +4 the DominoDataProviderData holding the value, +8 a handle to the argument; the per context data duplicates
		// them, ConstantData's value is the one used while the pin isn't linked) and a DominoArgumentConnection (+4 the
		// argument, +8 a handle to the inner DominoScriptArgument) in InternalArgumentConnections, which
		// SetupScriptArgumentDataSources turns into the values passed in and out
		// The value of an inner script's data while the operator's pin isn't linked: a SubScript node's own (Node::Arguments)
		// while it still has the file's type, otherwise the inner script's
		std::string GetArgumentValue(const BuildContext& context, const Graph::Node& node, const Graph::ScopeData& entry)
		{
			auto own = node.Arguments.find(entry.Name);

			if (!node.IsSubScript() || own == node.Arguments.end())
			{
				return entry.Value;
			}

			Catalog::DominoTypeInfo ownType, fileType;
			std::string value;

			if (!Values::ParseDynamicText(own->second, ownType, value) || !Values::ParseDynamicText(entry.Value, fileType, value) || !(ownType == fileType))
			{
				cp::LogWarning("%s, node %d: %s's type changed in %s, its value there is used", context.Script->Name.c_str(), node.ID, entry.Name.c_str(),
					node.SubScript.c_str());

				return entry.Value;
			}

			return own->second;
		}

		bool BuildScopeData(Built& built, BuildContext& context, const Graph::Node& node, uint8_t* op, uint8_t* data,
			const std::unordered_map<uint32_t, uint8_t*>& innerArguments, std::vector<void*>& arguments)
		{
			std::vector<Graph::ScopeData> scopeData = Graph::GetScopeData(node);

			if (scopeData.empty())
			{
				return true;
			}

			std::vector<void*> values;
			std::vector<void*> connections;

			for (const Graph::ScopeData& entry : scopeData)
			{
				uint32_t id = entry.GetID();
				auto inner = innerArguments.find(id);

				if (inner == innerArguments.end())
				{
					continue;
				}

				if (arguments.size() >= MaxArguments)
				{
					cp::LogWarning("%s, node %d: more than %u data pins, the rest is ignored", context.Script->Name.c_str(), node.ID, (unsigned)MaxArguments);
					break;
				}

				uint8_t* argument = Construct(context.Classes->ScopedArgument);
				uint8_t* value = Construct(context.Classes->ProviderData);
				uint8_t* argumentData = Construct(context.Classes->ScopedArgumentsData);
				uint8_t* connection = Construct(context.Classes->ArgumentConnection);

				if (!argument || !value || !argumentData || !connection)
				{
					built.Error = "node " + std::to_string(node.ID) + ": can't construct the inner script's data " + entry.Name;

					return false;
				}

				Catalog::PropertyInfo dynamic = {};
				dynamic.Type = Catalog::Type_Object;
				dynamic.TypeID = Catalog::DominoDynamicID;
				std::string error;

				if (!Values::Write(value + Offsets::ProviderDataValue, dynamic, GetArgumentValue(context, node, entry), error))
				{
					built.Error = "node " + std::to_string(node.ID) + ", data " + entry.Name + ": " + error;

					return false;
				}

				At<void*>(argument, Offsets::ScriptObjectParent) = op;
				At<uint32_t>(argument, Offsets::ArgumentDirection) = (uint32_t)entry.Direction;
				At<uint32_t>(argument, Offsets::ArgumentPropertyID) = id;
				At<uint32_t>(argument, Offsets::ArgumentIndex) = (uint32_t)arguments.size();
				arguments.push_back(argument);
				context.Providers[{ node.ID, id }] = { argument, entry.Direction };

				SetOwned(argumentData, Offsets::ArgumentsDataData, value);
				At<HandleContainer*>(argumentData, Offsets::ArgumentsDataArgument) = MakeHandle(argument);
				values.push_back(argumentData);

				SetOwned(connection, Offsets::ArgumentConnectionExposedArg, argument);
				At<HandleContainer*>(connection, Offsets::ArgumentConnectionDefinitionArg) = MakeHandle(inner->second);
				connections.push_back(connection);
			}

			SetArray(data + Offsets::ScopedDataArguments, values);
			SetArray(op + Offsets::ScopedInternalArgumentConnections, connections);

			return true;
		}

		bool BuildOperator(Built& built, BuildContext& context, const Graph::Node& node)
		{
			const Graph::Script& script = *context.Script;
			const Catalog::OperatorInfo* info = Catalog::FindOperator(node.ClassID);

			if (!info || !info->DataClass)
			{
				built.Error = "node " + std::to_string(node.ID) + ": unknown operator " + Catalog::GetNameOrHash(node.ClassID);

				return false;
			}

			uint8_t* op = Construct(info->Class);
			uint8_t* data = Construct(info->DataClass);

			if (!op || !data)
			{
				built.Error = "node " + std::to_string(node.ID) + ": can't construct " + info->Class->Name;

				return false;
			}

			At<void*>(op, Offsets::ScriptObjectParent) = context.Content;
			At<uint32_t>(op, Offsets::OperatorDataClassID) = info->DataClass->ID;
			SetOwned(op, Offsets::OperatorConstantData, data);
			At<void*>(data, Offsets::DataOwner) = op;

			std::vector<void*> ports;

			for (const Catalog::PortInfo& port : info->Ports)
			{
				uint8_t* portObject = op + port.Offset;
				At<void*>(portObject, Offsets::ScriptObjectParent) = op;
				At<uint32_t>(portObject, Offsets::PortDirection) = (uint32_t)Graph::GetDirection(node, port);
				At<uint32_t>(portObject, Offsets::PortPropertyID) = port.ID;
				At<uint8_t>(portObject, Offsets::PortIsAnchor) = 0;
				ports.push_back(portObject);
			}

			std::unordered_map<uint32_t, uint8_t*> innerArguments;

			const Graph::ScopeInfo* scope = Graph::GetScope(node.ClassID);

			if ((scope || node.IsSubScript()) && !BuildScope(built, context, node, op, scope, ports, innerArguments))
			{
				return false;
			}

			SetArray(op + Offsets::OperatorPorts, ports);

			for (auto& [key, value] : node.Values)
			{
				bool isData = false;
				std::vector<uint32_t> path;
				const Catalog::PropertyInfo* property = nullptr;
				uint32_t offset = 0;

				if (!Graph::ParseValueKey(key, isData, path) || !Values::Resolve(isData ? info->DataClass : info->Class, path, property, offset))
				{
					cp::LogWarning("%s, node %d: %s doesn't exist, ignored", script.Name.c_str(), node.ID, key.c_str());
					continue;
				}

				// Set from Node::SubScript
				if (node.IsSubScript() && !isData && offset == Graph::SubScriptReferenceOffset)
				{
					continue;
				}

				std::string error;

				if (!Values::Write((isData ? data : op) + offset, *property, value, error))
				{
					cp::LogWarning("%s, node %d: %s = %s: %s", script.Name.c_str(), node.ID, key.c_str(), value.c_str(), error.c_str());
				}
			}

			// Data pins
			std::vector<void*> arguments;

			for (auto& [propertyID, direction] : node.Pins)
			{
				const Catalog::PropertyInfo* property = FindDataProperty(info->DataClass, propertyID);

				if (!property)
				{
					cp::LogWarning("%s, node %d: data pin %s doesn't exist, ignored", script.Name.c_str(), node.ID, Catalog::GetNameOrHash(propertyID).c_str());
					continue;
				}

				if (arguments.size() >= MaxArguments)
				{
					cp::LogWarning("%s, node %d: more than %u data pins, the rest is ignored", script.Name.c_str(), node.ID, (unsigned)MaxArguments);
					break;
				}

				// A dynamic value without a type is never read or written, give it the type the game's scripts use
				if (Values::IsDynamic(*property) && !Values::ReadDynamicType(data + property->Offset).IsSet())
				{
					Catalog::DominoTypeInfo type;

					if (Catalog::GetLearnedDynamicType(info->DataClass->ID, propertyID, type))
					{
						std::string error;
						Values::Write(data + property->Offset, *property, Values::MakeDynamicText(type, Values::GetDefaultValue(type)), error);
					}
					else
					{
						cp::LogWarning("%s, node %d: %s has no type, set one in the inspector or it can't pass data", script.Name.c_str(), node.ID, property->Name.c_str());
					}
				}

				uint8_t* argument = Construct(context.Classes->Argument);

				if (!argument)
				{
					built.Error = "can't construct an operator argument";

					return false;
				}

				At<void*>(argument, Offsets::ScriptObjectParent) = op;
				At<uint32_t>(argument, Offsets::ArgumentDirection) = (uint32_t)direction;
				At<uint32_t>(argument, Offsets::ArgumentPropertyID) = propertyID;
				At<uint32_t>(argument, Offsets::ArgumentIndex) = (uint32_t)arguments.size();
				arguments.push_back(argument);
				context.Providers[{ node.ID, propertyID }] = { argument, direction };
			}

			if (!BuildScopeData(built, context, node, op, data, innerArguments, arguments))
			{
				return false;
			}

			SetArray(op + Offsets::OperatorArguments, arguments);

			context.Operators[node.ID] = op;

			if (context.TopLevel)
			{
				built.Operators.push_back({ node.ID, op });
			}

			return true;
		}

		void BuildLinks(BuildContext& context)
		{
			const Graph::Script& script = *context.Script;
			// In link order, flow: output -> inputs it triggers, data: provider -> the providers on the other end
			std::vector<std::pair<uint8_t*, std::vector<void*>>> flow;
			std::vector<std::pair<uint8_t*, std::vector<void*>>> data;

			auto add = [](std::vector<std::pair<uint8_t*, std::vector<void*>>>& list, uint8_t* from, uint8_t* to)
			{
				auto entry = std::find_if(list.begin(), list.end(), [from](const auto& pair) { return pair.first == from; });

				if (entry == list.end())
				{
					list.push_back({ from, {} });
					entry = list.end() - 1;
				}

				if (std::find(entry->second.begin(), entry->second.end(), to) == entry->second.end())
				{
					entry->second.push_back(to);
				}
			};

			for (const Graph::Link& link : script.Links)
			{
				Endpoint from = link.Data ? GetProvider(context, link.FromNode, link.FromPort) : GetPort(context, link.FromNode, link.FromPort);
				Endpoint to = link.Data ? GetProvider(context, link.ToNode, link.ToPort) : GetPort(context, link.ToNode, link.ToPort);

				if (!from.Object || !to.Object || from.Object == to.Object)
				{
					cp::LogWarning("%s: %s link %d -> %d has a missing end, ignored", script.Name.c_str(), link.Data ? "data" : "flow", link.FromNode, link.ToNode);
					continue;
				}

				if (!from.CanOutput || !to.CanInput)
				{
					cp::LogWarning("%s: %s link %d -> %d doesn't go from an output to an input", script.Name.c_str(), link.Data ? "data" : "flow", link.FromNode, link.ToNode);
				}

				if (link.Data)
				{
					add(data, from.Object, to.Object);
					add(data, to.Object, from.Object);
				}
				else
				{
					add(flow, from.Object, to.Object);
				}
			}

			for (auto& [port, targets] : flow)
			{
				SetArray(port + Offsets::PortConnections, targets);
			}

			for (auto& [provider, connections] : data)
			{
				SetArray(provider + Offsets::ProviderConnections, connections);
			}
		}

		// Fills context.Content, then its Initialize (ScriptInitEngine: context indices, IsAnchor of its ports). Inner
		// scripts are built first, from BuildOperator.
		bool BuildContent(Built& built, BuildContext& context, const Catalog::ClassInfo* initializeAs)
		{
			std::vector<void*> ports;

			if (!BuildAnchors(built, context, ports) || !BuildVariables(built, context))
			{
				return false;
			}

			std::vector<void*> operatorList;

			for (const Graph::Node& node : context.Script->Nodes)
			{
				if (node.IsVariable())
				{
					continue;
				}

				if (!BuildOperator(built, context, node))
				{
					return false;
				}

				operatorList.push_back(context.Operators[node.ID]);
			}

			BuildLinks(context);

			SetArray(context.Content + Offsets::ContentPorts, ports);
			SetArray(context.Content + Offsets::ContentOperators, operatorList);
			Initialize(initializeAs, context.Content);

			return true;
		}

		// The script's data (DominoScriptArguments of the definition) get their values from the instance's Parameters: a
		// DominoScriptInstanceParameter (+4 Value, a DominoDataProviderData, +8 handle to the argument, +0xC Generator, 0 =
		// the value as it is) per argument. DominoScriptInstance::InternalActivate (UpdateRuntimeParametersData) turns them
		// into the values the execution context starts with, read and write: Out data the script writes ends up in Value.
		// Skipped by the game while the instance has no owner.
		bool BuildParameters(Built& built, BuildContext& context, uint8_t* instance)
		{
			std::vector<void*> parameters;

			if (!context.Script->Data.empty() && !context.Classes->Parameter)
			{
				built.Error = "DominoScriptInstanceParameter not found, the script's data can't be passed in";

				return false;
			}

			for (const Graph::ScopeData& data : context.Script->Data)
			{
				auto argument = context.Arguments.find(data.GetID());

				if (argument == context.Arguments.end())
				{
					continue;
				}

				uint8_t* parameter = Construct(context.Classes->Parameter);
				uint8_t* value = Construct(context.Classes->ProviderData);

				if (!parameter || !value)
				{
					built.Error = "can't construct the script's data " + data.Name;

					return false;
				}

				Catalog::PropertyInfo dynamic = {};
				dynamic.Type = Catalog::Type_Object;
				dynamic.TypeID = Catalog::DominoDynamicID;
				std::string error;

				if (!Values::Write(value + Offsets::ProviderDataValue, dynamic, data.Value, error))
				{
					built.Error = "data " + data.Name + ": " + error;

					return false;
				}

				SetOwned(parameter, Offsets::ParameterValue, value);
				At<HandleContainer*>(parameter, Offsets::ParameterArgument) = MakeHandle(argument->second);
				At<uint32_t>(parameter, Offsets::ParameterGenerator) = 0;
				parameters.push_back(parameter);
				built.Data.push_back({ data.Name, value });
			}

			SetArray(instance + Offsets::InstanceParameters, parameters);

			return true;
		}

		bool Build(Built& built, const Graph::Script& script)
		{
			BuildClasses classes = {};
			classes.Definition = Catalog::FindClass(Catalog::DominoScriptDefinitionID);
			classes.Content = Catalog::FindClass(Catalog::DominoScriptContentID);
			classes.Instance = Catalog::FindClass(Catalog::DominoScriptInstanceID);
			classes.Port = Catalog::FindClass(Catalog::DominoPortID);
			classes.Argument = Catalog::FindClass(Catalog::DominoOperatorArgumentID);
			classes.ScriptArgument = Catalog::FindClass(Catalog::DominoScriptArgumentID);
			classes.PortConnection = Catalog::FindClass(Catalog::DominoPortConnectionID);
			classes.ArgumentConnection = Catalog::FindClass(Catalog::DominoArgumentConnectionID);
			classes.ScopedArgument = Catalog::FindClass(Catalog::DominoScopedOperatorArgumentID);
			classes.ScopedArgumentsData = Catalog::FindClass(Catalog::DominoScopedOperatorArgumentsDataID);
			classes.ProviderData = Catalog::FindClass(Catalog::DominoDataProviderDataID);
			classes.Parameter = Catalog::FindClass(Catalog::DominoScriptInstanceParameterID);
			classes.Variable = Catalog::FindClass(Catalog::DominoVariableID);
			classes.VariableDefinition = Catalog::FindClass(Catalog::DominoVariableDefinitionID);

			if (!classes.Definition || !classes.Content || !classes.Instance || !classes.Port || !classes.Argument || !classes.ScriptArgument ||
				!classes.PortConnection || !classes.ArgumentConnection || !classes.ScopedArgument || !classes.ScopedArgumentsData || !classes.ProviderData ||
				!classes.Variable || !classes.VariableDefinition)
			{
				built.Error = "Domino classes not found";

				return false;
			}

			BuildContext context;
			context.Script = &script;
			context.Classes = &classes;
			context.TopLevel = true;
			context.Content = Construct(classes.Definition);

			if (!context.Content)
			{
				built.Error = "can't construct the script definition";

				return false;
			}

			if (!BuildContent(built, context, classes.Definition))
			{
				return false;
			}

			uint8_t* instance = Construct(classes.Instance);

			if (!instance)
			{
				built.Error = "can't construct the script instance";

				return false;
			}

			built.Allocated.Instance = instance;
			HandleManager* handles = HandleManager::GetInstance();
			HandleContainer* definitionReference = handles->CreateReference(0, context.Content);
			SetLoaded(definitionReference);
			At<HandleContainer*>(instance, Offsets::InstanceDefinition) = definitionReference;
			At<uint8_t>(instance, Offsets::InstanceEnabled) = 1;

			// The instance's release drops its reference, the last one would queue the definition for the engine's unloading
			// (OnHardRefCountToZero). The run's own keeps it alive until Teardown.
			_InterlockedIncrement(reinterpret_cast<volatile long*>(&definitionReference->m_HardRefCount));
			built.Allocated.HardRefs.push_back(definitionReference);

			// Operators take the world (Entity::AssociatedWorld, +0x5C) and positions from the owner without checking it
			void* owner = Values::ResolveEntity(script.Owner);

			if (!owner && script.Owner != "none")
			{
				built.Error = "owner entity " + script.Owner + " not found";

				return false;
			}

			At<void*>(instance, Offsets::InstanceOwner) = owner;
			built.Owner = script.Owner;

			if (!BuildParameters(built, context, instance))
			{
				return false;
			}

			if (!owner && !script.Data.empty())
			{
				cp::LogWarning("%s: without an owner entity the script's data isn't passed in", script.Name.c_str());
			}

			if (owner && script.Owner != "player")
			{
				built.OwnerHandle = handles->CreateHandle(0, owner);
				built.Allocated.SoftRefs.push_back(built.OwnerHandle);
			}

			// The manager's arrays hold their own handles
			HandleContainer* instanceHandle = handles->CreateHandle(0, instance);
			SetLoaded(instanceHandle);
			built.Allocated.SoftRefs.push_back(instanceHandle);
			At<uint64_t>(instance, Offsets::InstanceContextID) = instanceHandle->m_ObjectID;

			Initialize(classes.Instance, instance);

			built.Definition = context.Content;
			built.Instance = instance;

			Hook::CallClassMethod<char, void*>(ScriptInstanceStartScriptFunc, instance);
			built.Started = true;

			cp::Log("Started %s (%u nodes, %u links, %u variables)", script.Name.c_str(), (unsigned)script.Nodes.size(), (unsigned)script.Links.size(),
				(unsigned)script.Variables.size());

			return true;
		}

		// An access violation while building leaves the run failed instead of crashing the game. Whatever the game did
		// with the half built script before it stays as it is.
		bool TryBuild(Built& built, const Graph::Script& script, bool& crashed)
		{
			crashed = false;
			Tracking = &built.Allocated;

			__try
			{
				bool result = Build(built, script);
				Tracking = nullptr;

				return result;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				Tracking = nullptr;
				crashed = true;

				return false;
			}
		}

		// Freeing a run, the way the engine unloads objects: ReleaseResources (vtable +0x1C, drops the handles and
		// references the object holds, ManagedObject's takes it out of the handle table), then the destructor (vtable +0,
		// not deleting), then the memory.
		//
		//   1. The instance's ReleaseResources (0x728F80): DominoLoadedScriptGroup::RemoveScript, DestroyExecutionContext
		//      (frees the per context data the game duplicated, inner contexts with it), drops the definition reference.
		//      Only once the active group let go of it (StopScript, then +0x3B in the active group and IsActive clear).
		//   2. Detach what the builder filled in: the game's destructors delete the elements of the arrays they own
		//      (content Ports and Arguments, operator Arguments, a scoped operator's connections, ...) and the objects
		//      behind some pointers (ConstantData, EmbeddedScript's inner content), every one of them is freed here
		//      instead. A SubScript's reference is swapped for the invalid container, its release is the run's.
		//   3. ReleaseResources and destructors of all of them, the memory stays until 4: releasing a handle reads its
		//      object's flags.
		//   4. The references and handles the run holds, then the memory.
		constexpr uintptr_t InvalidHandleContainer = 0x4DD5F8C;
		constexpr uint32_t ReleaseResourcesSlot = 7;
		constexpr uint32_t InstanceInActiveGroup = 0x3B;
		// Domino updates between StopScript and freeing
		constexpr uint32_t ReleaseDelay = 3;

		uint32_t Frame = 0;

		void CallVirtual(void* object, uint32_t slot)
		{
			Hook::CallClassMethod<void, void*>((*reinterpret_cast<uintptr_t**>(object))[slot], object);
		}

		void ReleaseRef(HandleContainer* container, bool hard)
		{
			if (!container || reinterpret_cast<uintptr_t>(container) == InvalidHandleContainer)
			{
				return;
			}

			_InterlockedDecrement(reinterpret_cast<volatile long*>(hard ? &container->m_HardRefCount : &container->m_SoftRefCount));

			// Destroying it straight away, not through OnHardRefCountToZero: only does something once nothing uses it
			if (container->m_SoftRefCount == 0 && (container->m_HardRefCount & 0xFFFFFF) == 0)
			{
				HandleManager::GetInstance()->DestroyHandleContainer(container);
			}
		}

		void Teardown(Allocations& allocated)
		{
			if (allocated.Instance)
			{
				CallVirtual(allocated.Instance, ReleaseResourcesSlot);
			}

			for (void** slot : allocated.Owned)
			{
				*slot = nullptr;
			}

			for (void* array : allocated.Arrays)
			{
				At<void*>(array, 0) = nullptr;
				At<uint32_t>(array, 4) = 0;
			}

			for (HandleContainer** slot : allocated.References)
			{
				allocated.HardRefs.push_back(*slot);
				*slot = reinterpret_cast<HandleContainer*>(InvalidHandleContainer);
			}

			for (uint8_t* object : allocated.Objects)
			{
				if (object != allocated.Instance)
				{
					CallVirtual(object, ReleaseResourcesSlot);
				}
			}

			for (uint8_t* object : allocated.Objects)
			{
				Hook::CallClassMethod<void*, void*, char>((*reinterpret_cast<uintptr_t**>(object))[0], object, 0);
			}

			for (HandleContainer* container : allocated.HardRefs)
			{
				ReleaseRef(container, true);
			}

			for (HandleContainer* container : allocated.SoftRefs)
			{
				ReleaseRef(container, false);
			}

			for (uint8_t* object : allocated.Objects)
			{
				Memory::Free(object);
			}

			for (void* buffer : allocated.Buffers)
			{
				Memory::Free(buffer);
			}

			allocated = Allocations();
		}

		bool TryTeardown(Allocations* allocated)
		{
			__try
			{
				Teardown(*allocated);

				return true;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return false;
			}
		}

		// Whether the game let go of a run's instance
		bool CanRelease(const Built& built)
		{
			uint8_t* instance = built.Allocated.Instance;

			if (!built.Started || !instance)
			{
				return true;
			}

			return Frame - built.StoppedAt >= ReleaseDelay && !At<uint8_t>(instance, InstanceInActiveGroup) && !At<uint8_t>(instance, Offsets::InstanceIsActive);
		}

		// Cleared runs are freed once the game let go of them, failed ones right away
		void ProcessReleases()
		{
			std::erase_if(Runs, [](Built& built)
			{
				if (!built.Clearing || !CanRelease(built))
				{
					return false;
				}

				// An access violation while building leaves no telling what the game holds on to
				if (!built.Crashed)
				{
					size_t objects = built.Allocated.Objects.size();

					if (TryTeardown(&built.Allocated))
					{
						cp::Log("Freed %s (%u objects)", built.Name.c_str(), (unsigned)objects);
					}
					else
					{
						cp::LogError("Freeing %s failed, the rest of it is left in memory", built.Name.c_str());
					}
				}

				return true;
			});
		}

		void* TryConstruct(const Catalog::ClassInfo* info)
		{
			__try
			{
				return Construct(info);
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return nullptr;
			}
		}

		// DominoManager's script update reads Owner->AssociatedWorld of every active script, and Owner is a plain pointer.
		// The player entity gets replaced (SetPlayerEntityBuilder, outfit changes, ...), so a player owned script follows the
		// current player, other owners are followed through their handle (nullptr once the entity is gone, which the
		// manager checks for).
		void UpdateOwners()
		{
			for (Built& built : Runs)
			{
				if (!built.Instance || built.Owner == "none")
				{
					continue;
				}

				void* owner = built.Owner == "player" ? Values::ResolveEntity("player") : GetObject(built.OwnerHandle);
				void*& current = At<void*>(built.Instance, Offsets::InstanceOwner);

				if (current != owner)
				{
					current = owner;

					if (!owner)
					{
						cp::LogWarning("%s: owner entity %s is gone", built.Name.c_str(), built.Owner.c_str());
					}
				}
			}
		}

		void StopRun(Built& built)
		{
			if (built.Instance && built.Started && !built.Stopped)
			{
				Hook::CallClassMethod<void, void*>(ScriptInstanceStopScriptFunc, built.Instance);
				built.StoppedAt = Frame;
				cp::Log("Stopped %s", built.Name.c_str());
			}

			built.Stopped = true;
		}

		void ProcessCommands()
		{
			std::vector<Command> commands;

			{
				std::lock_guard lock(CommandLock);
				commands.swap(Commands);
			}

			for (Command& command : commands)
			{
				switch (command.Kind)
				{
				case Command::Type::Run:
				{
					Built built;
					built.ID = command.ID;
					built.Name = command.Script.Name;

					bool crashed = false;

					if (!Graph::ResolveSubScripts(command.Script, built.Error) || !TryBuild(built, command.Script, crashed))
					{
						if (crashed)
						{
							built.Error = "access violation while building";
							built.Crashed = true;
						}

						cp::LogError("Can't run %s: %s", built.Name.c_str(), built.Error.c_str());
						built.Stopped = true;
					}

					Runs.push_back(std::move(built));
					break;
				}

				case Command::Type::Stop:
					for (Built& built : Runs)
					{
						if (built.ID == command.ID)
						{
							StopRun(built);
						}
					}
					break;

				case Command::Type::StopAll:
					for (Built& built : Runs)
					{
						StopRun(built);
					}
					break;

				case Command::Type::ClearStopped:
					for (Built& built : Runs)
					{
						built.Clearing |= built.Stopped;
					}
					break;
				}
			}
		}

		void ProcessPrototypes()
		{
			std::vector<uint32_t> requests;

			{
				std::lock_guard lock(PrototypeLock);
				requests.assign(PrototypeRequests.begin(), PrototypeRequests.end());
				PrototypeRequests.clear();
			}

			for (uint32_t classID : requests)
			{
				void* prototype = TryConstruct(Catalog::FindClass(classID));
				std::lock_guard lock(PrototypeLock);
				Prototypes[classID] = prototype;
			}
		}

		// The context data of a context index, nullptr if it doesn't exist (yet). No C++ objects so it can use SEH.
		uint8_t* GetContextData(uint8_t* instance, uint8_t* definition, uint32_t index)
		{
			__try
			{
				uint8_t* context = At<uint8_t*>(instance, Offsets::InstanceContext);
				uint32_t count = At<uint32_t>(definition, Offsets::ContentNextContextIndex);

				if (!context || index >= count)
				{
					return nullptr;
				}

				uint8_t** data = At<uint8_t**>(context, Offsets::ContextDataArray);

				return data ? data[index] : nullptr;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return nullptr;
			}
		}

		void ReadNodeStatus(uint8_t* data, NodeStatus* status)
		{
			__try
			{
				status->State = At<int32_t>(data, Offsets::DataState);
				status->ExecutionCount = At<uint32_t>(data, Offsets::DataExecutionCount);
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				status->State = -1;
			}
		}

		void ReadVariableValue(uint8_t* data, std::string* value)
		{
			Catalog::PropertyInfo dynamic = {};
			dynamic.Type = Catalog::Type_Object;
			dynamic.TypeID = Catalog::DominoDynamicID;
			*value = Values::Read(data + Offsets::ProviderDataValue, dynamic);
		}

		bool TryReadVariableValue(uint8_t* data, std::string* value)
		{
			__try
			{
				ReadVariableValue(data, value);

				return true;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return false;
			}
		}

		void UpdateStatus()
		{
			std::vector<RunStatus> status;

			for (Built& built : Runs)
			{
				if (built.Clearing)
				{
					continue;
				}

				RunStatus run;
				run.ID = built.ID;
				run.Name = built.Name;
				run.Started = built.Started;
				run.Stopped = built.Stopped;
				run.Error = built.Error;

				if (built.Instance)
				{
					run.InstanceState = At<int32_t>(built.Instance, Offsets::InstanceState);
					run.IsActive = At<uint8_t>(built.Instance, Offsets::InstanceIsActive) != 0;

					for (auto& [node, op] : built.Operators)
					{
						NodeStatus& nodeStatus = run.Nodes[node];

						if (uint8_t* data = GetContextData(built.Instance, built.Definition, At<uint32_t>(op, Offsets::OperatorContextIndex)))
						{
							ReadNodeStatus(data, &nodeStatus);
						}
					}

					for (auto& [name, definition] : built.Variables)
					{
						if (uint8_t* data = GetContextData(built.Instance, built.Definition, At<uint32_t>(definition, Offsets::DefinitionContextIndex)))
						{
							std::string value;

							if (TryReadVariableValue(data, &value))
							{
								run.Variables[name] = value;
							}
						}
					}

					for (auto& [name, data] : built.Data)
					{
						std::string value;

						if (TryReadVariableValue(data, &value))
						{
							run.Data[name] = value;
						}
					}
				}

				status.push_back(std::move(run));
			}

			std::lock_guard lock(StatusLock);
			Status.swap(status);
		}

		ClassDescriptor* GetClassDescriptor(void* object)
		{
			uintptr_t getter = (*reinterpret_cast<uintptr_t**>(object))[5];

			return getter ? Hook::CallCdeclMethod<ClassDescriptor*>(getter) : nullptr;
		}

		void LearnDynamicTypes(uint8_t* data, uint32_t dataClassID)
		{
			const Catalog::ClassInfo* dataClass = Catalog::FindClass(dataClassID);

			if (!dataClass)
			{
				return;
			}

			std::vector<const Catalog::PropertyInfo*> properties;
			Values::GetDataProperties(dataClass, properties);

			for (const Catalog::PropertyInfo* property : properties)
			{
				if (Values::IsDynamic(*property))
				{
					Catalog::DominoTypeInfo type = Values::ReadDynamicType(data + property->Offset);

					if (type.IsSet())
					{
						Catalog::LearnDynamicType(dataClassID, property->ID, type);
					}
				}
			}
		}

		void LearnFromDefinition(uint8_t* definition)
		{
			void** operators = GetArrayData(definition + Offsets::ContentOperators);
			uint32_t count = GetArrayCount(definition + Offsets::ContentOperators);

			for (uint32_t i = 0; operators && i < count; i++)
			{
				uint8_t* op = static_cast<uint8_t*>(operators[i]);
				ClassDescriptor* descriptor = op ? GetClassDescriptor(op) : nullptr;

				if (!descriptor)
				{
					continue;
				}

				uint32_t classID = descriptor->m_ClassID;
				uint32_t dataClassID = At<uint32_t>(op, Offsets::OperatorDataClassID);

				if (dataClassID)
				{
					Catalog::LearnDataClass(classID, dataClassID);

					if (uint8_t* constantData = At<uint8_t*>(op, Offsets::OperatorConstantData))
					{
						LearnDynamicTypes(constantData, dataClassID);
					}
				}

				void** ports = GetArrayData(op + Offsets::OperatorPorts);
				uint32_t portCount = GetArrayCount(op + Offsets::OperatorPorts);

				for (uint32_t port = 0; ports && port < portCount; port++)
				{
					uint8_t* portObject = static_cast<uint8_t*>(ports[port]);
					uint32_t direction = portObject ? At<uint32_t>(portObject, Offsets::PortDirection) : 0;

					if (direction == 1 || direction == 2)
					{
						Catalog::LearnPortDirection(classID, At<uint32_t>(portObject, Offsets::PortPropertyID), (Catalog::PortDirection)direction);
					}
				}

				void** arguments = GetArrayData(op + Offsets::OperatorArguments);
				uint32_t argumentCount = GetArrayCount(op + Offsets::OperatorArguments);

				for (uint32_t argument = 0; arguments && argument < argumentCount; argument++)
				{
					uint8_t* argumentObject = static_cast<uint8_t*>(arguments[argument]);
					uint32_t direction = argumentObject ? At<uint32_t>(argumentObject, Offsets::ArgumentDirection) & 3 : 0;

					if (direction)
					{
						Catalog::LearnArgument(classID, At<uint32_t>(argumentObject, Offsets::ArgumentPropertyID), (Catalog::ArgumentDirection)direction);
					}
				}

				LearnedOperatorClasses.insert(classID);
			}
		}

		void LearnFromArray(uint8_t* array)
		{
			HandleContainer** scripts = reinterpret_cast<HandleContainer**>(GetArrayData(array));
			uint32_t count = GetArrayCount(array);

			for (uint32_t i = 0; scripts && i < count; i++)
			{
				uint8_t* instance = static_cast<uint8_t*>(GetObject(scripts[i]));
				uint8_t* definition = instance ? static_cast<uint8_t*>(GetObject(At<HandleContainer*>(instance, Offsets::InstanceDefinition))) : nullptr;

				if (definition)
				{
					LearnFromDefinition(definition);
				}
			}
		}

		bool LearnFromManager(uint8_t* manager)
		{
			__try
			{
				LearnFromArray(manager + Offsets::ManagerCreatedScripts);
				LearnFromArray(manager + Offsets::ManagerLoadedScripts);

				return true;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return false;
			}
		}

		void Learn(uint8_t* manager)
		{
			if (!Catalog::IsInitialized() || ++UpdateCount % LearnInterval)
			{
				return;
			}

			// Only walk the scripts again when the loaded set changed
			uintptr_t signature = GetArrayCount(manager + Offsets::ManagerCreatedScripts) * 0x10001 + GetArrayCount(manager + Offsets::ManagerLoadedScripts) +
				reinterpret_cast<uintptr_t>(GetArrayData(manager + Offsets::ManagerLoadedScripts));

			if (signature == LastLearnedScripts)
			{
				return;
			}

			LastLearnedScripts = signature;

			if (!LearnFromManager(manager))
			{
				cp::LogWarning("Reading the loaded scripts failed, learning skipped");
			}

			LearnedOperatorCount = (uint32_t)LearnedOperatorClasses.size();
			Catalog::SaveLearned();
		}

		char __fastcall UpdateHook(uint8_t* manager, void*)
		{
			Running = true;
			Frame++;

			if (Catalog::IsInitialized())
			{
				ProcessPrototypes();
				UpdateOwners();
				ProcessCommands();
				ProcessReleases();
				Learn(manager);
				UpdateStatus();
			}

			char result = Hook::CallClassMethod<char, uint8_t*>(DominoManagerUpdateFunc, manager);

			// The scripts' own operators can replace the player during the update
			UpdateOwners();

			return result;
		}

		void Queue(Command&& command)
		{
			std::lock_guard lock(CommandLock);
			Commands.push_back(std::move(command));
		}
	}

	bool Install()
	{
		uintptr_t hook = reinterpret_cast<uintptr_t>(&UpdateHook);

		return cp::Patch::Bytes(UpdateDelegateAddr + 3, { 0xE0, 0x76, 0x64, 0x00 },
			{ (uint8_t)hook, (uint8_t)(hook >> 8), (uint8_t)(hook >> 16), (uint8_t)(hook >> 24) });
	}

	bool IsRunning()
	{
		return Running;
	}

	int Run(const Graph::Script& script)
	{
		Command command;
		command.Kind = Command::Type::Run;
		command.ID = NextRunID++;
		command.Script = script;
		int id = command.ID;
		Queue(std::move(command));

		return id;
	}

	void Stop(int runID)
	{
		Command command;
		command.Kind = Command::Type::Stop;
		command.ID = runID;
		Queue(std::move(command));
	}

	void StopAll()
	{
		Command command;
		command.Kind = Command::Type::StopAll;
		Queue(std::move(command));
	}

	void ClearStopped()
	{
		Command command;
		command.Kind = Command::Type::ClearStopped;
		Queue(std::move(command));
	}

	std::vector<RunStatus> GetRuns()
	{
		std::lock_guard lock(StatusLock);

		return Status;
	}

	const void* GetPrototype(uint32_t classID)
	{
		std::lock_guard lock(PrototypeLock);

		if (auto found = Prototypes.find(classID); found != Prototypes.end())
		{
			return found->second;
		}

		PrototypeRequests.insert(classID);

		return nullptr;
	}

	uint32_t GetLearnedOperatorCount()
	{
		return LearnedOperatorCount;
	}
}
