#pragma once

// Helpers for building scimitar classes that modules register with the game's ClassManager through the core
// (CP_Api::AddClass), so FastLoad files can contain them. The core adds them right before
// Engine::Init::ClassManager::Validate in Engine::RegisterClasses.
//
// The game creates every loaded object by class hash and then calls the object's virtual FastLoad (vtable slot 2),
// which reads its own bytes from the FastLoadSerializer, StreamReader below does that for custom classes.

#include <CommunityPatches/Module.h>
#include "Global.h"
#include "FastLoadSerializer.h"

#include <cstdint>

namespace CustomClasses
{
	// scimitar::ManagedObject
	constexpr unsigned int ManagedObjectClassID = 0xBB96607D;
	constexpr uintptr_t ManagedObjectVTableAddr = 0x1E3F4BC;
	constexpr int ManagedObjectVTableSize = 14;
	// Scalar deleting destructor of ManagedObject (unregisters from the ObjectManager, deletes when flags & 1), thiscall
	constexpr uintptr_t ManagedObjectDestructorAddr = 0x408D10;

	// ClassFlags::cf_Separate - the object can be the root of its own file (BuildTable uses it as well)
	constexpr unsigned int SeparateClassFlag = 0x1;

	// Reads the stream of the serializer the game passes to FastLoad, refilling it through the game's
	// FastLoadSerializer::ReadFromStream exactly like the game's own FastLoad functions do
	class StreamReader
	{
	public:
		explicit StreamReader(FastLoadSerializer* serializer);

		uint8_t ReadU8();
		uint32_t ReadU32();
		uint64_t ReadU64();
		float ReadFloat();
		void ReadBytes(void* destination, uint32_t size);
		void Skip(uint32_t size);

		// scimitar String: i32 length + length bytes + a null terminator when the length is not 0.
		// Copies at most capacity - 1 characters, the rest is consumed and dropped.
		uint32_t ReadString(char* destination, uint32_t capacity);

	private:
		void EnsureAvailable(uint32_t size);

		FastLoadSerializer* Serializer;
	};

	// Queues a descriptor for registration through the core (CP_Api::AddClass). Call from ModuleLoad, the descriptor
	// has to stay alive for the rest of the process. False if it can't be registered anymore.
	inline bool AddClass(ClassDescriptor* descriptor)
	{
		return cp::AddClass(descriptor);
	}

	// Class IDs are the zlib CRC32 of the class name. Computed locally because the classes are built before the game
	// has initialised anything.
	unsigned int ComputeClassID(const char* className);

	// Copies a game vtable so a custom class can override individual slots and inherit the rest (never freed)
	uintptr_t* CreateVTable(uintptr_t baseVTable, int entryCount);

	// Fills a descriptor with the game's generic Destruct/ReleaseResources forwarders (vtable[0](this, 0) / vtable[7](this))
	void InitClassDescriptor(ClassDescriptor* descriptor, const char* className, unsigned int parentID, int classSize, unsigned int classFlags, uint8_t alignment, inplaceConstructorMemberPtr inplaceConstructor);

	// Same for a class deriving from ManagedObject that can be the root of its own file
	void InitManagedObjectDescriptor(ClassDescriptor* descriptor, const char* className, int classSize, inplaceConstructorMemberPtr inplaceConstructor);
}
