// Domino class catalog.
//
// Class descriptors: every scimitar::ClassDescriptor is static data in the exe's initialized .data (0x2743000 -
// 0x2ABD814), the ClassManager only links them up (m_ParentClassDescriptor, m_ClassIndex) when the classes are
// registered. They are found by scanning that range for a name pointer into .rdata (+0xC) whose CRC32 is the class id
// (+0x14), the same rule as the class ids themselves. The exe has 6344 of them.
//
// Properties: PropertyDescriptor is 0x20 bytes: flags, id, TypeData (8 bytes: class/enum id, array size, type,
// associated type...), the direct access info (offset in bits 18-31), get/set/add callbacks. Offsets are absolute in
// the declaring object, an embedded object (type 19) has its own.
//
// Enums: ClassDescriptor::m_Enums is a packed array of {values, enum id, u16 count}, 10 bytes, values are {int value,
// name hash}.
//
// Not every match is a descriptor (a one letter "X" in .data matches its CRC32 by chance), so every pointer and count
// is checked to stay inside the exe image before it is read and a descriptor that fails is skipped.
//
// Operators: every class deriving from scimitar::DominoOperator (121). Their ports are embedded DominoPort members
// (type 19 properties of class DominoPort), a port's DominoPort::PropertyID is the hash of that property. Whether a
// port is an input or an output is only in the script data (DominoPort::Direction, 1 = in, 2 = out). It comes from
// KnownDirections.h (generated from the operators' code, tools/Domino), the ports that table doesn't have are guessed
// from their name. Both give way to what is learned once the game loads a script using the operator (Runtime.cpp).
//
// The data class (DominoOperator::AssociatedDataClassID, the DominoOperatorData the operator's per context data is
// created from) is in the script data too. It is <Operator>Data for 103 of the operators, the others use a parent's
// data class. Learned from loaded scripts as well.

#include "Catalog.h"
#include "KnownDirections.h"
#include <CommunityPatches/Module.h>
#include <zlib.h>
#include <Windows.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <unordered_set>

namespace Catalog
{
	namespace
	{
		// Initialized .data of the exe, where the class descriptors are
		constexpr uintptr_t DescriptorScanStart = 0x2743000;
		constexpr uintptr_t DescriptorScanEnd = 0x2ABD814;
		// .rdata, where the class names are
		constexpr uintptr_t NameStart = 0x1E3A69C;
		constexpr uintptr_t NameEnd = 0x2743000;

		// The whole exe image, everything a descriptor points to is in it
		constexpr uintptr_t ImageStart = 0x401000;
		constexpr uintptr_t ImageEnd = 0x4E84000;

		constexpr size_t PropertyStride = 0x20;
		constexpr size_t EnumStride = 0xA;
		constexpr size_t EnumValueStride = 0x8;
		constexpr uint32_t MaxProperties = 2048;
		constexpr uint32_t MaxEnumValues = 4096;

		std::once_flag InitOnce;
		volatile bool Initialized = false;

		std::unordered_map<uint32_t, ClassInfo> Classes;
		std::unordered_map<uint32_t, EnumInfo> Enums;
		std::unordered_map<uint32_t, std::string> Names;
		std::vector<OperatorInfo> Operators;
		std::unordered_map<uint32_t, size_t> OperatorIndex;

		struct LearnedPort
		{
			uint32_t Operator;
			uint32_t Port;

			bool operator==(const LearnedPort& other) const { return Operator == other.Operator && Port == other.Port; }
		};

		struct LearnedPortHash
		{
			size_t operator()(const LearnedPort& key) const { return (size_t)key.Operator * 31 + key.Port; }
		};

