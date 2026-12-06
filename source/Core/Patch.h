#pragma once

#include <cstddef>
#include <cstdint>

namespace Patch
{
	// owner is the module name used in the log and in overlap errors
	bool Bytes(const char* owner, uintptr_t address, const void* expected, const void* bytes, size_t size);

	bool Call(const char* owner, uintptr_t address, const void* target, uintptr_t* originalTarget);

	bool Jump(const char* owner, uintptr_t address, size_t size, const void* target, const void* expected);
}
