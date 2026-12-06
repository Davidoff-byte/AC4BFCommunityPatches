#pragma once

#include <Windows.h>
#include <cstdint>
#include <chrono>
#include <thread>
#include <iostream>

// The exe has no ASLR, it is always loaded at its preferred base
inline constexpr uintptr_t GameModuleBase = 0x400000;

namespace Hook
{
	template <typename Ret, typename C, typename... Args>
	Ret CallClassMethod(unsigned long address, C _this, Args... args)
	{
		return (reinterpret_cast<Ret(__thiscall*)(C, Args...)>(address))(_this, args...);
	}

	template <typename Ret, typename... Args>
	Ret CallCdeclMethod(unsigned long address, Args... args)
	{
		return (reinterpret_cast<Ret(__cdecl*)(Args...)>(address))(args...);
	}

	template <typename Ret, typename... Args>
	Ret CallStdMethod(unsigned long address, Args... args)
	{
		return (reinterpret_cast<Ret(_stdcall*)(Args...)>(address))(args...);
	}

	template <typename Ret, typename... Args>
	Ret CallFastCallMethod(unsigned long address, Args... args)
	{
		return (reinterpret_cast<Ret(_fastcall*)(Args...)>(address))(args...);
	}
}