		// The runtime records into these from the game thread, the catalog applies them on the render thread
		std::mutex LearnedLock;
		std::unordered_map<LearnedPort, PortDirection, LearnedPortHash> LearnedPorts;
		std::unordered_map<uint32_t, uint32_t> LearnedData;
		// Operator class + property
		std::unordered_map<LearnedPort, ArgumentDirection, LearnedPortHash> LearnedArguments;
		// Data class + property
		std::unordered_map<LearnedPort, DominoTypeInfo, LearnedPortHash> LearnedDynamics;
		bool LearnedDirty = false;
		// Recorded but not applied to Operators yet
		bool LearnedPending = false;

		const std::string EmptyName;

		uint32_t ReadU32(uintptr_t address)
		{
			return *reinterpret_cast<const uint32_t*>(address);
		}

		uint16_t ReadU16(uintptr_t address)
		{
			return *reinterpret_cast<const uint16_t*>(address);
		}

		// Whether size bytes at address are inside the exe image
		bool InImage(uintptr_t address, size_t size)
		{
			return address >= ImageStart && address < ImageEnd && size <= ImageEnd - address;
		}

		// Whether the descriptor's property and enum arrays can be read
		bool IsValidDescriptor(const ClassDescriptor* descriptor)
		{
			uintptr_t properties = reinterpret_cast<uintptr_t>(descriptor->m_Properties);
			uint32_t propertyCount = descriptor->m_NbProperties;

			if (propertyCount > MaxProperties || (propertyCount && !InImage(properties, propertyCount * PropertyStride)))
			{
				return false;
			}

			if (descriptor->m_ClassSize < 0 || descriptor->m_ClassSize > 0x1000000)
			{
				return false;
			}

			uintptr_t enums = reinterpret_cast<uintptr_t>(descriptor->m_Enums);
			uint32_t enumCount = descriptor->m_NbEnums;

			if (enumCount && !InImage(enums, enumCount * EnumStride))
			{
				return false;
			}

			for (uint32_t i = 0; i < enumCount; i++)
			{
				uintptr_t values = ReadU32(enums + i * EnumStride);
				uint32_t count = ReadU16(enums + i * EnumStride + 8);

				if (count > MaxEnumValues || (count && !InImage(values, count * EnumValueStride)))
				{
					return false;
				}
			}

			return true;
		}

		// Length of the null terminated string at address, 0 if it isn't a plausible class name
		size_t ClassNameLength(uintptr_t address)
		{
			if (address < NameStart || address >= NameEnd)
			{
				return 0;
			}

			size_t length = 0;

			while (address + length < NameEnd && length < 128)
			{
				char c = *reinterpret_cast<const char*>(address + length);

				if (c == '\0')
				{
					return length;
				}

				if (c < 0x20 || c > 0x7E)
				{
					return 0;
				}

				length++;
			}

			return 0;
		}

