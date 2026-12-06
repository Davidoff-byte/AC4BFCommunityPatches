// Mod loader built on the game's DLC content packages, so a mod adds files in its own forge instead of editing files
// shared with other mods.
//
// Mods live in Mods\<ModName>\ next to the exe.
// Forge names follow this convention: DataPC_<ModName>.forge or DataPC_<ModName>_<anything>.forge.
// Sound package names follow this convention: sounds_<ModName>.pck or sounds_<ModName>_<anything>.pck.
// The game reads the three letters after the last underscore as a language, so sounds_<ModName>_eng.pck is an English only bank.
//
// Plain ContentPackages in dlc_<ID> folders with an ID of 20 or more still load, before every ModPackage.
//
// OutfitDLCAddon is a custom addon class for registering custom outfits.
//
// Built on top of AC4Tweaker's DirectDataAccess.cpp

#include <CommunityPatches/Module.h>

#include <AC4/CustomClasses.h>
#include <AC4/ObjectManager.h>

#include <algorithm>
#include <cstring>
#include <intrin.h>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

CP_MODULE("ModPackages", "0.2.0", CP_CATEGORY_OTHER, "Loads mods from the Mods folder as content packages and adds the ModPackage and OutfitDLCAddon classes they use")

namespace
{
	constexpr uintptr_t PackageCheckAddr = 0x426D22;
	uintptr_t PackageCheckJumpBack = 0x426D28;

	constexpr uintptr_t PackageBitFunc = 0x7351F0;
	constexpr uintptr_t PackageMaskCallAddrs[] = { 0x426D17, 0x57F95B, 0x57FB5C };

	constexpr uintptr_t FreedomCryFolderCallAddr = 0x4557D4;

	constexpr uintptr_t CollapseCollectionsCallAddr = 0x6B31A4;

	constexpr uintptr_t ScanDevicesJumpAddr = 0x75269F;
	constexpr uintptr_t ScanDevicesFunc = 0x491A10;
	constexpr uintptr_t FindEntriesCallAddr = 0x491A64;
	constexpr uintptr_t IsDirectoryCallAddr = 0x491A96;
	constexpr int EntryPathSlot = 4;

	constexpr uintptr_t ForgeMountedCallAddr = 0x455944;
	constexpr uintptr_t ForgeMountedFunc = 0x42E7C0;

	constexpr uintptr_t ForgeCloseAddr = 0x454441;
	constexpr size_t ForgeCloseSize = 17;
	uintptr_t ForgeCloseJumpBack = 0x454452;
	constexpr uintptr_t DataAccessInstanceAddr = 0x4DD9268;
	constexpr int CloseAlternateSourceSlot = 23;

	constexpr int AddRefAlternateSourceSlot = 24;
	constexpr int SetupAlternateSourceSlot = 22;
	constexpr int OpenAlternateSourceSlot = 38;
	constexpr uintptr_t PreloadPatchForgesCallAddr = 0x406FBE;

	constexpr uintptr_t CreateReadRequestFunc = 0xA1D550;
	constexpr uintptr_t FindAlternateSourceSlotAddr = 0x25A562C;
	constexpr uintptr_t FindAlternateSourceFunc = 0xA07C30;
	constexpr uintptr_t CreateReadRequestCallAddrs[] = { 0xA21ED1, 0xA22210 };

	constexpr uintptr_t BigFileFindFileFunc = 0xA353D0;
	constexpr uintptr_t EmbeddedFileCheckAddr = 0xA53E1C;
	constexpr size_t EmbeddedFileCheckSize = 8;
	uintptr_t EmbeddedFileLoadAddr = 0xA53E29;
	uintptr_t EmbeddedFileSkipAddr = 0xA53D9D;
	constexpr uintptr_t PrefetchGroupAddr = 0x4DD9BD0;
	constexpr size_t FastLoadSourceOffset = 0x180;
	constexpr size_t FastLoadQueueOffset = 0x184;
	constexpr int QueueReadSlot = 45;
	constexpr uintptr_t AdaptiveLockLockFunc = 0xD587F0;
	constexpr uintptr_t AdaptiveLockUnlockFunc = 0xAC6580;
	constexpr size_t SourcesOffset = 0xA0;
	constexpr size_t SourcesLockOffset = 0xA8;
	constexpr size_t SourceIDOffset = 0x04;
	constexpr size_t SourceBigFileOffset = 0x08;

	constexpr uintptr_t SoundBankMatchCallAddr = 0x5CC600;
	constexpr uintptr_t SoundBankPathCallAddr = 0x5CC625;
	constexpr uintptr_t StringFormatFunc = 0xA2A8D0;

	constexpr uintptr_t PPMAddonOnLoadSlotAddr = 0x272D230;
	constexpr uintptr_t PPMAddonOnLoadFunc = 0x1C5BC30;
	constexpr size_t PPMAddonOverrideBuilderOffset = 0x40;

	constexpr unsigned int ContentAddonClassID = 0x9832F85D;
	constexpr uintptr_t ContentAddonFastLoadFunc = 0x4F0760;

	constexpr unsigned int ContentPackageClassID = 0x4DB4B1FE;
	constexpr uintptr_t ContentPackageVTableAddr = 0x1E68F88;
	constexpr int ContentPackageVTableSize = 14;
	constexpr uintptr_t ContentPackageConstructorFunc = 0x74CD40;
	constexpr uintptr_t ContentPackageDestructorFunc = 0x74A2F0;
	constexpr size_t ContentPackageSize = 0x2C;
	constexpr size_t PackageIDOffset = 0x08;
	constexpr size_t InstallModeOffset = 0x0C;
	constexpr size_t AddonHoldersOffset = 0x10;
	constexpr size_t WorldOffset = 0x18;
	constexpr size_t CompleteWorldOffset = 0x1C;
	constexpr size_t AffectsSaveGamesOffset = 0x1D;
	constexpr size_t DeviceOffset = 0x20;
	constexpr uintptr_t AddonHoldersPropertyAddr = 0x27A3D4C;
	constexpr uintptr_t WorldPropertyAddr = 0x27A3D50;
	constexpr unsigned int WorldClassID = 0xFBB63E47;

	constexpr size_t DevicePathOffset = 0x28;

	constexpr uintptr_t ReadFromStreamFunc = 0x9F0990;
	constexpr uintptr_t SerializeObjectPropertyFunc = 0x9FDBB0;
	constexpr uintptr_t SerializePropertyUnsafeFunc = 0x9F55C0;

