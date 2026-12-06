#include "Patch.h"
#include "Log.h"
#include <Windows.h>
#include <mutex>
#include <string>
#include <vector>

namespace Patch
{
	namespace
	{
		struct PatchRange
		{
			uintptr_t Start;
			uintptr_t End;
			std::string Owner;
		};

		std::mutex Mutex;
		std::vector<PatchRange> Patches;

		std::string ToHex(const void* data, size_t size)
		{
			static const char digits[] = "0123456789ABCDEF";
			auto bytes = static_cast<const uint8_t*>(data);
			std::string result;

			for (size_t i = 0; i < size; i++)
			{
				if (i)
				{
					result += ' ';
				}

				result += digits[bytes[i] >> 4];
				result += digits[bytes[i] & 0xF];
			}

			return result;
		}

		bool IsReadable(uintptr_t address, size_t size)
		{
			MEMORY_BASIC_INFORMATION info;

			if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) || info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
			{
				return false;
			}

			return address + size <= reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
		}

		// Called with Mutex held. Logs and returns false if the range overlaps a patch that already exists.
		bool Reserve(const char* owner, uintptr_t address, size_t size)
		{
			for (const PatchRange& patch : Patches)
			{
				if (address < patch.End && patch.Start < address + size)
				{
					Log::Write(owner, CP_LOG_ERROR, "Patch at %08X (%u bytes) overlaps the patch at %08X-%08X from %s, skipped", address, (unsigned)size, patch.Start, patch.End, patch.Owner.c_str());

					return false;
				}
			}

			Patches.push_back({ address, address + size, owner });

			return true;
		}

		bool CheckExpected(const char* owner, uintptr_t address, const void* expected, size_t size)
		{
			if (!expected || memcmp(reinterpret_cast<void*>(address), expected, size) == 0)
			{
				return true;
			}

			Log::Write(owner, CP_LOG_ERROR, "Patch at %08X: expected %s, found %s, skipped", address, ToHex(expected, size).c_str(), ToHex(reinterpret_cast<void*>(address), size).c_str());

			return false;
		}

		void Write(uintptr_t address, const void* bytes, size_t size)
		{
			DWORD oldProtect;
			VirtualProtect(reinterpret_cast<void*>(address), size, PAGE_EXECUTE_READWRITE, &oldProtect);
			memcpy(reinterpret_cast<void*>(address), bytes, size);
			VirtualProtect(reinterpret_cast<void*>(address), size, oldProtect, &oldProtect);
			FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(address), size);
		}
	}

	bool Bytes(const char* owner, uintptr_t address, const void* expected, const void* bytes, size_t size)
	{
		std::lock_guard lock(Mutex);

		if (!size || !IsReadable(address, size))
		{
			Log::Write(owner, CP_LOG_ERROR, "Patch at %08X (%u bytes) is not in mapped memory, skipped", address, (unsigned)size);

			return false;
		}

		if (!CheckExpected(owner, address, expected, size) || !Reserve(owner, address, size))
		{
			return false;
		}

		Write(address, bytes, size);

		return true;
	}

	bool Call(const char* owner, uintptr_t address, const void* target, uintptr_t* originalTarget)
	{
		std::lock_guard lock(Mutex);

		if (!IsReadable(address, 5))
		{
			Log::Write(owner, CP_LOG_ERROR, "Call patch at %08X is not in mapped memory, skipped", address);

			return false;
		}

		auto code = reinterpret_cast<uint8_t*>(address);

		if (code[0] != 0xE8)
		{
			Log::Write(owner, CP_LOG_ERROR, "Call patch at %08X: expected a call, found %s, skipped", address, ToHex(code, 5).c_str());

			return false;
		}

		if (!Reserve(owner, address, 5))
		{
			return false;
		}

		if (originalTarget)
		{
			*originalTarget = address + 5 + *reinterpret_cast<int32_t*>(code + 1);
		}

		uint8_t bytes[5] = { 0xE8 };
		*reinterpret_cast<int32_t*>(bytes + 1) = static_cast<int32_t>(reinterpret_cast<uintptr_t>(target) - (address + 5));

		Write(address, bytes, sizeof(bytes));

		return true;
	}

	bool Jump(const char* owner, uintptr_t address, size_t size, const void* target, const void* expected)
	{
		std::lock_guard lock(Mutex);

		if (size < 5 || !IsReadable(address, size))
		{
			Log::Write(owner, CP_LOG_ERROR, "Jump patch at %08X (%u bytes) is invalid, skipped", address, (unsigned)size);

			return false;
		}

		if (!CheckExpected(owner, address, expected, size) || !Reserve(owner, address, size))
		{
			return false;
		}

		std::vector<uint8_t> bytes(size, 0x90);
		bytes[0] = 0xE9;
		*reinterpret_cast<int32_t*>(bytes.data() + 1) = static_cast<int32_t>(reinterpret_cast<uintptr_t>(target) - (address + 5));

		Write(address, bytes.data(), size);

		return true;
	}
}