		void ScanDescriptors()
		{
			for (uintptr_t address = DescriptorScanStart; address + sizeof(ClassDescriptor) < DescriptorScanEnd; address += 4)
			{
				uintptr_t namePointer = ReadU32(address + 0xC);
				size_t length = ClassNameLength(namePointer);

				if (!length)
				{
					continue;
				}

				const char* name = reinterpret_cast<const char*>(namePointer);
				uint32_t id = ReadU32(address + 0x14);

				ClassDescriptor* descriptor = reinterpret_cast<ClassDescriptor*>(address);

				if (Crc32(name, length) != id || Classes.count(id) || !IsValidDescriptor(descriptor))
				{
					continue;
				}

				ClassInfo& info = Classes[id];
				info.Descriptor = descriptor;
				info.Name.assign(name, length);
				info.ID = id;
				info.ParentID = descriptor->m_ParentID;
				info.Parent = nullptr;
				info.Size = (uint32_t)descriptor->m_ClassSize;

				uintptr_t properties = reinterpret_cast<uintptr_t>(descriptor->m_Properties);

				for (int i = 0; properties && i < descriptor->m_NbProperties; i++)
				{
					uintptr_t property = properties + i * PropertyStride;
					uint64_t typeData = *reinterpret_cast<const uint64_t*>(property + 8);

					PropertyInfo propertyInfo = {};
					propertyInfo.Flags = ReadU32(property);
					propertyInfo.ID = ReadU32(property + 4);
					propertyInfo.TypeID = (uint32_t)(typeData & 0xFFFFFFFF);
					propertyInfo.Type = (int)((typeData >> 48) & 0x3F);
					propertyInfo.Offset = (ReadU32(property + 0x10) >> 18) & 0x3FFF;
					info.Properties.push_back(propertyInfo);
				}

				uintptr_t enums = reinterpret_cast<uintptr_t>(descriptor->m_Enums);

				for (int i = 0; enums && i < descriptor->m_NbEnums; i++)
				{
					uintptr_t enumDescriptor = enums + i * EnumStride;
					uintptr_t values = ReadU32(enumDescriptor);
					uint32_t enumID = ReadU32(enumDescriptor + 4);
					uint32_t count = ReadU16(enumDescriptor + 8);

					if (Enums.count(enumID))
					{
						continue;
					}

					EnumInfo& enumInfo = Enums[enumID];
					enumInfo.ID = enumID;

					for (uint32_t value = 0; values && value < count; value++)
					{
						EnumValue entry;
						entry.Value = (int32_t)ReadU32(values + value * EnumValueStride);
						// Name filled in once the hash list is loaded
						entry.Name = std::to_string(ReadU32(values + value * EnumValueStride + 4));
						enumInfo.Values.push_back(entry);
					}
				}
			}

			for (auto& [id, info] : Classes)
			{
				if (auto parent = Classes.find(info.ParentID); parent != Classes.end() && parent->first != id)
				{
					info.Parent = &parent->second;
				}

				for (PropertyInfo& property : info.Properties)
				{
					property.Owner = &info;
				}
			}
		}

		// A descriptor that passes the checks but still can't be read stops the scan instead of crashing the game, the
		// classes found until then are kept
		bool TryScanDescriptors()
		{
			__try
			{
				ScanDescriptors();

				return true;
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
				return false;
			}
		}

		// HLST, see tools\MakeHashList.py
		#pragma pack(push, 1)
		struct HashListHeader
		{
			uint32_t Magic;
			int32_t Version;
			uint8_t CompressionAlgorithm;
			uint8_t Reserved[3];
			int32_t UncompressedSize;
			int32_t CompressedSize;
		};
		#pragma pack(pop)

		constexpr uint32_t HashListMagic = 0x54534C48;
		constexpr uint8_t HashListZlib = 2;

		// Loads the names of the given hashes from the Inspector's hash list
		void LoadNames(const std::unordered_set<uint32_t>& wanted)
		{
			std::filesystem::path path = cp::GetDirectory() / "data" / "Inspector" / "Hashes.hl";
			std::ifstream file(path, std::ios::binary);

			if (!file)
			{
				cp::LogWarning("%s not found, ports and properties are shown as hashes", path.string().c_str());

				return;
			}

			HashListHeader header = {};
			file.read(reinterpret_cast<char*>(&header), sizeof(header));

			if (!file || header.Magic != HashListMagic || header.Version != 1 || header.CompressionAlgorithm != HashListZlib ||
				header.CompressedSize <= 0 || header.UncompressedSize <= 0)
			{
				cp::LogError("%s is not a zlib HLST version 1 file", path.string().c_str());

				return;
			}

			std::vector<uint8_t> compressed(header.CompressedSize);
			std::string text(header.UncompressedSize, '\0');
			file.read(reinterpret_cast<char*>(compressed.data()), compressed.size());

			uLongf textSize = (uLongf)text.size();

			if (!file || uncompress(reinterpret_cast<Bytef*>(text.data()), &textSize, compressed.data(), (uLong)compressed.size()) != Z_OK || textSize != text.size())
			{
				cp::LogError("%s is truncated or corrupt", path.string().c_str());

				return;
			}

			size_t start = 0;

			while (start < text.size())
			{
				size_t end = text.find('\n', start);

				if (end == std::string::npos)
				{
					end = text.size();
				}

				size_t length = end - start;

				if (length && text[start + length - 1] == '\r')
				{
					length--;
				}

				if (length)
				{
					uint32_t hash = Crc32(text.data() + start, length);

					if (wanted.count(hash))
					{
						Names.try_emplace(hash, text, start, length);
					}
				}

				start = end + 1;
			}
		}