	constexpr uintptr_t SerializeDynArrayExplicitSetFunc = 0x40E330;
	constexpr uintptr_t SerializeReferenceArrayFunc = 0x623190;
	constexpr uintptr_t SerializeObjectPointerFunc = 0x9FBF20;
	constexpr uintptr_t SerializeReferenceFunc = 0x9FC0B0;

	constexpr uintptr_t OutfitMappingPropertyAddr = 0x2915BB8;
	constexpr uintptr_t OutfitMappingClassAddr = 0x2915FE8;
	constexpr uintptr_t PageItemsPropertyAddr = 0x2A62B2C;
	constexpr unsigned int UIInventoryInfoClassID = 0x6692B46F;

	constexpr uintptr_t PlayerProgressionManagerInstanceAddr = 0x4DEEDDC;
	constexpr size_t OutfitMappingArrayOffset = 0x16C;

	constexpr uint64_t OutfitPageID = 38314853229;
	constexpr size_t PageItemsArrayOffset = 8;

	constexpr int OnLoadSlot = 14;
	constexpr int OnInstallSlot = 15;
	constexpr int OnUninstallSlot = 16;
	constexpr int OnUnloadSlot = 17;
	constexpr int AddonVTableSize = 18;

	constexpr uint32_t FirstModPackageID = 20;
	constexpr uint32_t RefusedPackageID = 0xFFFFFFFF;
	constexpr uint32_t ModPackageBit = 0x80000;
	
	constexpr uint32_t LegacySortKeyBase = 0x80000;
	constexpr uint32_t ModSortKeyBase = 0x10000000;
	constexpr uint32_t RefusedSortKey = 0x1FFFFFFF;

	constexpr const char* ModsRoot = "game:Mods\\";
	constexpr const char* ModsFolderName = "Mods";
	constexpr const char* ForgePrefix = "DataPC_";
	constexpr const char* SoundBankPrefix = "sounds_";

	constexpr uint32_t MaxStringLength = 64 * 1024;

	struct ModInfo
	{
		std::string Name;
		std::string Author;
		std::string Version;
		std::string Description;
		std::string Changelog;
		std::string Error;
		uint32_t PackageID = 0;
		uint16_t Priority = 0;
		uint32_t Rank = 0;
		void* Package = nullptr;
		bool Valid = false;
	};

	struct ModPackage
	{
		uint8_t ContentPackage[ContentPackageSize];
		ModInfo* Info;
	};

	struct OutfitDLCAddon
	{
		uintptr_t* VTable;
		uint32_t ManagedObjectData;
		HandleContainer* Holder;
		SmallArray<void*> OutfitMappings;
		SmallArray<Reference> PageItems;
		bool Installed;
	};

	using FindEntriesFn = void* (__stdcall*)(const char* root, const char* pattern);
	using IsDirectoryFn = unsigned char(__stdcall*)(void* entry);
	using StringFormatFn = char* (__cdecl*)(const char* format, ...);

	FindEntriesFn FindEntriesOriginal = nullptr;
	IsDirectoryFn IsDirectoryOriginal = nullptr;
	bool ScanningMods = false;

	std::mutex RegistryMutex;
	std::vector<std::unique_ptr<ModInfo>> Mods;
	std::vector<std::string> Warnings;

	struct ModForge
	{
		int Source;
		void* BigFile;
		std::string Folder;
	};

	std::mutex ModForgesMutex;
	std::vector<ModForge> ModForges;

	uintptr_t* ModPackageVTable = nullptr;
	ClassDescriptor ModPackageDescriptor;

	uintptr_t* AddonVTable = nullptr;
	ClassDescriptor AddonDescriptor;

	template <typename T>
	T& Field(void* object, size_t offset)
	{
		return *reinterpret_cast<T*>(static_cast<char*>(object) + offset);
	}

	bool IsModPackage(void* package)
	{
		return package && ModPackageVTable && *static_cast<uintptr_t**>(package) == ModPackageVTable;
	}

	void AddWarning(const std::string& warning)
	{
		if (std::find(Warnings.begin(), Warnings.end(), warning) == Warnings.end())
		{
			Warnings.push_back(warning);

			cp::LogWarning("%s", warning.c_str());
		}
	}

	void SplitFolder(const char* path, std::string* folder, std::string* parent)
	{
		auto isSeparator = [](char c) { return c == '\\' || c == '/' || c == ':'; };

		size_t end = strlen(path);

		while (end > 0 && (path[end - 1] == '\\' || path[end - 1] == '/'))
		{
			end--;
		}

		size_t start = end;

		while (start > 0 && !isSeparator(path[start - 1]))
		{
			start--;
		}

		folder->assign(path + start, end - start);

		if (parent)
		{
			size_t parentEnd = start;

			while (parentEnd > 0 && isSeparator(path[parentEnd - 1]))
			{
				parentEnd--;
			}

			size_t parentStart = parentEnd;

			while (parentStart > 0 && !isSeparator(path[parentStart - 1]))
			{
				parentStart--;
			}

			parent->assign(path + parentStart, parentEnd - parentStart);
		}
	}

	bool GetModFolder(const char* devicePath, std::string* folder)
	{
		if (!devicePath)
		{
			return false;
		}

		std::string parent;

		SplitFolder(devicePath, folder, &parent);

		return !folder->empty() && _stricmp(parent.c_str(), ModsFolderName) == 0;
	}

	bool MatchesModFile(const char* fileName, const std::string& prefix)
	{
		if (_strnicmp(fileName, prefix.c_str(), prefix.size()) != 0)
		{
			return false;
		}

		char next = fileName[prefix.size()];

		return next == '.' || next == '_';
	}

	void UpdateRanks()
	{
		std::vector<ModInfo*> loaded;

		for (auto& mod : Mods)
		{
			if (mod->Package && mod->Valid)
			{
				loaded.push_back(mod.get());
			}
		}

		std::sort(loaded.begin(), loaded.end(), [](const ModInfo* a, const ModInfo* b)
		{
			if (a->Priority != b->Priority)
			{
				return a->Priority < b->Priority;
			}

			return _stricmp(a->Name.c_str(), b->Name.c_str()) < 0;
		});

		for (uint32_t i = 0; i < loaded.size(); i++)
		{
			loaded[i]->Rank = i;
		}
	}

