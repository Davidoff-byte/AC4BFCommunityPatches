#pragma once

// C interface between CommunityPatches.dll (the core) and the modules it loads from CommunityPatches\modules.
// Everything crossing the DLL boundary is plain C so modules don't have to match the core's compiler or CRT.
// CP_Api is only ever appended to. A module built against an older version keeps working with a newer core,
// the core refuses modules built against a newer version than its own.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CP_API_VERSION 1

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CP_Module CP_Module;

typedef void(__cdecl* CP_RenderFunc)(void* userData);
typedef void(__cdecl* CP_KeybindFunc)(void* userData);

typedef enum CP_PresentPhase
{
	// After the GUI is drawn, right before IDXGISwapChain::Present
	CP_PRESENT_BEFORE = 0,
	// Right after IDXGISwapChain::Present, result is its HRESULT
	CP_PRESENT_AFTER = 1,
} CP_PresentPhase;

typedef void(__cdecl* CP_PresentFunc)(void* userData, void* swapChain, CP_PresentPhase phase, int32_t result);

typedef enum CP_LogLevel
{
	CP_LOG_INFO = 0,
	CP_LOG_WARNING = 1,
	CP_LOG_ERROR = 2,
} CP_LogLevel;

// Returned by the module's CP_GetModuleInfo export
typedef struct CP_ModuleInfo
{
	// CP_API_VERSION the module was built against
	uint32_t ApiVersion;
	// Shown in the log and GUI, also the name of the module's ini in CommunityPatches\config
	const char* Name;
	const char* Version;
	const char* Description;
	// Group the module's panels are listed under in the GUI's sidebar, one of the CP_CATEGORY_ values or any other
	// name (listed after them). NULL is CP_CATEGORY_OTHER.
	const char* Category;
} CP_ModuleInfo;

#define CP_CATEGORY_FIXES "Fixes"
#define CP_CATEGORY_GRAPHICS "Graphics"
#define CP_CATEGORY_PERFORMANCE "Performance"
#define CP_CATEGORY_DEVELOPER "Developer tools"
#define CP_CATEGORY_OTHER "Other"

typedef struct CP_Api
{
	uint32_t Version;
	// sizeof(CP_Api) of the core, functions past this size don't exist
	uint32_t Size;

	void(__cdecl* Log)(CP_Module* module, CP_LogLevel level, const char* format, ...);

	// Settings in CommunityPatches\config\<Name>.ini. A missing key is written back with the default so the ini
	// always lists every setting.
	bool(__cdecl* GetBool)(CP_Module* module, const char* section, const char* key, bool defaultValue);
	int32_t(__cdecl* GetInt)(CP_Module* module, const char* section, const char* key, int32_t defaultValue);
	float(__cdecl* GetFloat)(CP_Module* module, const char* section, const char* key, float defaultValue);
	// Returns the length of the value, output is always null terminated and truncated to outputSize
	size_t(__cdecl* GetString)(CP_Module* module, const char* section, const char* key, const char* defaultValue, char* output, size_t outputSize);
	void(__cdecl* SetBool)(CP_Module* module, const char* section, const char* key, bool value);
	void(__cdecl* SetInt)(CP_Module* module, const char* section, const char* key, int32_t value);
	void(__cdecl* SetFloat)(CP_Module* module, const char* section, const char* key, float value);
	void(__cdecl* SetString)(CP_Module* module, const char* section, const char* key, const char* value);

	// Code patches. Every patch is checked against patches made by other modules, a patch overlapping one that
	// already exists is refused and logged with both module names.
	// expected is optional: the bytes that must be at address before patching, the patch is refused if they differ.
	bool(__cdecl* PatchBytes)(CP_Module* module, uintptr_t address, const void* expected, const void* bytes, size_t size);
	// Replaces the target of the call rel32 at address. originalTarget (optional) receives the old target.
	bool(__cdecl* PatchCall)(CP_Module* module, uintptr_t address, const void* target, uintptr_t* originalTarget);
	// Writes jmp rel32 to target at address and fills the rest of size with nops, size must be at least 5
	bool(__cdecl* PatchJump)(CP_Module* module, uintptr_t address, size_t size, const void* target, const void* expected);

	// GUI. Callbacks run on the render thread inside the core's ImGui frame, modules call ImGui through the
	// functions CommunityPatches.dll exports (link CommunityPatches.lib, see build\Module.props).
	// A panel is a tab in the Community Patches window, only drawn while the window is open.
	void(__cdecl* AddPanel)(CP_Module* module, const char* title, CP_RenderFunc render, void* userData);
	// An overlay is drawn every frame, also while the window is closed
	void(__cdecl* AddOverlay)(CP_Module* module, CP_RenderFunc render, void* userData);
	// Whether the Community Patches window is open, game input is blocked while it is
	bool(__cdecl* IsGuiOpen)(void);

	// The game's ID3D11Device, NULL until the first frame is presented. Not AddRef'd.
	void*(__cdecl* GetD3D11Device)(void);
	// Path of the CommunityPatches folder (UTF-8, no trailing slash). Module data files go in its data folder, caches in
	// its cache folder. Returns the length, output is always null terminated and truncated to outputSize.
	size_t(__cdecl* GetDirectory)(char* output, size_t outputSize);

	// A rebindable key, listed in the Keybinds tab and saved as [Keybinds] <Module>.<name> in CommunityPatches.ini.
	// defaultKey is a Windows virtual key code, 0 is unbound. The callback runs on the game's main thread (from its
	// window procedure) when the key is pressed while the Community Patches window is closed.
	void(__cdecl* AddKeybind)(CP_Module* module, const char* name, int32_t defaultKey, CP_KeybindFunc callback, void* userData);
	// Called on the render thread around every IDXGISwapChain::Present of the game
	void(__cdecl* AddPresentCallback)(CP_Module* module, CP_PresentFunc callback, void* userData);

	// Queues a scimitar ClassDescriptor (see the SDK's AC4/CustomClasses.h) for registration with the game's
	// ClassManager, right before Engine::RegisterClasses validates the classes. Call from ModuleLoad; the descriptor
	// has to stay alive for the rest of the process. False if it can't be registered anymore, a class id that already
	// exists is skipped and logged when the classes are registered.
	bool(__cdecl* AddClass)(CP_Module* module, void* classDescriptor);

	// A named block of memory shared between modules (every module DLL has its own copy of static data, including the
	// SDK's). Zero initialised on the first request and alive for the rest of the process; every module asking for
	// the same name gets the same block. size is what the caller needs: NULL if the block already exists with a
	// smaller size. The core doesn't synchronise access to the contents.
	void*(__cdecl* GetSharedData)(CP_Module* module, const char* name, size_t size);
} CP_Api;

// Exports every module has to provide
typedef const CP_ModuleInfo*(__cdecl* CP_GetModuleInfoFunc)(void);
// Called once after the module is loaded, before the game's CRT is initialised. Return false to have the module
// unloaded, it must not have made any patches in that case.
typedef bool(__cdecl* CP_ModuleLoadFunc)(CP_Module* module, const CP_Api* api);

#ifdef __cplusplus
}
#endif