		void ResolveNames()
		{
			std::unordered_set<uint32_t> wanted;

			for (auto& [id, info] : Classes)
			{
				for (const PropertyInfo& property : info.Properties)
				{
					wanted.insert(property.ID);
				}
			}

			for (auto& [id, info] : Enums)
			{
				wanted.insert(id);

				for (EnumValue& value : info.Values)
				{
					wanted.insert((uint32_t)std::stoul(value.Name));
				}
			}

			LoadNames(wanted);

			for (auto& [id, info] : Classes)
			{
				for (PropertyInfo& property : info.Properties)
				{
					property.Name = GetNameOrHash(property.ID);
				}
			}

			for (auto& [id, info] : Enums)
			{
				info.Name = GetNameOrHash(id);

				for (EnumValue& value : info.Values)
				{
					std::string name = GetNameOrHash((uint32_t)std::stoul(value.Name));
					// Enum value names are usually "Enum::Value" or prefixed, keep them as they are
					value.Name = name;
				}
			}
		}

		bool StartsWith(const std::string& text, const char* prefix)
		{
			return text.compare(0, strlen(prefix), prefix) == 0;
		}

		// Ports the game's operators trigger rather than react to, for the ports KnownDirections.h doesn't have (mostly
		// outputs a data class callback triggers later). Everything else that isn't recognized is an input, operators
		// mostly have more inputs (In, Start, Stop, Pause, Resume, ...) than outputs.
		PortDirection GuessDirection(const std::string& name)
		{
			static const char* const OutputNames[] = {
				"Out", "Finished", "Stopped", "Reverted", "Done", "Completed", "Complete", "Failed", "Failure", "Success",
				"Succeeded", "True", "False", "Exit", "Exited", "Loop", "Next", "Triggered", "Changed", "Started",
				"Paused", "Resumed", "Timeout", "TimedOut", "Interrupted", "Aborted", "Cancelled", "Canceled", "Ended",
				"Spawned", "Unspawned", "Killed", "Dead", "Loaded", "Unloaded", "Reached", "Entered", "Left", "Valid",
				"Invalid", "Found", "NotFound", "Equal", "NotEqual", "Greater", "Lesser", "Error", "OnEnter", "OnExit",
				"Broken", "Shutdown", "StoppedPort", "Cancel",
			};

			for (const char* output : OutputNames)
			{
				if (name == output)
				{
					return PortDirection::Out;
				}
			}

			// Choice_0, Choice_FreeShip, ... of the menu operators
			if (StartsWith(name, "Out") || StartsWith(name, "On") || StartsWith(name, "Choice"))
			{
				return PortDirection::Out;
			}

			if (name.size() > 2 && name.compare(name.size() - 2, 2, "ed") == 0)
			{
				return PortDirection::Out;
			}

			return PortDirection::In;
		}

		const ClassInfo* FindDataClassByName(const ClassInfo* info)
		{
			for (const ClassInfo* current = info; current && current->ID != DominoOperatorID; current = current->Parent)
			{
				if (const ClassInfo* data = FindClass((current->Name + "Data").c_str()))
				{
					if (data->IsA(DominoOperatorDataID))
					{
						return data;
					}
				}
			}

			return FindClass(DominoOperatorDataID);
		}

		void ApplyLearned(OperatorInfo& op)
		{
			std::lock_guard lock(LearnedLock);

			for (PortInfo& port : op.Ports)
			{
				if (auto learned = LearnedPorts.find({ op.Class->ID, port.ID }); learned != LearnedPorts.end())
				{
					port.Direction = learned->second;
					port.Source = PortSource::Learned;
				}
			}

			if (auto learned = LearnedData.find(op.Class->ID); learned != LearnedData.end())
			{
				if (const ClassInfo* data = FindClass(learned->second))
				{
					op.DataClass = data;
					op.DataClassLearned = true;
				}
			}
		}