	ModInfo* RegisterMod(void* package, ModInfo&& loaded)
	{
		std::lock_guard<std::mutex> lock(RegistryMutex);

		loaded.PackageID = CustomClasses::ComputeClassID(loaded.Name.c_str());
		loaded.Package = package;
		loaded.Valid = true;

		ModInfo* conflict = nullptr;

		for (auto& mod : Mods)
		{
			if (mod->Package && mod->Package != package && mod->Valid && mod->PackageID == loaded.PackageID)
			{
				conflict = mod.get();

				break;
			}
		}

		if (loaded.Name.empty())
		{
			loaded.Error = "The ModPackage has no mod name";
		}
		else if (conflict && conflict->Name == loaded.Name)
		{
			loaded.Error = "Another mod with the same name is already loaded";
		}
		else if (conflict)
		{
			loaded.Error = "Its name has the same CRC32 (" + std::to_string(loaded.PackageID) + ") as " + conflict->Name + ", rename one of them";
		}
		else if (loaded.PackageID < FirstModPackageID)
		{
			loaded.Error = "Its name's CRC32 is an official DLC ID, rename it";
		}

		loaded.Valid = loaded.Error.empty();

		if (!loaded.Valid)
		{
			cp::LogError("Mod \"%s\" refused: %s", loaded.Name.c_str(), loaded.Error.c_str());
		}
		else
		{
			cp::Log("Mod \"%s\" %s loaded, package ID %u, priority %u", loaded.Name.c_str(), loaded.Version.c_str(), loaded.PackageID, loaded.Priority);
		}

		ModInfo* info = nullptr;

		for (auto& mod : Mods)
		{
			if (!mod->Package && mod->Name == loaded.Name)
			{
				info = mod.get();

				break;
			}
		}

		if (!info)
		{
			Mods.push_back(std::make_unique<ModInfo>());
			info = Mods.back().get();
		}

		*info = std::move(loaded);

		UpdateRanks();

		return info;
	}

	void UnregisterMod(ModInfo* info)
	{
		std::lock_guard<std::mutex> lock(RegistryMutex);

		info->Package = nullptr;

		UpdateRanks();
	}

	uint32_t __fastcall GetPackageSortKey(void* package)
	{
		if (IsModPackage(package))
		{
			ModInfo* info = static_cast<ModPackage*>(package)->Info;

			return info && info->Valid ? ModSortKeyBase + info->Rank : RefusedSortKey;
		}

		uint32_t id = Field<uint32_t>(package, PackageIDOffset);

		return id >= FirstModPackageID ? LegacySortKeyBase + id - FirstModPackageID : 1u << (id - 1);
	}

	uint32_t __fastcall GetPackageMaskBit(void* package)
	{
		if (IsModPackage(package))
		{
			ModInfo* info = static_cast<ModPackage*>(package)->Info;

			return info && info->Valid ? ModPackageBit : 0;
		}

		uint32_t id = Field<uint32_t>(package, PackageIDOffset);

		return id >= FirstModPackageID ? ModPackageBit : 1u << (id - 1);
	}

	void __declspec(naked) PackageCheckStub()
	{
		__asm
		{
			push ecx
			mov ecx, [edi + 0x230]
			or ecx, 0x80000
			test ecx, eax
			pop ecx
			jmp PackageCheckJumpBack
		}
	}

	void __declspec(naked) PackageSortKeyStub()
	{
		__asm
		{
			push edx
			call GetPackageSortKey
			pop edx
			ret
		}
	}

	void __declspec(naked) PackageMaskBitStub()
	{
		__asm
		{
			push edx
			call GetPackageMaskBit
			pop edx
			ret
		}
	}

	const char* __cdecl FindFolder(const char* path, const char* folder)
	{
		std::string name;

		SplitFolder(path, &name, nullptr);

		return name == folder ? path : nullptr;
	}

	void* __stdcall FindEntries(const char* root, const char* pattern)
	{
		if (!ScanningMods)
		{
			return FindEntriesOriginal(root, pattern);
		}

		return FindEntriesOriginal(ModsRoot, "*");
	}

	unsigned char __stdcall IsDeviceFolder(void* entry)
	{
		unsigned char isDirectory = IsDirectoryOriginal(entry);

		if (!isDirectory || !ScanningMods)
		{
			return isDirectory;
		}

		uintptr_t pathFunc = (*static_cast<uintptr_t**>(entry))[EntryPathSlot];
		const char* path = Hook::CallClassMethod<const char*, void*>(pathFunc, entry);

		if (!path)
		{
			return 0;
		}

		std::string folder;

		SplitFolder(path, &folder, nullptr);

		return !folder.empty() && folder != "." && folder != "..";
	}

	int __fastcall ScanContentDevices(void* manager)
	{
		Hook::CallClassMethod<int, void*>(ScanDevicesFunc, manager);

		ScanningMods = true;

		int result = Hook::CallClassMethod<int, void*>(ScanDevicesFunc, manager);

		ScanningMods = false;

		return result;
	}

	unsigned char __cdecl IsForgeSkipped(void* forgeManager, void* name, void** device, const char** fileName)
	{
		if (Hook::CallClassMethod<unsigned char, void*, void*>(ForgeMountedFunc, forgeManager, name))
		{
			return 1;
		}

		std::string folder;

		if (!*device || !GetModFolder(Field<const char*>(*device, DevicePathOffset), &folder))
		{
			return 0;
		}

		const char* file = *fileName ? *fileName : "";

		if (MatchesModFile(file, ForgePrefix + folder))
		{
			return 0;
		}

		std::lock_guard<std::mutex> lock(RegistryMutex);

		AddWarning("Mods\\" + folder + "\\" + file + " skipped, a mod's forges are named " + ForgePrefix + folder + ".forge or " + ForgePrefix + folder + "_<anything>.forge");

		return 1;
	}

	void __declspec(naked) ForgeMountedStub()
	{
		__asm
		{
			mov eax, [ebp - 0x1C]
			push eax
			mov eax, [ebp + 8]
			push eax
			push dword ptr [esp + 12]
			push ecx
			call IsForgeSkipped
			add esp, 16
			ret 4
		}
	}

