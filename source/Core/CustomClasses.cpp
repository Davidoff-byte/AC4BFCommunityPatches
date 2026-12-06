#include "CustomClasses.h"
#include "Log.h"
#include "Patch.h"
#include <AC4/CoreTypes.h>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

// Registers modules' own scimitar classes with the game's ClassManager so FastLoad files can contain them.
//
// The game creates every loaded object by class hash (ClassManager::GetClass, a Judy map filled by
// ClassManager::AddClass) and then calls the object's virtual FastLoad, which reads its own bytes from the
// FastLoadSerializer. Queued classes are added right before Engine::Init::ClassManager::Validate in
// Engine::RegisterClasses, which resolves parent descriptors and builds the inheritance ranges IsA relies on.
// Modules queue them from ModuleLoad, which runs at the game's CRT entry point, before WinMain gets there.
//
// The SDK's AC4/CustomClasses.h has the helpers for building a class (vtable copy, descriptor setup, FastLoad reader).
namespace CustomClasses
{
	namespace
	{
		// Engine::RegisterClasses - "mov ecx, ms_ClassManager; call Engine::Init::ClassManager::Validate"
		constexpr uintptr_t ClassValidateAddr = 0x467BF1;
		constexpr size_t ClassValidateSize = 0xB;
		uintptr_t ClassValidateJumpBack = ClassValidateAddr + ClassValidateSize;
		uintptr_t ClassValidateFunc = 0xA3DA00;

		// scimitar::ClassManager::ms_ClassManager
		constexpr uintptr_t ClassManagerInstanceAddr = 0x4DD9920;
		// scimitar::ClassManager::AddClass, thiscall(ClassManager*, ClassDescriptor*)
		constexpr uintptr_t AddClassFunc = 0xA3F4C0;
		// scimitar::ClassManager::GetClass, thiscall(ClassManager*, class id)
		constexpr uintptr_t GetClassFunc = 0xA33F00;

		struct PendingClass
		{
			std::string Owner;
			ClassDescriptor* Descriptor;
		};

		std::mutex Mutex;
		std::vector<PendingClass> Pending;
		bool Installed = false;
		std::atomic<bool> Registered = false;

		void __stdcall RegisterPendingClasses()
		{
			std::lock_guard lock(Mutex);
			Registered = true;

			uintptr_t classManager = *reinterpret_cast<uintptr_t*>(ClassManagerInstanceAddr);

			if (!classManager)
			{
				Log::Write("Core", CP_LOG_ERROR, "ClassManager is not created, %u custom classes were not registered", (unsigned)Pending.size());

				return;
			}

			auto getClass = reinterpret_cast<ClassDescriptor*(__thiscall*)(uintptr_t, unsigned int)>(GetClassFunc);
			auto addClass = reinterpret_cast<ClassDescriptor*(__thiscall*)(uintptr_t, ClassDescriptor*)>(AddClassFunc);

			for (const PendingClass& pending : Pending)
			{
				ClassDescriptor* descriptor = pending.Descriptor;

				// Also catches two modules registering the same class, the second one finds the first
				if (getClass(classManager, descriptor->m_ClassID))
				{
					Log::Write(pending.Owner.c_str(), CP_LOG_WARNING, "Class %s (%08X) collides with an existing class, skipped", descriptor->m_ClassName, descriptor->m_ClassID);

					continue;
				}

				addClass(classManager, descriptor);

				Log::Write(pending.Owner.c_str(), CP_LOG_INFO, "Registered class %s (%08X, parent %08X, size %u, index %d)", descriptor->m_ClassName, descriptor->m_ClassID, descriptor->m_ParentID, descriptor->m_ClassSize, descriptor->m_ClassIndex);
			}

			Pending.clear();
		}

		void __declspec(naked) ClassValidate()
		{
			__asm
			{
				pushad
				call RegisterPendingClasses
				popad
				mov ecx, dword ptr ds:[0x04DD9920]
				call ClassValidateFunc
				jmp ClassValidateJumpBack
			}
		}
	}

	void Install()
	{
		const uint8_t expected[] = { 0x8B, 0x0D, 0x20, 0x99, 0xDD, 0x04, 0xE8, 0x04, 0x5E, 0x5D, 0x00 };
		uint8_t bytes[ClassValidateSize];
		bytes[0] = 0xE9;
		*reinterpret_cast<int32_t*>(bytes + 1) = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&ClassValidate) - (ClassValidateAddr + 5));
		memset(bytes + 5, 0x90, sizeof(bytes) - 5);

		Installed = Patch::Bytes("Core", ClassValidateAddr, expected, bytes, sizeof(bytes));

		if (!Installed)
		{
			Log::Write("Core", CP_LOG_ERROR, "Engine::RegisterClasses patch failed, modules can't register custom classes");
		}
	}

	bool Add(const char* owner, void* descriptor)
	{
		std::lock_guard lock(Mutex);

		if (!Installed || Registered || !descriptor)
		{
			Log::Write(owner, CP_LOG_ERROR, "Class %s can't be registered, %s", descriptor ? static_cast<ClassDescriptor*>(descriptor)->m_ClassName : "(null)",
				!Installed ? "the core's class registration hook isn't installed" : Registered ? "the game already registered its classes" : "no descriptor");

			return false;
		}

		Pending.push_back({ owner, static_cast<ClassDescriptor*>(descriptor) });

		return true;
	}
}