		// (operator class id, id) of a KnownDirections.h table, the operator in the high half
		uint64_t KnownKey(uint32_t operatorClassID, uint32_t id)
		{
			return ((uint64_t)operatorClassID << 32) | id;
		}

		void BuildOperators()
		{
			std::unordered_map<uint64_t, PortDirection> knownPorts;

			for (const Known::Direction& known : Known::Ports)
			{
				knownPorts[KnownKey(known.Operator, known.ID)] = (PortDirection)known.Value;
			}

			for (auto& [id, info] : Classes)
			{
				if (id == DominoOperatorID || !info.IsA(DominoOperatorID))
				{
					continue;
				}

				OperatorInfo op = {};
				op.Class = &info;
				op.Label = info.Name;

				if (op.Label.size() > 8 && op.Label.compare(op.Label.size() - 8, 8, "Operator") == 0)
				{
					op.Label.resize(op.Label.size() - 8);
				}

				std::vector<const PropertyInfo*> properties;
				CollectProperties(&info, DominoOperatorID, properties);

				for (const PropertyInfo* property : properties)
				{
					if (property->Type == Type_Object && property->TypeID == DominoPortID)
					{
						PortInfo port = {};
						port.ID = property->ID;
						port.Name = property->Name;
						port.Offset = property->Offset;
						if (auto known = knownPorts.find(KnownKey(id, property->ID)); known != knownPorts.end())
						{
							port.Direction = known->second;
							port.Source = PortSource::Code;
						}
						else
						{
							port.Direction = GuessDirection(property->Name);
							port.Source = PortSource::Name;
						}
						op.Ports.push_back(port);
					}
				}

				op.DataClass = FindDataClassByName(&info);
				Operators.push_back(op);
			}

			std::sort(Operators.begin(), Operators.end(), [](const OperatorInfo& a, const OperatorInfo& b) { return a.Label < b.Label; });

			for (size_t i = 0; i < Operators.size(); i++)
			{
				OperatorIndex[Operators[i].Class->ID] = i;
			}
		}

		std::filesystem::path GetLearnedPath()
		{
			return cp::GetDirectory() / "cache" / "Domino" / "Learned.txt";
		}

		void LoadLearned()
		{
			std::ifstream file(GetLearnedPath());
			std::string kind;

			std::lock_guard lock(LearnedLock);

			while (file >> kind)
			{
				if (kind == "Port")
				{
					uint32_t op = 0, port = 0;
					std::string direction;
					file >> std::hex >> op >> port >> std::dec >> direction;
					LearnedPorts[{ op, port }] = direction == "Out" ? PortDirection::Out : PortDirection::In;
				}
				else if (kind == "Data")
				{
					uint32_t op = 0, data = 0;
					file >> std::hex >> op >> data >> std::dec;
					LearnedData[op] = data;
				}
				else if (kind == "Arg")
				{
					uint32_t op = 0, property = 0, direction = 0;
					file >> std::hex >> op >> property >> std::dec >> direction;
					LearnedArguments[{ op, property }] = (ArgumentDirection)(direction & 3);
				}
				else if (kind == "Dyn")
				{
					uint32_t data = 0, property = 0, associated = 0, arraySize = 0, base = 0, second = 0;
					file >> std::hex >> data >> property >> associated >> std::dec >> arraySize >> base >> second;
					DominoTypeInfo type;
					type.AssociatedClass = associated;
					type.StaticArraySize = (uint16_t)arraySize;
					type.BaseType = (uint8_t)base;
					type.SecondType = (uint8_t)second;
					LearnedDynamics[{ data, property }] = type;
				}
				else
				{
					std::string rest;
					std::getline(file, rest);
				}
			}
		}
	}