	void __cdecl CloseForgeSource(int source, int notPackageForge, uint32_t packageCount, void** device, const char* fileName)
	{
		std::string folder;
		void* dataAccess = *reinterpret_cast<void**>(DataAccessInstanceAddr);
		bool isModForge = *device && GetModFolder(Field<const char*>(*device, DevicePathOffset), &folder);

		if (isModForge)
		{
			void* bigFile = nullptr;
			void* sourcesLock = static_cast<char*>(dataAccess) + SourcesLockOffset;

			Hook::CallClassMethod<void, void*>(AdaptiveLockLockFunc, sourcesLock);

			for (char* entry : Field<SmallArray<char*>>(dataAccess, SourcesOffset))
			{
				if (Field<int>(entry, SourceIDOffset) == source)
				{
					bigFile = Field<void*>(entry, SourceBigFileOffset);

					break;
				}
			}

			Hook::CallClassMethod<void, void*>(AdaptiveLockUnlockFunc, sourcesLock);

			std::lock_guard<std::mutex> lock(ModForgesMutex);

			if (bigFile && std::none_of(ModForges.begin(), ModForges.end(), [&](const ModForge& forge) { return forge.Source == source; }))
			{
				uintptr_t addRefFunc = (*static_cast<uintptr_t**>(dataAccess))[AddRefAlternateSourceSlot];

				Hook::CallClassMethod<void, void*, int>(addRefFunc, dataAccess, source);

				ModForges.push_back({ source, bigFile, folder });
			}
		}

		uintptr_t closeFunc = (*static_cast<uintptr_t**>(dataAccess))[CloseAlternateSourceSlot];

		Hook::CallClassMethod<void, void*, int>(closeFunc, dataAccess, source);
	}

	void __declspec(naked) ForgeCloseStub()
	{
		__asm
		{
			push dword ptr [ebx + 0x0C]
			push dword ptr [ebx + 8]
			push dword ptr [ebp - 0x54]
			push dword ptr [ebp - 0x10]
			push dword ptr [ebp - 4]
			call CloseForgeSource
			add esp, 20
			jmp ForgeCloseJumpBack
		}
	}

	int GetFolderRank(const std::string& folder)
	{
		std::lock_guard<std::mutex> lock(RegistryMutex);

		for (auto& mod : Mods)
		{
			if (mod->Package && _stricmp(mod->Name.c_str(), folder.c_str()) == 0)
			{
				return mod->Valid ? (int)mod->Rank : -1;
			}
		}

		return 0;
	}

	std::mutex OverrideLogMutex;
	std::vector<uint64_t> OverrideLogged;

	void LogOverride(const std::string& folder, uint64_t key, const char* kind)
	{
		std::lock_guard<std::mutex> lock(OverrideLogMutex);

		if (std::find(OverrideLogged.begin(), OverrideLogged.end(), key) == OverrideLogged.end())
		{
			OverrideLogged.push_back(key);

			cp::Log("Mods\\%s overrides %s %llu", folder.c_str(), kind, key);
		}
	}

	int __fastcall CreateReadRequest(void* request, void*, void* bigFile, uint32_t keyLow, uint32_t keyHigh, uint32_t offsetLow, uint32_t offsetHigh, uint32_t size, uint32_t groupLow, uint32_t groupHigh, uint32_t flag)
	{
		using FindFileFn = unsigned char(__cdecl*)(void* bigFile, uint64_t key, uint32_t* offset, uint32_t* size);
		FindFileFn findFile = reinterpret_cast<FindFileFn>(BigFileFindFileFunc);

		uint64_t key = ((uint64_t)keyHigh << 32) | keyLow;
		void* modBigFile = nullptr;
		int bestRank = -1;
		uint32_t modOffset[2] = {};
		uint32_t modSize = 0;
		std::string folder;

		{
			std::lock_guard<std::mutex> lock(ModForgesMutex);

			for (const ModForge& forge : ModForges)
			{
				int rank = GetFolderRank(forge.Folder);
				uint32_t offset[2];
				uint32_t fileSize;

				if (rank > bestRank && Field<void*>(forge.BigFile, 0x30) && findFile(forge.BigFile, key, offset, &fileSize))
				{
					modBigFile = forge.BigFile;
					bestRank = rank;
					modOffset[0] = offset[0];
					modOffset[1] = offset[1];
					modSize = fileSize;
					folder = forge.Folder;
				}
			}
		}

		if (modBigFile && modBigFile != bigFile)
		{
			LogOverride(folder, key, "file");

			bigFile = modBigFile;

			if (offsetLow != 0xFFFFFFFF || offsetHigh != 0xFFFFFFFF)
			{
				offsetLow = modOffset[0];
				offsetHigh = modOffset[1];
				size = modSize;
			}
		}

		return Hook::CallClassMethod<int, void*, void*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>(CreateReadRequestFunc, request, bigFile, keyLow, keyHigh, offsetLow, offsetHigh, size, groupLow, groupHigh, flag);
	}

	int __fastcall FindAlternateSource(void* dataAccess, void*, int source, uint32_t keyLow, uint32_t keyHigh)
	{
		using FindFileFn = unsigned char(__cdecl*)(void* bigFile, uint64_t key, uint32_t* offset, uint32_t* size);
		FindFileFn findFile = reinterpret_cast<FindFileFn>(BigFileFindFileFunc);

		uint64_t key = ((uint64_t)keyHigh << 32) | keyLow;
		int modSource = -1;
		int bestRank = -1;

		{
			std::lock_guard<std::mutex> lock(ModForgesMutex);

			for (const ModForge& forge : ModForges)
			{
				int rank = GetFolderRank(forge.Folder);
				uint32_t offset[2];
				uint32_t size;

				if (rank > bestRank && Field<void*>(forge.BigFile, 0x30) && findFile(forge.BigFile, key, offset, &size))
				{
					modSource = forge.Source;
					bestRank = rank;
				}
			}
		}

		if (modSource != -1)
		{
			return modSource;
		}

		return Hook::CallClassMethod<int, void*, int, uint32_t, uint32_t>(FindAlternateSourceFunc, dataAccess, source, keyLow, keyHigh);
	}

	std::mutex EmbeddedMutex;
	uint64_t EmbeddedGroup = 0;
	std::vector<uint64_t> EmbeddedQueued;

