#pragma once

// Reading and writing property values as text, used by the editor (reading class defaults) and the runtime (writing
// the values a node sets into the objects it builds)

#include "Catalog.h"
#include <string>
#include <vector>

namespace Values
{
	// Whether the editor can show and set the property
	bool IsEditable(const Catalog::PropertyInfo& property);
	// Embedded object the editor lists the properties of
	bool IsEmbeddedObject(const Catalog::PropertyInfo& property);
	// scimitar::DominoDynamic, a value with its own type
	bool IsDynamic(const Catalog::PropertyInfo& property);

	// Properties of the operator (without its ports and the DominoOperator base) or of the data class (without the
	// DominoOperatorData base) the editor lists
	void GetOperatorProperties(const Catalog::ClassInfo* op, std::vector<const Catalog::PropertyInfo*>& out);
	void GetDataProperties(const Catalog::ClassInfo* data, std::vector<const Catalog::PropertyInfo*>& out);
	void GetEmbeddedProperties(const Catalog::ClassInfo* embedded, std::vector<const Catalog::PropertyInfo*>& out);

	// Finds the property a path points to, starting at an object of class root. offset receives the property's offset
	// from the start of that object. False if a step doesn't exist or isn't an embedded object.
	bool Resolve(const Catalog::ClassInfo* root, const std::vector<uint32_t>& path, const Catalog::PropertyInfo*& property, uint32_t& offset);

	// Text for the value at address. Handles: "none", or the object id. Dynamic values: see MakeDynamicText.
	std::string Read(const void* address, const Catalog::PropertyInfo& property);
	// Parses text into the value at address. Handles accept "none", "player" or an object id. Handles, strings and
	// dynamic values call into the game, game thread only.
	bool Write(void* address, const Catalog::PropertyInfo& property, const std::string& text, std::string& error);

	// Dynamic values as text: "<base type>[/<class id hex>]:<value>", e.g. "12:1 2 3" or "18/0984415E:player"
	std::string MakeDynamicText(const Catalog::DominoTypeInfo& type, const std::string& value);
	bool ParseDynamicText(const std::string& text, Catalog::DominoTypeInfo& type, std::string& value);
	// The type a dynamic value is stored as, from the DominoDynamic at address
	Catalog::DominoTypeInfo ReadDynamicType(const void* address);

	// The entity of a handle text ("player" or an object id), nullptr for "none" or one that isn't loaded. Game thread.
	void* ResolveEntity(const std::string& text);

	// A plain property standing in for a dynamic value of that type, for reading, writing and editing its value
	Catalog::PropertyInfo MakeValueProperty(const Catalog::DominoTypeInfo& type);

	// Types the editor offers for dynamic values and variables
	struct TypeOption
	{
		const char* Name;
		Catalog::DominoTypeInfo Type;
	};

	const std::vector<TypeOption>& GetTypeOptions();
	std::string GetTypeName(const Catalog::DominoTypeInfo& type);
	// A value of the type that parses, for a newly picked type
	std::string GetDefaultValue(const Catalog::DominoTypeInfo& type);
}
