#pragma once

// Domino class catalog: every reflected class of the exe, the Domino operators among them, their ports and the
// properties the editor can set. See Catalog.cpp.

#include <AC4/CoreTypes.h>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace Catalog
{
	// TypeData::m_Type values used by the editor
	enum PropertyType : int
	{
		Type_Bool = 0,
		Type_S8 = 1,
		Type_S8b = 2,
		Type_U8 = 3,
		Type_S16 = 4,
		Type_U16 = 5,
		Type_S32 = 6,
		Type_U32 = 7,
		Type_S64 = 8,
		Type_U64 = 9,
		Type_Float = 10,
		Type_Vector2 = 11,
		Type_Vector3 = 12,
		Type_Vector4 = 13,
		Type_Quaternion = 14,
		Type_U64b = 17,
		Type_Handle = 18,
		Type_Object = 19,
		Type_Enum = 25,
		Type_String = 26,
		Type_Reference = 28,
		Type_SmallArray = 29,
	};

	// PropertyDescriptor::PropertyFlags bits
	constexpr uint32_t PropertyPersistent = 0x1;
	constexpr uint32_t PropertyVirtual = 0x10;
	constexpr uint32_t PropertyReadOnly = 0x80;

	struct ClassInfo;

	struct PropertyInfo
	{
		uint32_t ID;
		std::string Name;
		int Type;
		// Class (Type_Object, Type_Handle, ...) or enum hash (Type_Enum)
		uint32_t TypeID;
		// Offset in the object the property is declared in (embedded objects have their own offsets)
		uint32_t Offset;
		uint32_t Flags;
		// Declaring class
		const ClassInfo* Owner;
	};

	struct ClassInfo
	{
		ClassDescriptor* Descriptor;
		std::string Name;
		uint32_t ID;
		uint32_t ParentID;
		const ClassInfo* Parent;
		uint32_t Size;
		// Own properties only, in descriptor order
		std::vector<PropertyInfo> Properties;

		bool IsA(uint32_t classID) const;
	};

	struct EnumValue
	{
		int32_t Value;
		std::string Name;
	};

	struct EnumInfo
	{
		uint32_t ID;
		std::string Name;
		std::vector<EnumValue> Values;
	};

	enum class PortDirection : uint8_t
	{
		In = 1,
		Out = 2,
	};

	enum class PortSource : uint8_t
	{
		// Guessed from the port's name
		Name,
		// From the operator's code (KnownDirections.h)
		Code,
		// Seen in a script the game loaded
		Learned,
	};

	struct PortInfo
	{
		uint32_t ID;
		std::string Name;
		// Offset of the embedded DominoPort in the operator
		uint32_t Offset;
		PortDirection Direction;
		PortSource Source;
	};

	struct OperatorInfo
	{
		const ClassInfo* Class;
		// Display name, the class name without "Operator"
		std::string Label;
		// DominoOperatorData class the operator's ConstantData and per context data are created from
		const ClassInfo* DataClass;
		bool DataClassLearned;
		std::vector<PortInfo> Ports;

		const PortInfo* FindPort(uint32_t id) const;
	};

	// DominoOperatorArgument::Direction, a bit mask: 1 = the operator reads it (pulled from the connected providers),
	// 2 = the operator writes it (pushed to them)
	enum class ArgumentDirection : uint8_t
	{
		None = 0,
		In = 1,
		Out = 2,
		InOut = 3,
	};

	// scimitar::DominoType: the type of a DominoDynamic value. Base is a property type (PropertyType), 63 = none.
	struct DominoTypeInfo
	{
		uint32_t AssociatedClass = 0;
		uint16_t StaticArraySize = 0;
		uint8_t BaseType = 63;
		uint8_t SecondType = 63;

		bool IsSet() const { return BaseType != 63; }
		bool operator==(const DominoTypeInfo& other) const = default;
	};

	static_assert(sizeof(DominoTypeInfo) == 8);

	constexpr uint8_t NoBaseType = 63;

	// Class ids of the Domino classes the module builds
	constexpr uint32_t DominoScriptObjectID = 0x23C0342E;
	constexpr uint32_t DominoScriptContentID = 0x8B24FEAA;
	constexpr uint32_t DominoScriptDefinitionID = 0xE802B9DA;
	constexpr uint32_t DominoScriptInstanceID = 0xDB4C01AA;
	constexpr uint32_t DominoOperatorID = 0x3A4FAB15;
	constexpr uint32_t DominoOperatorDataID = 0x0EC6C309;
	constexpr uint32_t DominoPortID = 0x49BA9EDD;
	constexpr uint32_t DominoDynamicPtrID = 0x038271F1;
	constexpr uint32_t DominoDynamicID = 0x1A24BE34;
	constexpr uint32_t DominoOperatorArgumentID = 0x900FF919;
	constexpr uint32_t DominoVariableID = 0x21A48B19;
	constexpr uint32_t DominoVariableDefinitionID = 0x5F1BC3E6;
	constexpr uint32_t DominoScriptArgumentID = 0x946D8B7E;
	constexpr uint32_t DominoPortConnectionID = 0x58B71726;
	constexpr uint32_t DominoArgumentConnectionID = 0xDCB6CC1F;
	constexpr uint32_t DominoScopedOperatorArgumentID = 0xF36D978E;
	constexpr uint32_t DominoScopedOperatorArgumentsDataID = 0x050AD3A0;
	constexpr uint32_t DominoDataProviderDataID = 0x295E9B7D;
	constexpr uint32_t DominoScriptInstanceParameterID = 0xEE14E8BE;
	constexpr uint32_t EntityID = 0x0984415E;

	// Scans the exe for class descriptors and loads the names from the Inspector's hash list. Safe to call again,
	// only the first call does anything. Call from the render thread (first panel draw), it takes a moment.
	void Initialize();
	bool IsInitialized();

	const ClassInfo* FindClass(uint32_t id);
	const ClassInfo* FindClass(const char* name);
	const EnumInfo* FindEnum(uint32_t id);
	// Sorted by label
	const std::vector<OperatorInfo>& GetOperators();
	const OperatorInfo* FindOperator(uint32_t classID);

	// Name of a hash from the hash list, empty if unknown
	const std::string& GetName(uint32_t hash);
	// Name, or #XXXXXXXX when unknown
	std::string GetNameOrHash(uint32_t hash);

	// Properties of a class and its parents (parents first), stopping before stopAtClassID (0 = all of them)
	void CollectProperties(const ClassInfo* info, uint32_t stopAtClassID, std::vector<const PropertyInfo*>& out);

	// Learned data from scripts the game loaded. Runtime.cpp records them from the game thread.
	void LearnPortDirection(uint32_t operatorClassID, uint32_t portID, PortDirection direction);
	void LearnDataClass(uint32_t operatorClassID, uint32_t dataClassID);
	// An operator argument on a data property, and the type of a DominoDynamic data property in an operator's
	// ConstantData
	void LearnArgument(uint32_t operatorClassID, uint32_t propertyID, ArgumentDirection direction);
	void LearnDynamicType(uint32_t dataClassID, uint32_t propertyID, const DominoTypeInfo& type);
	ArgumentDirection GetLearnedArgument(uint32_t operatorClassID, uint32_t propertyID);
	// Data properties the operator's code only produces (KnownDirections.h): Out, otherwise None
	ArgumentDirection GetKnownArgument(uint32_t operatorClassID, uint32_t propertyID);
	bool GetLearnedDynamicType(uint32_t dataClassID, uint32_t propertyID, DominoTypeInfo& type);
	// Applies what was learned since the last call to the operators, render thread only
	void ApplyLearnedChanges();
	// Persisted in cache\Domino\Learned.txt
	void SaveLearned();
	size_t GetLearnedCount();

	uint32_t Crc32(const char* text);
	uint32_t Crc32(const char* text, size_t length);
}