	int __cdecl IsEmbeddedFileOverridden(uint32_t keyLow, uint32_t keyHigh, char* fastLoadManager)
	{
		using FindFileFn = unsigned char(__cdecl*)(void* bigFile, uint64_t key, uint32_t* offset, uint32_t* size);
		FindFileFn findFile = reinterpret_cast<FindFileFn>(BigFileFindFileFunc);

		uint64_t key = ((uint64_t)keyHigh << 32) | keyLow;
		int currentSource = Field<int>(fastLoadManager, FastLoadSourceOffset);
		int modSource = -1;
		int bestRank = -1;
		std::string folder;

		{
			std::lock_guard<std::mutex> lock(ModForgesMutex);

			for (const ModForge& forge : ModForges)
			{
				if (forge.Source == currentSource)
				{
					return 0;
				}

				int rank = GetFolderRank(forge.Folder);
				uint32_t offset[2];
				uint32_t size;

				if (rank > bestRank && Field<void*>(forge.BigFile, 0x30) && findFile(forge.BigFile, key, offset, &size))
				{
					modSource = forge.Source;
					bestRank = rank;
					folder = forge.Folder;
				}
			}
		}

		if (modSource == -1)
		{
			return 0;
		}

		uint64_t group = *reinterpret_cast<uint64_t*>(PrefetchGroupAddr);
		std::lock_guard<std::mutex> lock(EmbeddedMutex);

		if (group != EmbeddedGroup)
		{
			EmbeddedGroup = group;
			EmbeddedQueued.clear();
		}

		if (std::find(EmbeddedQueued.begin(), EmbeddedQueued.end(), key) == EmbeddedQueued.end())
		{
			void* dataAccess = *reinterpret_cast<void**>(DataAccessInstanceAddr);
			uintptr_t queueRead = (*static_cast<uintptr_t**>(dataAccess))[QueueReadSlot];
			uint32_t queue = Field<uint32_t>(fastLoadManager, FastLoadQueueOffset);

			Hook::CallClassMethod<char, void*, int, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, void*>(queueRead, dataAccess, modSource, keyLow, keyHigh, queue, (uint32_t)group, (uint32_t)(group >> 32), nullptr);

			EmbeddedQueued.push_back(key);
		}

		LogOverride(folder, key, "embedded file");

		return 1;
	}


	using PreloadPatchForgesFn = unsigned int(__cdecl*)();
	PreloadPatchForgesFn PreloadPatchForgesOriginal = nullptr;

	std::vector<std::unique_ptr<std::string>> EarlyDevicePaths;

	void MountModForge(void* dataAccess, const std::string& devicePath, const std::string& folder, const std::string& fileName)
	{
		struct SourcePath
		{
			const char* Path;
			uint8_t Flag;
		};

		EarlyDevicePaths.push_back(std::make_unique<std::string>(devicePath));

		SourcePath path = { EarlyDevicePaths.back()->c_str(), 0 };
		std::string sourceName = fileName.substr(4, fileName.size() - 10);
		int source = -1;

		uintptr_t setupFunc = (*static_cast<uintptr_t**>(dataAccess))[SetupAlternateSourceSlot];
		uintptr_t openFunc = (*static_cast<uintptr_t**>(dataAccess))[OpenAlternateSourceSlot];

		Hook::CallClassMethod<void, void*, SourcePath*, const char*, int, int, int*, int, int>(setupFunc, dataAccess, &path, sourceName.c_str(), 1, 1, &source, 0, 0);

		if (source == -1)
		{
			cp::LogWarning("Couldn't open Mods\\%s\\%s", folder.c_str(), fileName.c_str());

			return;
		}

		Hook::CallClassMethod<void, void*, int>(openFunc, dataAccess, source);

		void* bigFile = nullptr;
		void* sourcesLock = static_cast<char*>(dataAccess) + SourcesLockOffset;

		Hook::CallClassMethod<void, void*>(AdaptiveLockLockFunc, sourcesLock);

		for (char* entry : Field<SmallArray<char*>>(dataAccess, SourcesOffset))
		{
			if (Field<int>(entry, SourceIDOffset) == source)
			{
				bigFile = Field<void*>(entry, SourceBigFileOffset);

				break;
			}
		}

		Hook::CallClassMethod<void, void*>(AdaptiveLockUnlockFunc, sourcesLock);

		if (!bigFile)
		{
			return;
		}

		std::lock_guard<std::mutex> lock(ModForgesMutex);

		ModForges.push_back({ source, bigFile, folder });
	}

