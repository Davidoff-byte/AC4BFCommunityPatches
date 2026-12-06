// Which particle emitters spawn an APEX effect is decided by a hardcoded table (sub_919880) that writes an effect type
// into ParticleEmitter +0x33C when a ParticleSystem is loaded. The spawn function (sub_85D130) maps the type to an
// effect package in turbulencemedia. Types 3, 4, 5 and 10 are what the ship cannon systems were tagged with, but the
// spawn function drops them, and fire/chimney (7, 8, 9) only spawn on the highest PhysX setting.
// This routes those types through a stub that reads the package from data\PhysXEffects.txt, and lets the same
// file assign types to any other particle system.
//
// It also makes the effect spawn and fade distances configurable, and the resolution APEX smoke is drawn at.

#include "PhysX.h"

#include <d3d11.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace PhysX::Effects
{
	namespace
	{
		// sub_85D130 - PhysX level gates (index tables, 0 = allowed) and the effect package switch, all indexed by type - 1.
		// The patched ranges start at type 3 and end at type 10.
		constexpr uintptr_t HighLevelGateAddr = 0x85D48C;
		constexpr uintptr_t LowLevelGateAddr = 0x85D4A0;
		constexpr uintptr_t PackageJumpTableAddr = 0x85D4AC;
		constexpr uintptr_t DisabledTypeAddr = 0x85D46F;
		uintptr_t SpawnTailAddr = 0x85D343;

		// ParticleSystem FastLoad call to the APEX type table (sub_919880)
		constexpr uintptr_t AssignTypesCallAddr = 0x91AFC3;
		// scimitar::ManagedObject::GetObjectID
		constexpr uintptr_t GetObjectIdAddr = 0x9F0B50;

		// sub_850B40 (APEX effect update) - distance operands, the constants themselves are shared with other code
		constexpr uintptr_t FadeEndOperandAddr = 0x850BC3 + 4;
		constexpr uintptr_t FadeStartOperandAddr = 0x850C41 + 3;
		constexpr uintptr_t FadeScaleOperandAddr = 0x850C5E + 4;
		constexpr uintptr_t SpawnDistanceOperandAddrs[2] = { 0x850CB5 + 4, 0x850CCA + 4 };
		// The game's 15, 6, 1/9 and 20
		constexpr uint32_t FadeEndConstant = 0x1E42328;
		constexpr uint32_t FadeStartConstant = 0x1E4459C;
		constexpr uint32_t FadeScaleConstant = 0x1E72D08;
		constexpr uint32_t SpawnDistanceConstant = 0x1E41A98;

		// sub_850B40 - effect released when the camera is further than its own keep alive distance
		constexpr uintptr_t KeepAliveAddr = 0x850DE9;
		constexpr size_t KeepAliveSize = 0x6;
		uintptr_t KeepAliveReleaseAddr = 0x850DEF;
		uintptr_t KeepAliveKeepAddr = 0x850E14;

		// sub_849A80 - loads ApexParticles_x86.dll and calls createApexParticles(desc), desc +0x4C enables its log file
		constexpr uintptr_t CreateApexAddr = 0x849A80;
		constexpr size_t CreateApexSize = 0x9;
		uintptr_t CreateApexJumpBack = CreateApexAddr + CreateApexSize;

		// Vanilla 20 m spawn, fade from 6 m to 15 m
		float SpawnDistance = 20.0f;
		float FadeStart = 6.0f;
		float FadeEnd = 15.0f;
		float FadeScale = 1.0f / 9.0f;
		float KeepAliveMinimum = 0.0f;

		constexpr int TypeCount = 12;
		constexpr int KeepType = -1;

		struct CustomType
		{
			bool Defined = false;
			const char* Package = nullptr;
			float Lifetime = 30.0f;
			bool OnePerSystem = false;
		};

		// The game keeps the package name pointer in its effect list and respawns effects by it later, so names
		// are never freed
		std::unordered_set<std::string> InternedPackages;

		CustomType CustomTypes[TypeCount + 1];
		std::unordered_map<uint64_t, std::vector<int>> SystemOverrides;
		uintptr_t OriginalPackageTargets[TypeCount] = {};

		void(__thiscall* AssignTypesOriginal)(uintptr_t particleSystem, uintptr_t argument) = nullptr;

		// Filled by ResolveType for the stub, sub_85D130 holds its critical section while the switch runs
		uintptr_t ResolvedTarget = 0;
		float ResolvedLifetime = 0.0f;
		uint8_t ResolvedOnePerSystem = 0;
		const char* ResolvedPackage = nullptr;

		// Custom effect requests in the current one second window
		LARGE_INTEGER RequestWindowStart = {};
		int RequestsInWindow = 0;

		// cp::Patch::Bytes for values only known at runtime
		bool PatchValue(uintptr_t address, const void* expected, const void* value, size_t size)
		{
			return cp::Api->PatchBytes(cp::Self, address, expected, value, size);
		}

		bool PatchPointer(uintptr_t address, uint32_t expected, const void* value)
		{
			uint32_t pointer = reinterpret_cast<uint32_t>(value);

			return PatchValue(address, &expected, &pointer, sizeof(pointer));
		}

		std::string Trim(const std::string& value)
		{
			size_t start = value.find_first_not_of(" \t\r\n");
			size_t end = value.find_last_not_of(" \t\r\n");

			if (start == std::string::npos)
			{
				return "";
			}

			return value.substr(start, end - start + 1);
		}

		std::vector<std::string> Split(const std::string& value, char separator)
		{
			std::vector<std::string> parts;
			size_t start = 0;

			while (true)
			{
				size_t end = value.find(separator, start);

				parts.push_back(Trim(value.substr(start, end == std::string::npos ? std::string::npos : end - start)));

				if (end == std::string::npos)
				{
					break;
				}

				start = end + 1;
			}

			return parts;
		}

		// Returns where the package switch continues for this type, 0 means spawn with the Resolved* values
		uintptr_t __cdecl ResolveType(int typeIndex, uintptr_t turbulenceManager)
		{
			int type = typeIndex + 1;
			uintptr_t original = OriginalPackageTargets[typeIndex];

			// Fire and chimney keep their own package, like the game they only spawn on High unless allowed below it
			if (type == 7 || type == 8 || type == 9)
			{
				if (GetPhysXLevel() >= 3 || (EffectToggles.Enabled && EffectToggles.FireAtAllLevels))
				{
					return original;
				}

				return DisabledTypeAddr;
			}

			const CustomType& custom = CustomTypes[type];

			if (!EffectToggles.Enabled || !custom.Defined)
			{
				return DisabledTypeAddr;
			}

			// APEX runs out of particle/actor resources and crashes when too many effects start at once (a full
			// broadside), past the limit the emitters just keep their normal particles
			LARGE_INTEGER now;
			LARGE_INTEGER frequency;

			QueryPerformanceCounter(&now);
			QueryPerformanceFrequency(&frequency);

			if (now.QuadPart - RequestWindowStart.QuadPart >= frequency.QuadPart)
			{
				RequestWindowStart = now;
				RequestsInWindow = 0;
			}

			if (RequestsInWindow >= EffectToggles.MaxEffectsPerSecond)
			{
				return DisabledTypeAddr;
			}

			// Every live APEX effect (the game's own and these) is a record in the turbulence manager's effect map,
			// effects allocate from the game's heap and long lived smoke can run the 32 bit game out of memory
			int activeEffects = *reinterpret_cast<int*>(turbulenceManager + 0x73C);

			if (activeEffects >= EffectToggles.MaxActiveEffects)
			{
				return DisabledTypeAddr;
			}

			RequestsInWindow++;

			ResolvedPackage = custom.Package;
			ResolvedLifetime = custom.Lifetime;
			ResolvedOnePerSystem = custom.OnePerSystem ? 1 : 0;

			if (EffectToggles.LogParticleSystems)
			{
				cp::Log("APEX effect requested: type %d -> %s", type, custom.Package);
			}

			return 0;
		}

		// Turns on ApexParticles_x86.dll's own log (ApexParticles.txt in the game folder), it records every effect
		// package actor it creates and the APEX errors
		void __declspec(naked) CreateApexStub()
		{
			__asm
			{
				cmp EffectToggles.ApexDebugLog, 0
				je Skip
				mov eax, [esp + 0x4]
				mov byte ptr [eax + 0x4C], 1

			Skip:
				push ebp
				mov ebp, esp
				sub esp, 0x204
				jmp CreateApexJumpBack
			}
		}

		// Keep alive compares the camera distance (xmm1) against max(effect keep alive, spawn distance + 5)
		void __declspec(naked) KeepAliveStub()
		{
			__asm
			{
				movss xmm0, dword ptr [esi + 0x34]
				maxss xmm0, KeepAliveMinimum
				comiss xmm1, xmm0
				jbe Keep
				jmp KeepAliveReleaseAddr

			Keep:
				jmp KeepAliveKeepAddr
			}
		}

		// Entered from the package jump table with esi = type - 1, sub_85D130 keeps the turbulence manager at [ebp - 0x20]
		void __declspec(naked) CustomTypeStub()
		{
			__asm
			{
				pushad
				push dword ptr [ebp - 0x20]
				push esi
				call ResolveType
				add esp, 0x8
				mov ResolvedTarget, eax
				popad
				cmp ResolvedTarget, 0
				jne Original
				movss xmm0, ResolvedLifetime
				mov bl, ResolvedOnePerSystem
				mov esi, ResolvedPackage
				jmp SpawnTailAddr

			Original:
				jmp ResolvedTarget
			}
		}

		void ApplySystemOverrides(uintptr_t particleSystem)
		{
			uint64_t objectId = reinterpret_cast<uint64_t(__thiscall*)(uintptr_t)>(GetObjectIdAddr)(particleSystem);
			uintptr_t* emitters = *reinterpret_cast<uintptr_t**>(particleSystem + 0x18);
			int emitterCount = *reinterpret_cast<uint16_t*>(particleSystem + 0x1E);
			auto entry = SystemOverrides.find(objectId);
			bool overridden = EffectToggles.Enabled && entry != SystemOverrides.end();

			if (overridden)
			{
				const std::vector<int>& types = entry->second;

				// A single value applies to every emitter
				for (int i = 0; i < emitterCount; i++)
				{
					int type = types.size() == 1 ? types[0] : (i < static_cast<int>(types.size()) ? types[i] : KeepType);

					if (type != KeepType)
					{
						*reinterpret_cast<int*>(emitters[i] + 0x33C) = type;
					}
				}
			}

			if (EffectToggles.LogParticleSystems)
			{
				std::string types;

				for (int i = 0; i < emitterCount; i++)
				{
					types += (i ? "," : "") + std::to_string(*reinterpret_cast<int*>(emitters[i] + 0x33C));
				}

				cp::Log("ParticleSystem 0x%llX: %d emitters, APEX types %s%s", objectId, emitterCount, types.c_str(), overridden ? " (from PhysXEffects.txt)" : "");
			}
		}

		void __fastcall AssignTypes(uintptr_t particleSystem, void*, uintptr_t argument)
		{
			AssignTypesOriginal(particleSystem, argument);

			ApplySystemOverrides(particleSystem);
		}

		// The turbulence manager draws APEX particles (sub_850E80) through NVIDIA's GFSDK_MultiRes offscreen compositor
		// (manager +0x780). It renders them into a reduced resolution target cleared to (0,0,0,1), with SRC_ALPHA /
		// INV_SRC_ALPHA on color and alpha holding transmittance, then composites ONE / SRC_ALPHA onto the bound target
		// with a depth aware upsample. The game draws the far half of the sorted particles at quarter resolution and the
		// near half at half resolution, which gives the blocky edges where smoke meets the player and geometry.
		// Before each draw the game binds the full resolution target, depth and viewport, so a plain DrawIndexed with
		// the same blend into that target gives the full resolution result.
		const char* MultiResModuleName = "GFSDK_MultiRes.win32.dll";
		// GFSDK_D3D11_OffscreenCompositor vtable, slot 9 DrawIndexed (sub_10003000)
		constexpr uintptr_t MultiResVTableRva = 0x5CAC;
		constexpr uintptr_t MultiResDrawIndexedRva = 0x3000;
		constexpr int MultiResDrawIndexedSlot = 9;

		// GFSDK_MultiRes_Config, passed by value
		struct MultiResConfig
		{
			int CompositorMode;
			int SortMode;
			int UpsampleMode;
			float SceneZNear;
			float SceneZFar;
			float DepthThreshold;
			bool AutoCompositeOnDraw;
			float ViewportMaxDepth;
			unsigned int VerticesPerActualInstance;
			float FullResolutionPercentage;
			float HalfResolutionPercentage;
		};

		static_assert(sizeof(MultiResConfig) == 0x2C, "GFSDK_MultiRes_Config size mismatch");

		constexpr int CompositorModeHalf = 0;

		typedef int(__thiscall* MultiResDrawIndexedFunc)(void* compositor, MultiResConfig config, ID3D11DeviceContext* context,
			UINT indexCount, UINT startIndex, INT baseVertex);
		MultiResDrawIndexedFunc OriginalMultiResDrawIndexed = nullptr;

		// The turbulence manager only draws from one thread at a time
		ID3D11BlendState* SmokeBlendState = nullptr;
		ID3D11DepthStencilView* SourceDepthView = nullptr;
		ID3D11DepthStencilView* ReadOnlyDepthView = nullptr;

		ID3D11BlendState* GetSmokeBlendState(ID3D11Device* device)
		{
			if (!SmokeBlendState)
			{
				D3D11_BLEND_DESC desc = {};
				desc.RenderTarget[0].BlendEnable = TRUE;
				desc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
				desc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
				desc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
				desc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
				desc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
				desc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
				// The compositor only writes color
				desc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;

				device->CreateBlendState(&desc, &SmokeBlendState);
			}

			return SmokeBlendState;
		}

		// The particle shaders may read the scene depth, which can't stay bound as a shader resource next to a writable
		// view of the same texture
		ID3D11DepthStencilView* GetReadOnlyDepthView(ID3D11Device* device, ID3D11DepthStencilView* depthView)
		{
			if (depthView != SourceDepthView)
			{
				if (ReadOnlyDepthView)
				{
					ReadOnlyDepthView->Release();
					ReadOnlyDepthView = nullptr;
				}

				if (SourceDepthView)
				{
					SourceDepthView->Release();
				}

				SourceDepthView = depthView;
				SourceDepthView->AddRef();

				D3D11_DEPTH_STENCIL_VIEW_DESC desc;
				depthView->GetDesc(&desc);
				desc.Flags |= D3D11_DSV_READ_ONLY_DEPTH;

				if (desc.Format == DXGI_FORMAT_D24_UNORM_S8_UINT || desc.Format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT)
				{
					desc.Flags |= D3D11_DSV_READ_ONLY_STENCIL;
				}

				ID3D11Resource* resource = nullptr;
				depthView->GetResource(&resource);

				if (resource)
				{
					device->CreateDepthStencilView(resource, &desc, &ReadOnlyDepthView);
					resource->Release();
				}
			}

			return ReadOnlyDepthView;
		}

		bool DrawSmokeFullResolution(ID3D11DeviceContext* context, UINT indexCount, UINT startIndex, INT baseVertex)
		{
			ID3D11RenderTargetView* renderTarget = nullptr;
			ID3D11DepthStencilView* depthView = nullptr;
			context->OMGetRenderTargets(1, &renderTarget, &depthView);

			ID3D11Device* device = nullptr;
			context->GetDevice(&device);

			ID3D11BlendState* blendState = renderTarget ? GetSmokeBlendState(device) : nullptr;
			ID3D11DepthStencilView* readOnlyDepthView = depthView ? GetReadOnlyDepthView(device, depthView) : nullptr;
			bool drawn = false;

			if (blendState && (!depthView || readOnlyDepthView))
			{
				ID3D11BlendState* savedBlendState = nullptr;
				FLOAT savedBlendFactor[4];
				UINT savedSampleMask;
				context->OMGetBlendState(&savedBlendState, savedBlendFactor, &savedSampleMask);

				const FLOAT blendFactor[4] = {};
				context->OMSetBlendState(blendState, blendFactor, 0xFFFFFFFF);
				context->OMSetRenderTargets(1, &renderTarget, readOnlyDepthView);
				context->DrawIndexed(indexCount, startIndex, baseVertex);

				context->OMSetRenderTargets(1, &renderTarget, depthView);
				context->OMSetBlendState(savedBlendState, savedBlendFactor, savedSampleMask);

				if (savedBlendState)
				{
					savedBlendState->Release();
				}

				drawn = true;
			}

			device->Release();

			if (renderTarget)
			{
				renderTarget->Release();
			}

			if (depthView)
			{
				depthView->Release();
			}

			return drawn;
		}

		int __fastcall MultiResDrawIndexed(void* compositor, void*, MultiResConfig config, ID3D11DeviceContext* context,
			UINT indexCount, UINT startIndex, INT baseVertex)
		{
			if (EffectToggles.SmokeResolution >= SmokeResolutionFull)
			{
				if (DrawSmokeFullResolution(context, indexCount, startIndex, baseVertex))
				{
					return 0;
				}
			}
			else if (EffectToggles.SmokeResolution == SmokeResolutionHalf)
			{
				config.CompositorMode = CompositorModeHalf;
			}

			return OriginalMultiResDrawIndexed(compositor, config, context, indexCount, startIndex, baseVertex);
		}

		// GFSDK_MultiRes.win32.dll is a static import of the exe, it is loaded before the modules
		void HookMultiResDraw()
		{
			HMODULE module = GetModuleHandleA(MultiResModuleName);

			if (!module)
			{
				cp::LogWarning("Smoke resolution: %s not loaded, not installed", MultiResModuleName);

				return;
			}

			uintptr_t base = reinterpret_cast<uintptr_t>(module);
			uintptr_t slotAddr = base + MultiResVTableRva + MultiResDrawIndexedSlot * 4;
			uint32_t original = static_cast<uint32_t>(base + MultiResDrawIndexedRva);

			if (*reinterpret_cast<uint32_t*>(slotAddr) != original)
			{
				cp::LogWarning("Smoke resolution: unexpected %s version, not installed", MultiResModuleName);

				return;
			}

			OriginalMultiResDrawIndexed = reinterpret_cast<MultiResDrawIndexedFunc>(original);

			if (!PatchPointer(slotAddr, original, reinterpret_cast<const void*>(&MultiResDrawIndexed)))
			{
				cp::LogWarning("Smoke resolution not installed");
			}
		}

		void InstallCustomTypes()
		{
			// The stub decides what spawns for the cannon types 3, 4, 5 and 10 and the fire types 7, 8 and 9. Table
			// entries from type 3 to type 10, type 6 (smokebomb) keeps its own case.
			const uint32_t originalTargets[8] = { 0x85D46F, 0x85D46F, 0x85D46F, 0x85D317, 0x85D326, 0x85D32D, 0x85D334, 0x85D46F };
			uint32_t stub = reinterpret_cast<uint32_t>(&CustomTypeStub);
			const uint32_t targets[8] = { stub, stub, stub, 0x85D317, stub, stub, stub, stub };

			memcpy(OriginalPackageTargets, reinterpret_cast<const void*>(PackageJumpTableAddr), sizeof(OriginalPackageTargets));

			if (!PatchValue(PackageJumpTableAddr + 2 * 4, originalTargets, targets, sizeof(targets)))
			{
				cp::LogWarning("Extra PhysX effects not installed");

				return;
			}

			// Every stubbed type passes both level gates (types 3 to 10, type 6 is already allowed at every level)
			const uint8_t originalHighGates[8] = { 1, 1, 1, 0, 0, 0, 0, 1 };
			const uint8_t originalLowGates[8] = { 1, 1, 1, 0, 1, 1, 1, 1 };
			const uint8_t allowed[8] = {};

			if (!PatchValue(HighLevelGateAddr + 2, originalHighGates, allowed, sizeof(allowed)))
			{
				cp::LogWarning("Extra PhysX effects not installed for the High PhysX setting");
			}

			if (!PatchValue(LowLevelGateAddr + 2, originalLowGates, allowed, sizeof(allowed)))
			{
				cp::LogWarning("Extra PhysX effects and fire at all levels not installed for the Low and Medium PhysX settings");
			}
		}

		void InstallDistances()
		{
			// Point the distance operands at our own values
			bool installed = PatchPointer(FadeEndOperandAddr, FadeEndConstant, &FadeEnd);
			installed &= PatchPointer(FadeStartOperandAddr, FadeStartConstant, &FadeStart);
			installed &= PatchPointer(FadeScaleOperandAddr, FadeScaleConstant, &FadeScale);

			for (uintptr_t address : SpawnDistanceOperandAddrs)
			{
				installed &= PatchPointer(address, SpawnDistanceConstant, &SpawnDistance);
			}

			installed &= cp::Patch::Jump(KeepAliveAddr, KeepAliveSize, &KeepAliveStub, { 0x0F, 0x2F, 0x4E, 0x34, 0x76, 0x25 });

			if (!installed)
			{
				cp::LogWarning("PhysX effect distances not fully installed");
			}
		}
	}

	void Install()
	{
		InstallCustomTypes();

		// Retarget the call to the type table at our wrapper
		AssignTypesOriginal = cp::Patch::Call(AssignTypesCallAddr, reinterpret_cast<decltype(AssignTypesOriginal)>(&AssignTypes));

		if (!AssignTypesOriginal)
		{
			cp::LogWarning("PhysXEffects.txt particle system overrides not installed");
		}

		InstallDistances();

		if (!cp::Patch::Jump(CreateApexAddr, CreateApexSize, &CreateApexStub, { 0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x04, 0x02, 0x00, 0x00 }))
		{
			cp::LogWarning("APEX debug log not installed");
		}

		HookMultiResDraw();
	}

	// Format, one entry per line, # starts a comment:
	//   Type <3|4|5|10> = <effect package>, <lifetime>, <one per system 0/1>    or    Type <n> = none
	//   <ParticleSystem id> = <emitter types>    (one value per emitter in order, - keeps the game's value,
	//                                             a single value applies to all emitters, 13 hides an emitter's
	//                                             normal particles while its effect plays)
	void LoadConfig()
	{
		for (CustomType& custom : CustomTypes)
		{
			custom = CustomType();
		}

		SystemOverrides.clear();

		std::filesystem::path path = cp::GetDirectory() / "data" / "PhysXEffects.txt";
		FILE* file = nullptr;

		if (_wfopen_s(&file, path.c_str(), L"r") != 0 || !file)
		{
			cp::LogWarning("data\\PhysXEffects.txt not found, no extra PhysX effects");

			return;
		}

		char buffer[1024];

		while (fgets(buffer, sizeof(buffer), file))
		{
			std::string line = buffer;
			size_t comment = line.find('#');

			if (comment != std::string::npos)
			{
				line = line.substr(0, comment);
			}

			size_t equals = line.find('=');

			if (equals == std::string::npos)
			{
				continue;
			}

			std::string key = Trim(line.substr(0, equals));
			std::string value = Trim(line.substr(equals + 1));

			if (_strnicmp(key.c_str(), "Type", 4) == 0)
			{
				int type = atoi(key.c_str() + 4);

				if (type != 3 && type != 4 && type != 5 && type != 10)
				{
					continue;
				}

				std::vector<std::string> parts = Split(value, ',');

				if (parts.empty() || parts[0].empty() || _stricmp(parts[0].c_str(), "none") == 0)
				{
					continue;
				}

				CustomType& custom = CustomTypes[type];
				custom.Defined = true;
				custom.Package = InternedPackages.insert(parts[0]).first->c_str();
				custom.Lifetime = parts.size() > 1 ? static_cast<float>(atof(parts[1].c_str())) : 30.0f;
				custom.OnePerSystem = parts.size() > 2 && atoi(parts[2].c_str()) != 0;
			}
			else
			{
				uint64_t objectId = _strtoui64(key.c_str(), nullptr, 0);

				if (!objectId)
				{
					continue;
				}

				std::vector<int> types;

				for (const std::string& part : Split(value, ','))
				{
					types.push_back(part == "-" || part.empty() ? KeepType : atoi(part.c_str()));
				}

				SystemOverrides[objectId] = types;
			}
		}

		fclose(file);

		cp::Log("PhysXEffects.txt: %u particle system overrides", static_cast<unsigned int>(SystemOverrides.size()));
	}

	// Vanilla distances when disabled, the spawn distance is the outer limit the fade has to fit in
	void UpdateDistances()
	{
		bool enabled = EffectToggles.Enabled;
		float spawnDistance = enabled ? EffectToggles.SpawnDistance : 20.0f;
		float fadeEnd = enabled ? EffectToggles.FadeEndDistance : 15.0f;
		float fadeStart = enabled ? EffectToggles.FadeStartDistance : 6.0f;

		if (fadeEnd > spawnDistance)
		{
			fadeEnd = spawnDistance;
		}

		if (fadeStart >= fadeEnd)
		{
			fadeStart = fadeEnd * 0.5f;
		}

		SpawnDistance = spawnDistance;
		FadeEnd = fadeEnd;
		FadeStart = fadeStart;
		FadeScale = 1.0f / (fadeEnd - fadeStart);
		KeepAliveMinimum = enabled ? spawnDistance + 5.0f : 0.0f;
	}
}