	bool ClassInfo::IsA(uint32_t classID) const
	{
		for (const ClassInfo* current = this; current; current = current->Parent)
		{
			if (current->ID == classID)
			{
				return true;
			}
		}

		return false;
	}

	const PortInfo* OperatorInfo::FindPort(uint32_t id) const
	{
		for (const PortInfo& port : Ports)
		{
			if (port.ID == id)
			{
				return &port;
			}
		}

		return nullptr;
	}

	uint32_t Crc32(const char* text, size_t length)
	{
		return (uint32_t)crc32(0, reinterpret_cast<const Bytef*>(text), (uInt)length);
	}

	uint32_t Crc32(const char* text)
	{
		return Crc32(text, strlen(text));
	}

	void Initialize()
	{
		std::call_once(InitOnce, []()
		{
			LARGE_INTEGER start, end, frequency;
			QueryPerformanceCounter(&start);

			if (!TryScanDescriptors())
			{
				cp::LogError("Reading the class descriptors failed, the catalog is incomplete");
			}

			ResolveNames();
			LoadLearned();
			BuildOperators();

			for (OperatorInfo& op : Operators)
			{
				ApplyLearned(op);
			}

			QueryPerformanceCounter(&end);
			QueryPerformanceFrequency(&frequency);
			cp::Log("Catalog: %u classes, %u enums, %u operators, %u names (%.0f ms)", (unsigned)Classes.size(), (unsigned)Enums.size(),
				(unsigned)Operators.size(), (unsigned)Names.size(), (end.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart);

			Initialized = true;
		});
	}

	bool IsInitialized()
	{
		return Initialized;
	}

	const ClassInfo* FindClass(uint32_t id)
	{
		auto found = Classes.find(id);

		return found != Classes.end() ? &found->second : nullptr;
	}

	const ClassInfo* FindClass(const char* name)
	{
		return FindClass(Crc32(name));
	}

	const EnumInfo* FindEnum(uint32_t id)
	{
		auto found = Enums.find(id);

		return found != Enums.end() ? &found->second : nullptr;
	}

	const std::vector<OperatorInfo>& GetOperators()
	{
		return Operators;
	}

	const OperatorInfo* FindOperator(uint32_t classID)
	{
		auto found = OperatorIndex.find(classID);

		return found != OperatorIndex.end() ? &Operators[found->second] : nullptr;
	}

	const std::string& GetName(uint32_t hash)
	{
		auto found = Names.find(hash);

		return found != Names.end() ? found->second : EmptyName;
	}

	std::string GetNameOrHash(uint32_t hash)
	{
		const std::string& name = GetName(hash);

		if (!name.empty())
		{
			return name;
		}

		char buffer[16];
		sprintf_s(buffer, "#%08X", hash);

		return buffer;
	}

	void CollectProperties(const ClassInfo* info, uint32_t stopAtClassID, std::vector<const PropertyInfo*>& out)
	{
		if (!info || (stopAtClassID && info->ID == stopAtClassID))
		{
			return;
		}

		CollectProperties(info->Parent, stopAtClassID, out);

		for (const PropertyInfo& property : info->Properties)
		{
			out.push_back(&property);
		}
	}

	void LearnPortDirection(uint32_t operatorClassID, uint32_t portID, PortDirection direction)
	{
		std::lock_guard lock(LearnedLock);
		auto [entry, inserted] = LearnedPorts.try_emplace({ operatorClassID, portID }, direction);

		if (inserted || entry->second != direction)
		{
			entry->second = direction;
			LearnedDirty = LearnedPending = true;
		}
	}

	void LearnDataClass(uint32_t operatorClassID, uint32_t dataClassID)
	{
		std::lock_guard lock(LearnedLock);
		auto [entry, inserted] = LearnedData.try_emplace(operatorClassID, dataClassID);

		if (inserted || entry->second != dataClassID)
		{
			entry->second = dataClassID;
			LearnedDirty = LearnedPending = true;
		}
	}

	void LearnArgument(uint32_t operatorClassID, uint32_t propertyID, ArgumentDirection direction)
	{
		std::lock_guard lock(LearnedLock);
		auto [entry, inserted] = LearnedArguments.try_emplace({ operatorClassID, propertyID }, direction);
		// Scripts use the same property both ways, keep both
		ArgumentDirection combined = (ArgumentDirection)((uint8_t)entry->second | (uint8_t)direction);

		if (inserted || combined != entry->second)
		{
			entry->second = combined;
			LearnedDirty = true;
		}
	}

	void LearnDynamicType(uint32_t dataClassID, uint32_t propertyID, const DominoTypeInfo& type)
	{
		std::lock_guard lock(LearnedLock);

		if (LearnedDynamics.try_emplace({ dataClassID, propertyID }, type).second)
		{
			LearnedDirty = true;
		}
	}

	ArgumentDirection GetLearnedArgument(uint32_t operatorClassID, uint32_t propertyID)
	{
		std::lock_guard lock(LearnedLock);
		auto found = LearnedArguments.find({ operatorClassID, propertyID });

		return found != LearnedArguments.end() ? found->second : ArgumentDirection::None;
	}

	ArgumentDirection GetKnownArgument(uint32_t operatorClassID, uint32_t propertyID)
	{
		for (const Known::Direction& known : Known::Arguments)
		{
			if (known.Operator == operatorClassID && known.ID == propertyID)
			{
				return (ArgumentDirection)known.Value;
			}
		}

		return ArgumentDirection::None;
	}

	bool GetLearnedDynamicType(uint32_t dataClassID, uint32_t propertyID, DominoTypeInfo& type)
	{
		std::lock_guard lock(LearnedLock);
		auto found = LearnedDynamics.find({ dataClassID, propertyID });

		if (found == LearnedDynamics.end())
		{
			return false;
		}

		type = found->second;

		return true;
	}

	void ApplyLearnedChanges()
	{
		if (!Initialized)
		{
			return;
		}

		{
			std::lock_guard lock(LearnedLock);

			if (!LearnedPending)
			{
				return;
			}

			LearnedPending = false;
		}

		for (OperatorInfo& op : Operators)
		{
			ApplyLearned(op);
		}
	}

	void SaveLearned()
	{
		std::lock_guard lock(LearnedLock);

		if (!LearnedDirty)
		{
			return;
		}

		std::error_code error;
		std::filesystem::create_directories(GetLearnedPath().parent_path(), error);
		std::ofstream file(GetLearnedPath(), std::ios::trunc);

		if (!file)
		{
			return;
		}

		file << "# Learned from the scripts the game loaded: operator port directions, operator data classes, argument directions\n";
		file << "# (Arg: operator, property, 1 in 2 out 3 both) and DominoDynamic types (Dyn: data class, property, class, array, base, second)\n";

		for (auto& [key, direction] : LearnedPorts)
		{
			char line[64];
			sprintf_s(line, "Port %08X %08X %s\n", key.Operator, key.Port, direction == PortDirection::Out ? "Out" : "In");
			file << line;
		}

		for (auto& [op, data] : LearnedData)
		{
			char line[64];
			sprintf_s(line, "Data %08X %08X\n", op, data);
			file << line;
		}

		for (auto& [key, direction] : LearnedArguments)
		{
			char line[64];
			sprintf_s(line, "Arg %08X %08X %u\n", key.Operator, key.Port, (unsigned)direction);
			file << line;
		}

		for (auto& [key, type] : LearnedDynamics)
		{
			char line[96];
			sprintf_s(line, "Dyn %08X %08X %08X %u %u %u\n", key.Operator, key.Port, type.AssociatedClass, type.StaticArraySize, type.BaseType, type.SecondType);
			file << line;
		}

		LearnedDirty = false;
	}

	size_t GetLearnedCount()
	{
		std::lock_guard lock(LearnedLock);

		return LearnedPorts.size();
	}
}