	unsigned int __cdecl PreloadPatchForges()
	{
		void* dataAccess = *reinterpret_cast<void**>(DataAccessInstanceAddr);
		char exePath[MAX_PATH];

		if (dataAccess && GetModuleFileNameA(nullptr, exePath, MAX_PATH))
		{
			std::string modsDirectory = exePath;

			modsDirectory = modsDirectory.substr(0, modsDirectory.find_last_of("\\/") + 1) + "Mods\\";

			WIN32_FIND_DATAA folderData;
			HANDLE folders = FindFirstFileA((modsDirectory + "*").c_str(), &folderData);

			if (folders != INVALID_HANDLE_VALUE)
			{
				do
				{
					std::string folder = folderData.cFileName;

					if (!(folderData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || folder == "." || folder == "..")
					{
						continue;
					}

					std::string devicePath = modsDirectory + folder + "\\";
					WIN32_FIND_DATAA fileData;
					HANDLE files = FindFirstFileA((devicePath + "*.forge").c_str(), &fileData);

					if (files == INVALID_HANDLE_VALUE)
					{
						continue;
					}

					do
					{
						if (!(fileData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && MatchesModFile(fileData.cFileName, ForgePrefix + folder))
						{
							MountModForge(dataAccess, devicePath, folder, fileData.cFileName);
						}
					}
					while (FindNextFileA(files, &fileData));

					FindClose(files);
				}
				while (FindNextFileA(folders, &folderData));

				FindClose(folders);
			}

			cp::Log("Opened %u mod forges", (unsigned)ModForges.size());
		}

		return PreloadPatchForgesOriginal();
	}

	void __declspec(naked) EmbeddedFileCheckStub()
	{
		__asm
		{
			test eax, eax
			jz SkipFile
			push edx
			push esi
			push edi
			push ebx
			call IsEmbeddedFileOverridden
			add esp, 12
			pop edx
			test eax, eax
			jnz SkipFile
			jmp EmbeddedFileLoadAddr

			SkipFile:
			jmp EmbeddedFileSkipAddr
		}
	}

	const char* __cdecl MatchSoundBank(const char* fileName, const char* subString, void* package)
	{
		if (!IsModPackage(package))
		{
			return strstr(fileName, subString);
		}

		ModInfo* info = static_cast<ModPackage*>(package)->Info;

		if (!info || !info->Valid)
		{
			return nullptr;
		}

		return MatchesModFile(fileName, SoundBankPrefix + info->Name) ? fileName : nullptr;
	}

	char* __cdecl FormatSoundBankPath(const char* format, uint32_t packageID, const char* fileName, void* package)
	{
		StringFormatFn stringFormat = reinterpret_cast<StringFormatFn>(StringFormatFunc);

		if (!IsModPackage(package))
		{
			return stringFormat(format, packageID, fileName);
		}

		std::string folder;
		void* device = Field<void*>(package, DeviceOffset);

		if (!device || !GetModFolder(Field<const char*>(device, DevicePathOffset), &folder))
		{
			ModInfo* info = static_cast<ModPackage*>(package)->Info;

			folder = info ? info->Name : "";
		}

		return stringFormat("..\\..\\Mods\\%s\\%s", folder.c_str(), fileName);
	}

	void __declspec(naked) SoundBankMatchStub()
	{
		__asm
		{
			mov eax, [esp + 8]
			mov ecx, [esp + 4]
			push edi
			push eax
			push ecx
			call MatchSoundBank
			add esp, 12
			ret
		}
	}

	void __declspec(naked) SoundBankPathStub()
	{
		__asm
		{
			mov eax, [esp + 12]
			mov ecx, [esp + 8]
			mov edx, [esp + 4]
			push edi
			push eax
			push ecx
			push edx
			call FormatSoundBankPath
			add esp, 16
			ret
		}
	}

	std::string ReadString(CustomClasses::StreamReader& reader)
	{
		uint32_t length = reader.ReadU32();

		if (length == 0)
		{
			return {};
		}

		uint32_t kept = length < MaxStringLength ? length : MaxStringLength;
		std::string value(kept, '\0');

		reader.ReadBytes(value.data(), kept);
		reader.Skip(length - kept + 1);

		return value;
	}

	void __fastcall ModPackageFastLoad(ModPackage* package, void*, FastLoadSerializer* serializer)
	{
		CustomClasses::StreamReader reader(serializer);
		ModInfo loaded;
		uint16_t priority = 0;

		loaded.Name = ReadString(reader);
		reader.ReadBytes(&priority, sizeof(priority));
		loaded.Priority = priority;
		loaded.Author = ReadString(reader);
		loaded.Version = ReadString(reader);
		loaded.Description = ReadString(reader);
		loaded.Changelog = ReadString(reader);

		Field<uint32_t>(package, InstallModeOffset) = reader.ReadU32();

		SmallArray<void*>* holders = &Field<SmallArray<void*>>(package, AddonHoldersOffset);
		void* holdersProperty = *reinterpret_cast<void**>(AddonHoldersPropertyAddr);
		uint32_t oldCount = holders->GetSize();
		uint32_t count = Hook::CallClassMethod<uint32_t, FastLoadSerializer*, SmallArray<void*>*, void*, int, int, void*>(SerializeDynArrayExplicitSetFunc, serializer, holders, holdersProperty, 4, 4, GetDefaultAllocator());

		if (oldCount < count)
		{
			memset(holders->GetData() + oldCount, 0, (count - oldCount) * sizeof(void*));
		}

		for (uint32_t i = 0; i < count; i++)
		{
			Hook::CallClassMethod<void, FastLoadSerializer*, void**, void*>(SerializeObjectPropertyFunc, serializer, &(*holders)[i], holdersProperty);
		}

		if (serializer->m_CurrentDataPtr + 11 > serializer->m_BufferEnd)
		{
			Hook::CallClassMethod<void, FastLoadSerializer*>(ReadFromStreamFunc, serializer);
		}

		Hook::CallClassMethod<void, FastLoadSerializer*, unsigned int, void*, void*>(SerializePropertyUnsafeFunc, serializer, WorldClassID, &Field<uint8_t>(package, WorldOffset), *reinterpret_cast<void**>(WorldPropertyAddr));

		Field<uint8_t>(package, CompleteWorldOffset) = *serializer->m_CurrentDataPtr++;
		Field<uint8_t>(package, AffectsSaveGamesOffset) = *serializer->m_CurrentDataPtr++;

		package->Info = RegisterMod(package, std::move(loaded));

		Field<uint32_t>(package, PackageIDOffset) = package->Info->Valid ? package->Info->PackageID : RefusedPackageID;
	}

	ClassDescriptor* __fastcall ModPackageGetClassDescriptor(ModPackage*)
	{
		return &ModPackageDescriptor;
	}

	void* __fastcall ModPackageDestructor(ModPackage* package, void*, int flags)
	{
		if (package->Info)
		{
			UnregisterMod(package->Info);

			package->Info = nullptr;
		}

		return Hook::CallClassMethod<void*, ModPackage*, int>(ContentPackageDestructorFunc, package, flags);
	}

	void __cdecl ModPackageConstructor(void* object)
	{
		reinterpret_cast<void(__cdecl*)(void*)>(ContentPackageConstructorFunc)(object);

		ModPackage* package = static_cast<ModPackage*>(object);

		*reinterpret_cast<uintptr_t**>(package) = ModPackageVTable;
		package->Info = nullptr;
	}

	bool RegisterModPackageClass()
	{
		ModPackageVTable = CustomClasses::CreateVTable(ContentPackageVTableAddr, ContentPackageVTableSize);

		ModPackageVTable[0] = reinterpret_cast<uintptr_t>(&ModPackageDestructor);
		ModPackageVTable[2] = reinterpret_cast<uintptr_t>(&ModPackageFastLoad);
		ModPackageVTable[5] = reinterpret_cast<uintptr_t>(&ModPackageGetClassDescriptor);

		CustomClasses::InitClassDescriptor(&ModPackageDescriptor, "ModPackage", ContentPackageClassID, sizeof(ModPackage), CustomClasses::SeparateClassFlag, 4, &ModPackageConstructor);

		return CustomClasses::AddClass(&ModPackageDescriptor);
	}

	SmallArray<void*>* GetOutfitMappings()
	{
		char* manager = *reinterpret_cast<char**>(PlayerProgressionManagerInstanceAddr);

		return manager ? reinterpret_cast<SmallArray<void*>*>(manager + OutfitMappingArrayOffset) : nullptr;
	}

	SmallArray<Reference>* GetOutfitPageItems()
	{
		char* page = static_cast<char*>(ObjectManager::GetInstance()->GetPtrForID(OutfitPageID));

		return page ? reinterpret_cast<SmallArray<Reference>*>(page + PageItemsArrayOffset) : nullptr;
	}

	char __fastcall PPMAddonOnLoad(char* addon)
	{
		HandleContainer* builder = *reinterpret_cast<HandleContainer**>(addon + PPMAddonOverrideBuilderOffset);

		if (!builder->GetObjectID())
		{
			return 0;
		}

		return Hook::CallClassMethod<char, char*>(PPMAddonOnLoadFunc, addon);
	}

	void __fastcall AddonFastLoad(OutfitDLCAddon* addon, void*, FastLoadSerializer* serializer)
	{
		Hook::CallClassMethod<void, OutfitDLCAddon*, FastLoadSerializer*>(ContentAddonFastLoadFunc, addon, serializer);

		void* mappingProperty = *reinterpret_cast<void**>(OutfitMappingPropertyAddr);
		void* mappingClass = *reinterpret_cast<void**>(OutfitMappingClassAddr);
		void* itemsProperty = *reinterpret_cast<void**>(PageItemsPropertyAddr);
		void* allocator = GetDefaultAllocator();

		uint32_t mappingCount = Hook::CallClassMethod<uint32_t, FastLoadSerializer*, SmallArray<void*>*, void*, int, int, void*>(SerializeDynArrayExplicitSetFunc, serializer, &addon->OutfitMappings, mappingProperty, 4, 4, allocator);

		if (mappingCount > 0)
		{
			memset(addon->OutfitMappings.GetData(), 0, mappingCount * sizeof(void*));
		}

		for (uint32_t i = 0; i < mappingCount; i++)
		{
			Hook::CallClassMethod<void, FastLoadSerializer*, void*, void**, void*>(SerializeObjectPointerFunc, serializer, mappingClass, &addon->OutfitMappings[i], mappingProperty);
		}

		uint32_t itemCount = Hook::CallClassMethod<uint32_t, FastLoadSerializer*, SmallArray<Reference>*, void*>(SerializeReferenceArrayFunc, serializer, &addon->PageItems, itemsProperty);

		for (uint32_t i = 0; i < itemCount; i++)
		{
			Hook::CallClassMethod<void, FastLoadSerializer*, unsigned int, HandleContainer**, void*>(SerializeReferenceFunc, serializer, UIInventoryInfoClassID, &addon->PageItems[i].m_HandleContainer, itemsProperty);
		}
	}

	void __fastcall AddonOnInstall(OutfitDLCAddon* addon)
	{
		if (addon->Installed)
		{
			return;
		}

		SmallArray<void*>* mappings = GetOutfitMappings();
		SmallArray<Reference>* pageItems = GetOutfitPageItems();

		if (!mappings || !pageItems)
		{
			cp::LogError("Failed to install an outfit addon. PlayerProgressionManager %p, outfit page items %p", mappings, pageItems);

			return;
		}

		for (void* mapping : addon->OutfitMappings)
		{
			mappings->Add(mapping);
		}

		for (Reference item : addon->PageItems)
		{
			_InterlockedIncrement(reinterpret_cast<volatile long*>(&item.m_HandleContainer->m_HardRefCount));

			pageItems->Add(item);
		}

		addon->Installed = true;

		cp::Log("Installed %d outfit addons.", addon->OutfitMappings.GetSize());
	}

	void __fastcall AddonOnUninstall(OutfitDLCAddon* addon)
	{
		if (!addon->Installed)
		{
			return;
		}

		SmallArray<void*>* mappings = GetOutfitMappings();
		SmallArray<Reference>* pageItems = GetOutfitPageItems();

		if (mappings)
		{
			for (void* mapping : addon->OutfitMappings)
			{
				mappings->Remove(mapping);
			}
		}

		if (pageItems)
		{
			for (Reference item : addon->PageItems)
			{
				pageItems->Remove(item);
			}
		}

		addon->Installed = false;
	}

	void __fastcall AddonDoNothing(OutfitDLCAddon*)
	{
	}

	ClassDescriptor* __fastcall AddonGetClassDescriptor(OutfitDLCAddon*)
	{
		return &AddonDescriptor;
	}

	void* __fastcall AddonDestructor(OutfitDLCAddon* addon, void*, int flags)
	{
		return Hook::CallClassMethod<void*, OutfitDLCAddon*, int>(CustomClasses::ManagedObjectDestructorAddr, addon, flags);
	}

	void __cdecl AddonConstructor(void* object)
	{
		OutfitDLCAddon* addon = static_cast<OutfitDLCAddon*>(object);

		memset(addon, 0, sizeof(OutfitDLCAddon));

		addon->VTable = AddonVTable;
		addon->Holder = HandleContainer::GetInvalidHandle();
	}

	bool RegisterAddonClass()
	{
		AddonVTable = new uintptr_t[AddonVTableSize];

		memcpy(AddonVTable, reinterpret_cast<void*>(CustomClasses::ManagedObjectVTableAddr), CustomClasses::ManagedObjectVTableSize * sizeof(uintptr_t));

		AddonVTable[0] = reinterpret_cast<uintptr_t>(&AddonDestructor);
		AddonVTable[2] = reinterpret_cast<uintptr_t>(&AddonFastLoad);
		AddonVTable[5] = reinterpret_cast<uintptr_t>(&AddonGetClassDescriptor);
		AddonVTable[OnLoadSlot] = reinterpret_cast<uintptr_t>(&AddonDoNothing);
		AddonVTable[OnInstallSlot] = reinterpret_cast<uintptr_t>(&AddonOnInstall);
		AddonVTable[OnUninstallSlot] = reinterpret_cast<uintptr_t>(&AddonOnUninstall);
		AddonVTable[OnUnloadSlot] = reinterpret_cast<uintptr_t>(&AddonDoNothing);

		CustomClasses::InitClassDescriptor(&AddonDescriptor, "OutfitDLCAddon", ContentAddonClassID, sizeof(OutfitDLCAddon), CustomClasses::SeparateClassFlag, 4, &AddonConstructor);

		return CustomClasses::AddClass(&AddonDescriptor);
	}

	struct ModRow
	{
		std::string Name;
		std::string Author;
		std::string Version;
		std::string Description;
		std::string Changelog;
		std::string Error;
		uint16_t Priority;
		uint32_t Rank;
		bool Loaded;
		bool Valid;
	};

	int SelectedMod = -1;

	void __cdecl RenderPanel(void*)
	{
		std::vector<ModRow> rows;
		std::vector<std::string> warnings;

		{
			std::lock_guard<std::mutex> lock(RegistryMutex);

			for (auto& mod : Mods)
			{
				rows.push_back({ mod->Name, mod->Author, mod->Version, mod->Description, mod->Changelog, mod->Error, mod->Priority, mod->Rank, mod->Package != nullptr, mod->Valid });
			}

			warnings = Warnings;
		}

		std::stable_sort(rows.begin(), rows.end(), [](const ModRow& a, const ModRow& b)
		{
			bool aActive = a.Loaded && a.Valid;
			bool bActive = b.Loaded && b.Valid;

			if (aActive != bActive)
			{
				return aActive;
			}

			return aActive && a.Rank < b.Rank;
		});

		ImGui::SeparatorText("Mods");

		if (rows.empty())
		{
			ImGui::TextDisabled("No mods loaded. Mods go in Mods\\<ModName>\\ next to the game's exe.");
		}
		else if (ImGui::BeginTable("##Mods", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit))
		{
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Version");
			ImGui::TableSetupColumn("Author");
			ImGui::TableSetupColumn("Priority");
			ImGui::TableHeadersRow();

			for (int i = 0; i < (int)rows.size(); i++)
			{
				const ModRow& row = rows[i];

				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::PushID(i);

				bool dimmed = !row.Valid || !row.Loaded;

				if (!row.Valid)
				{
					ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.9f, 0.35f, 0.3f, 1.0f));
				}
				else if (!row.Loaded)
				{
					ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
				}

				if (ImGui::Selectable(row.Name.empty() ? "(no name)" : row.Name.c_str(), SelectedMod == i, ImGuiSelectableFlags_SpanAllColumns))
				{
					SelectedMod = SelectedMod == i ? -1 : i;
				}

				ImGui::TableNextColumn();
				ImGui::TextUnformatted(row.Version.c_str());
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(row.Author.c_str());
				ImGui::TableNextColumn();
				ImGui::Text("%u", row.Priority);

				if (dimmed)
				{
					ImGui::PopStyleColor();
				}

				ImGui::PopID();
			}

			ImGui::EndTable();
		}

		if (SelectedMod >= 0 && SelectedMod < (int)rows.size())
		{
			const ModRow& row = rows[SelectedMod];

			ImGui::SeparatorText(row.Name.c_str());

			if (!row.Error.empty())
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.9f, 0.35f, 0.3f, 1.0f));
				ImGui::TextWrapped("%s", row.Error.c_str());
				ImGui::PopStyleColor();
			}
			else if (!row.Loaded)
			{
				ImGui::TextDisabled("Unloaded");
			}

			if (!row.Description.empty())
			{
				ImGui::TextWrapped("%s", row.Description.c_str());
			}

			if (!row.Changelog.empty())
			{
				ImGui::Spacing();
				ImGui::TextDisabled("Changelog");
				ImGui::TextWrapped("%s", row.Changelog.c_str());
			}
		}

		if (!warnings.empty())
		{
			ImGui::SeparatorText("Warnings");

			for (const std::string& warning : warnings)
			{
				ImGui::TextWrapped("%s", warning.c_str());
			}
		}
	}
}

bool ModuleLoad()
{
	if (!RegisterModPackageClass())
	{
		cp::LogError("Couldn't register ModPackage");

		return false;
	}

	if (!RegisterAddonClass())
	{
		cp::LogError("Couldn't register OutfitDLCAddon");

		return false;
	}

	if (!cp::Patch::Bytes(CollapseCollectionsCallAddr, { 0xE8, 0x07, 0xFE, 0xFF, 0xFF }, { 0x90, 0x90, 0x90, 0x90, 0x90 }))
	{
		return false;
	}

	uintptr_t originalOnLoad = PPMAddonOnLoadFunc;
	uintptr_t replacementOnLoad = reinterpret_cast<uintptr_t>(&PPMAddonOnLoad);

	if (!cp::Api->PatchBytes(cp::Self, PPMAddonOnLoadSlotAddr, &originalOnLoad, &replacementOnLoad, sizeof(replacementOnLoad)))
	{
		return false;
	}

	if (!cp::Patch::Jump(PackageCheckAddr, 6, &PackageCheckStub, { 0x85, 0x87, 0x30, 0x02, 0x00, 0x00 }))
	{
		return false;
	}

	if (!cp::Patch::Jump(PackageBitFunc, 5, &PackageSortKeyStub, { 0x8B, 0x49, 0x08, 0x49, 0xB8 }))
	{
		return false;
	}

	for (uintptr_t address : PackageMaskCallAddrs)
	{
		if (!cp::Patch::Call(address, &PackageMaskBitStub))
		{
			return false;
		}
	}

	if (!cp::Patch::Call(FreedomCryFolderCallAddr, &FindFolder))
	{
		return false;
	}

	FindEntriesOriginal = cp::Patch::Call(FindEntriesCallAddr, &FindEntries);
	IsDirectoryOriginal = cp::Patch::Call(IsDirectoryCallAddr, &IsDeviceFolder);

	if (!FindEntriesOriginal || !IsDirectoryOriginal)
	{
		return false;
	}

	if (!cp::Patch::Jump(ScanDevicesJumpAddr, 5, &ScanContentDevices, { 0xE9, 0x6C, 0xF3, 0xD3, 0xFF }))
	{
		return false;
	}

	if (!cp::Patch::Call(ForgeMountedCallAddr, &ForgeMountedStub)
		|| !cp::Patch::Call(SoundBankMatchCallAddr, &SoundBankMatchStub)
		|| !cp::Patch::Call(SoundBankPathCallAddr, &SoundBankPathStub))
	{
		return false;
	}

	if (!cp::Patch::Jump(ForgeCloseAddr, ForgeCloseSize, &ForgeCloseStub, { 0x8B, 0x0D, 0x68, 0x92, 0xDD, 0x04, 0x8B, 0x11, 0x8B, 0x45, 0xFC, 0x8B, 0x52, 0x5C, 0x50, 0xFF, 0xD2 }))
	{
		return false;
	}

	for (uintptr_t address : CreateReadRequestCallAddrs)
	{
		if (!cp::Patch::Call(address, &CreateReadRequest))
		{
			return false;
		}
	}

	if (!cp::Patch::Jump(EmbeddedFileCheckAddr, EmbeddedFileCheckSize, &EmbeddedFileCheckStub, { 0x85, 0xC0, 0x0F, 0x84, 0x79, 0xFF, 0xFF, 0xFF }))
	{
		return false;
	}

	uintptr_t originalFindSource = FindAlternateSourceFunc;
	uintptr_t replacementFindSource = reinterpret_cast<uintptr_t>(&FindAlternateSource);

	if (!cp::Api->PatchBytes(cp::Self, FindAlternateSourceSlotAddr, &originalFindSource, &replacementFindSource, sizeof(replacementFindSource)))
	{
		return false;
	}

	PreloadPatchForgesOriginal = cp::Patch::Call(PreloadPatchForgesCallAddr, &PreloadPatchForges);

	if (!PreloadPatchForgesOriginal)
	{
		return false;
	}

	cp::Gui::AddPanel("Mods", RenderPanel);

	cp::Log("Installed");

	return true;
}
