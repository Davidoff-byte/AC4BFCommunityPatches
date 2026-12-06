// Custom XPBD cloth solver, fully vibe-coded and not really good. Still in development.
//
// The stock ClothLODInstance simulation (scimitar::ClothLODInstance::UpdateSpuCommon, 0x53BB90, slot 18 of the
// ClothLODInstance vtable at 0x1E4E760) runs one Verlet step per frame that was authored for 30 FPS, so character cloth
// behaves differently at every frame rate. The slot is replaced with an XPBD solver: fixed-rate substeps, distance
// constraints with compliance, the stock hard max-stretch tethers, a framerate independent pull towards the animated
// pose, ragdoll capsule collisions and per-triangle aerodynamic drag in the game's wind. The stock bone matrix,
// skinning, teleport and sub-mesh (vertex buffer) steps are kept.
//
// Per-cloth tuning is read from CommunityPatches\config\ClothSolver_Cloth.ini ([Default] plus [SoftBody_<object id>]
// overrides), written with the defaults on first run and reloaded when it changes while the game runs.

#include <CommunityPatches/Module.h>
#include <Windows.h>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

CP_MODULE("ClothSolver", "0.1.0", CP_CATEGORY_GRAPHICS, "Custom XPBD cloth solver: substepped, framerate independent, with body collisions and wind drag")

namespace
{
	// ClothLODInstance vtable 0x1E4E760: slot 17 prepare (teleport handling), 18 UpdateSpuCommon(dt, passes),
	// 20 UpdateSubMesh (writes the visual vertex buffer)
	constexpr uintptr_t UpdateSpuCommonSlotAddr = 0x1E4E7A8;
	constexpr uintptr_t OriginalUpdateSpuCommonAddr = 0x53BB90;
	constexpr uintptr_t RecomputeBoneMatricesAddr = 0x53B2A0;
	constexpr uintptr_t ComputeVerticesSkinningAddr = 0x5379F0;

	// ClothLODInstance::ComputeSkinningBlendFactor(dt): updates the pull towards the animated pose (+0x80) from the
	// entity's linear/angular velocity, the current action's cloth factor and LOD blending. Normally called by
	// MoveVertices, which the custom solver replaces.
	constexpr uintptr_t ComputeSkinningBlendFactorAddr = 0x530730;

	// scimitar::ManagedObject::GetObjectID
	constexpr uintptr_t GetObjectIDAddr = 0x9F0B50;

	constexpr int PrepareSlot = 17;
	constexpr int UpdateSubMeshSlot = 20;

	// ClothLODInstance (PC layout, PS3 SoftBodyLODInstance + 8 from 0x60 on)
	constexpr int LODOffset = 0x04;
	constexpr int PositionsOffset = 0x0C;
	constexpr int VertexCountOffset = 0x12;
	constexpr int OldPositionsOffset = 0x14;
	constexpr int FlagsOffset = 0x34;
	constexpr int SphereRadiusOffset = 0x3C;
	constexpr int ConstraintsOffset = 0x4C;
	constexpr int ConstraintCountOffset = 0x52;
	constexpr int ContextOffset = 0x54;
	constexpr int SoftBodyInstanceOffset = 0x5C;
	constexpr int BlendFactorOffset = 0x80;
	constexpr int SkinnedPositionsOffset = 0x9C;

	// SoftBodyLOD / ClothLOD (same layout as PS3)
	constexpr int LODRestPositionsOffset = 0x08;
	constexpr int LODRestPositionCountOffset = 0x0E;
	constexpr int LODIndicesOffset = 0x30;
	constexpr int LODIndexCountOffset = 0x36;
	constexpr int LODSkinFactorsOffset = 0x78;
	constexpr int LODSkinFactorCountOffset = 0x7E;

	// SoftBodyContext / ClothContext
	constexpr int ContextWindOffset = 0x90;
	constexpr int ContextGravityOffset = 0xA0;
	constexpr int ContextEntityScaleOffset = 0xC0;
	constexpr int ContextSettingsOffset = 0xC4;
	constexpr int ContextTeleportedOffset = 0xFA;
	constexpr int ContextCameraCutOffset = 0xFB;
	constexpr int ContextTranslationOffset = 0x120;
	constexpr int ContextDisplacementOffset = 0x130;
	constexpr int ContextSkeletonStateOffset = 0x150;
	constexpr int ContextRagdollOffset = 0x154;
	constexpr int ContextUpwardVelocityOffset = 0x160;

	// SoftBodySettings: max stretch ratio of the hard constraints (squared by the game)
	constexpr int StockMaxStretchOffset = 0x2C;

	// SoftBodySettings/ClothSettings as read by ClothLODInstance::MoveVertices
	constexpr int StockWeightFactorOffset = 0x18;
	constexpr int StockAirFrictionOffset = 0x1C;
	constexpr int StockUpwardVelocityFactorOffset = 0x60;
	constexpr int StockMaxAdjustedWeightFactorOffset = 0x64;

	// LiteRagdollInstance: external capsule instance pointers, then the capsule instances (48 bytes each)
	constexpr int RagdollExternalCapsulesOffset = 0x10;
	constexpr int RagdollExternalCapsuleCountOffset = 0x16;
	constexpr int RagdollCapsulesOffset = 0x18;
	constexpr int RagdollCapsuleCountOffset = 0x1E;
	constexpr int CapsuleInstanceSize = 0x30;
	constexpr int CapsuleDefinitionOffset = 0x20;
	constexpr int CapsuleRadiusOffset = 0x48;

	// SoftBody: m_LocalSimulation (+0x1D, read by SoftBodyComponent::UpdateGraphic)
	constexpr int SoftBodyLocalSimulationOffset = 0x1D;

	constexpr BYTE VertexPinnedFlag = 1;
	constexpr BYTE VertexCollidesFlag = 2;

	constexpr float ReferenceFrameRate = 30.0f;
	constexpr float Epsilon = 1e-6f;

	using UpdateSpuCommonFunc = int(__thiscall*)(BYTE* instance, float dt, unsigned int passes);
	using RecomputeBoneMatricesFunc = void(__thiscall*)(BYTE* instance, DWORD skeletonState, float entityScale);
	using InstanceFunc = int(__thiscall*)(BYTE* instance);
	using ComputeSkinningBlendFactorFunc = float(__thiscall*)(BYTE* instance, float dt);
	using GetObjectIDFunc = uint64_t(__thiscall*)(void* object);

	struct Settings
	{
		bool Enabled = false;
		bool LogInit = true;
		bool DebugTiming = false;
	} SolverSettings;

	struct SoftBodyConstraint
	{
		WORD A;
		WORD B;
		float SquareRestLength;
		WORD Contractibility;
		BYTE HardFlags;
		BYTE Pad;
	};

	struct Vector3
	{
		float X;
		float Y;
		float Z;
	};

	Vector3 Make(float x, float y, float z)
	{
		Vector3 result = { x, y, z };

		return result;
	}

	Vector3 Load(const float* v)
	{
		return Make(v[0], v[1], v[2]);
	}

	void Store(float* destination, const Vector3& v)
	{
		destination[0] = v.X;
		destination[1] = v.Y;
		destination[2] = v.Z;
	}

	Vector3 Add(const Vector3& a, const Vector3& b)
	{
		return Make(a.X + b.X, a.Y + b.Y, a.Z + b.Z);
	}

	Vector3 Sub(const Vector3& a, const Vector3& b)
	{
		return Make(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
	}

	Vector3 Scale(const Vector3& a, float s)
	{
		return Make(a.X * s, a.Y * s, a.Z * s);
	}

	float Dot(const Vector3& a, const Vector3& b)
	{
		return a.X * b.X + a.Y * b.Y + a.Z * b.Z;
	}

	Vector3 Cross(const Vector3& a, const Vector3& b)
	{
		return Make(a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X);
	}

	float Length(const Vector3& a)
	{
		return sqrtf(Dot(a, a));
	}

	Vector3 Lerp(const Vector3& a, const Vector3& b, float t)
	{
		return Add(a, Scale(Sub(b, a), t));
	}

	bool IsFinite(const Vector3& a)
	{
		return std::isfinite(a.X) && std::isfinite(a.Y) && std::isfinite(a.Z);
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Tuning file reader: sections and keys are case insensitive, ; and # start comment lines
	// -----------------------------------------------------------------------------------------------------------------

	std::string ToLower(std::string text)
	{
		for (char& c : text)
		{
			c = (char)tolower((unsigned char)c);
		}

		return text;
	}

	std::string Trim(const std::string& text)
	{
		size_t begin = text.find_first_not_of(" \t\r\n");

		if (begin == std::string::npos)
		{
			return std::string();
		}

		size_t end = text.find_last_not_of(" \t\r\n");

		return text.substr(begin, end - begin + 1);
	}

	struct IniFile
	{
		// Lower case section name -> lower case key -> value. Names keeps the section names as written.
		std::map<std::string, std::map<std::string, std::string>> Sections;
		std::vector<std::string> Names;

		bool Load(const std::filesystem::path& path)
		{
			std::ifstream file(path, std::ios::binary);

			if (!file)
			{
				return false;
			}

			std::stringstream contents;
			contents << file.rdbuf();

			std::string text = contents.str();

			// UTF-8 BOM
			if (text.size() >= 3 && (BYTE)text[0] == 0xEF && (BYTE)text[1] == 0xBB && (BYTE)text[2] == 0xBF)
			{
				text.erase(0, 3);
			}

			std::istringstream lines(text);
			std::string line;
			std::string section;

			while (std::getline(lines, line))
			{
				line = Trim(line);

				if (line.empty() || line[0] == ';' || line[0] == '#')
				{
					continue;
				}

				if (line[0] == '[')
				{
					size_t close = line.find(']');

					if (close != std::string::npos)
					{
						std::string name = Trim(line.substr(1, close - 1));

						section = ToLower(name);

						if (Sections.find(section) == Sections.end())
						{
							Sections[section];
							Names.push_back(name);
						}
					}

					continue;
				}

				size_t equals = line.find('=');

				if (equals == std::string::npos)
				{
					continue;
				}

				Sections[section][ToLower(Trim(line.substr(0, equals)))] = Trim(line.substr(equals + 1));
			}

			return true;
		}

		const std::string* Find(const std::string& section, const char* key) const
		{
			auto foundSection = Sections.find(ToLower(section));

			if (foundSection == Sections.end())
			{
				return nullptr;
			}

			auto foundKey = foundSection->second.find(ToLower(key));

			if (foundKey == foundSection->second.end() || foundKey->second.empty())
			{
				return nullptr;
			}

			return &foundKey->second;
		}

		bool ReadBoolean(const std::string& section, const char* key, bool defaultValue) const
		{
			const std::string* value = Find(section, key);

			if (!value)
			{
				return defaultValue;
			}

			if (value->size() == 1)
			{
				return (*value)[0] != '0';
			}

			return ToLower(*value) != "false";
		}

		int ReadInteger(const std::string& section, const char* key, int defaultValue) const
		{
			const std::string* value = Find(section, key);

			if (!value)
			{
				return defaultValue;
			}

			bool hex = value->size() > 2 && (*value)[0] == '0' && ((*value)[1] == 'x' || (*value)[1] == 'X');

			return (int)strtol(value->c_str(), nullptr, hex ? 16 : 10);
		}

		float ReadFloat(const std::string& section, const char* key, float defaultValue) const
		{
			const std::string* value = Find(section, key);

			if (!value)
			{
				return defaultValue;
			}

			return (float)atof(value->c_str());
		}
	};

	// -----------------------------------------------------------------------------------------------------------------
	// Per-cloth parameters (config\ClothSolver_Cloth.ini)
	// -----------------------------------------------------------------------------------------------------------------

	struct ClothParameters
	{
		bool Enabled = true;
		float SubstepRate = 240.0f;
		int MaxSubsteps = 16;
		int Iterations = 1;
		float StretchCompliance = 0.0f;
		float CompressionCompliance = 0.0001f;
		float Damping = 0.0f;
		float StockDamping = 1.0f;
		float Inertia = 1.0f;
		float AnimationFollow = 1.0f;
		float GravityScale = 1.0f;
		float Density = 0.4f;
		float Drag = 0.3f;
		float TangentialDrag = 0.02f;
		float WindScale = 1.0f;
		float Thickness = 0.01f;
		float Friction = 0.3f;
		float MaxSpeed = 40.0f;
		float MaxDepenetrationSpeed = 1.0f;
		bool SelfCollision = false;
		bool ClothCollision = false;
	};

	std::filesystem::path ParametersFilePath;
	SRWLOCK ParametersLock = SRWLOCK_INIT;
	ClothParameters DefaultParameters;
	std::unordered_map<uint64_t, ClothParameters> SoftBodyParameters;
	volatile LONG ParametersGeneration = 1;
	FILETIME ParametersFileTime = {};
	ULONGLONG LastParametersCheck = 0;

	const char* DefaultParametersFile =
		"; Custom cloth solver settings.\r\n"
		"; [Default] applies to every cloth. A [SoftBody_<id>] section (decimal or 0x hex object ID of the SoftBody file)\r\n"
		"; overrides it for one cloth; keys it leaves out are taken from [Default]. Changes are picked up while the game runs.\r\n"
		";\r\n"
		"; Enabled                 use the custom solver for this cloth (0 = stock solver)\r\n"
		"; SubstepRate             fixed simulation steps per second, the motion is the same at any framerate\r\n"
		";                         (SubstepRate=30 with Iterations=3 matches the step structure of the stock solver)\r\n"
		"; MaxSubsteps             cap on steps per frame, time beyond it is dropped (very long frames run slower)\r\n"
		"; Iterations              constraint passes per step\r\n"
		"; StretchCompliance       0 = inextensible, larger = stretchier (XPBD compliance, m/N)\r\n"
		"; CompressionCompliance   resistance to compression beyond the authored contractibility\r\n"
		"; Damping                 extra velocity damping per second, on top of StockDamping\r\n"
		"; StockDamping            scale on the cloth asset's own air friction\r\n"
		"; Inertia                 scale on how much a locally simulated cloth trails behind the character's motion\r\n"
		"; AnimationFollow         scale on the authored pull towards the animated pose\r\n"
		"; GravityScale            scale on the game's cloth gravity\r\n"
		"; Density                 cloth mass per square metre (kg/m2), relative to the aerodynamic forces\r\n"
		"; Drag                    pressure drag against the cloth surface (0.5 * air density * drag coefficient)\r\n"
		"; TangentialDrag          skin friction drag along the surface\r\n"
		"; WindScale               scale on the game's wind\r\n"
		"; Thickness               added to the collision radius of every vertex (m)\r\n"
		"; Friction                0-1, friction against the body capsules\r\n"
		"; MaxSpeed                velocity clamp (m/s), safety against explosions\r\n"
		"; MaxDepenetrationSpeed   how fast (m/s, on top of the body's own motion) a vertex pushed out of a body capsule may fly off\r\n"
		"; SelfCollision           cloth against itself (not implemented yet)\r\n"
		"; ClothCollision          cloth against other cloths (not implemented yet)\r\n"
		"\r\n"
		"[Default]\r\n"
		"Enabled=1\r\n"
		"SubstepRate=240\r\n"
		"MaxSubsteps=16\r\n"
		"Iterations=1\r\n"
		"StretchCompliance=0\r\n"
		"CompressionCompliance=0.0001\r\n"
		"Damping=0\r\n"
		"StockDamping=1.0\r\n"
		"Inertia=1.0\r\n"
		"AnimationFollow=1.0\r\n"
		"GravityScale=1.0\r\n"
		"Density=0.4\r\n"
		"Drag=0.3\r\n"
		"TangentialDrag=0.02\r\n"
		"WindScale=1.0\r\n"
		"Thickness=0.01\r\n"
		"Friction=0.3\r\n"
		"MaxSpeed=40\r\n"
		"MaxDepenetrationSpeed=1.0\r\n"
		"SelfCollision=0\r\n"
		"ClothCollision=0\r\n"
		"\r\n"
		"; Example override:\r\n"
		"; [SoftBody_12345678901]\r\n"
		"; Damping=2.0\r\n";

	ClothParameters ReadParameters(const IniFile& reader, const std::string& section, const ClothParameters& defaults)
	{
		ClothParameters parameters;

		parameters.Enabled = reader.ReadBoolean(section, "Enabled", defaults.Enabled);
		parameters.SubstepRate = reader.ReadFloat(section, "SubstepRate", defaults.SubstepRate);
		parameters.MaxSubsteps = reader.ReadInteger(section, "MaxSubsteps", defaults.MaxSubsteps);
		parameters.Iterations = reader.ReadInteger(section, "Iterations", defaults.Iterations);
		parameters.StretchCompliance = reader.ReadFloat(section, "StretchCompliance", defaults.StretchCompliance);
		parameters.CompressionCompliance = reader.ReadFloat(section, "CompressionCompliance", defaults.CompressionCompliance);
		parameters.Damping = reader.ReadFloat(section, "Damping", defaults.Damping);
		parameters.StockDamping = reader.ReadFloat(section, "StockDamping", defaults.StockDamping);
		parameters.Inertia = reader.ReadFloat(section, "Inertia", defaults.Inertia);
		parameters.AnimationFollow = reader.ReadFloat(section, "AnimationFollow", defaults.AnimationFollow);
		parameters.GravityScale = reader.ReadFloat(section, "GravityScale", defaults.GravityScale);
		parameters.Density = reader.ReadFloat(section, "Density", defaults.Density);
		parameters.Drag = reader.ReadFloat(section, "Drag", defaults.Drag);
		parameters.TangentialDrag = reader.ReadFloat(section, "TangentialDrag", defaults.TangentialDrag);
		parameters.WindScale = reader.ReadFloat(section, "WindScale", defaults.WindScale);
		parameters.Thickness = reader.ReadFloat(section, "Thickness", defaults.Thickness);
		parameters.Friction = reader.ReadFloat(section, "Friction", defaults.Friction);
		parameters.MaxSpeed = reader.ReadFloat(section, "MaxSpeed", defaults.MaxSpeed);
		parameters.MaxDepenetrationSpeed = reader.ReadFloat(section, "MaxDepenetrationSpeed", defaults.MaxDepenetrationSpeed);
		parameters.SelfCollision = reader.ReadBoolean(section, "SelfCollision", defaults.SelfCollision);
		parameters.ClothCollision = reader.ReadBoolean(section, "ClothCollision", defaults.ClothCollision);

		if (parameters.SubstepRate < ReferenceFrameRate)
		{
			parameters.SubstepRate = ReferenceFrameRate;
		}

		if (parameters.MaxSubsteps < 1)
		{
			parameters.MaxSubsteps = 1;
		}

		if (parameters.Iterations < 1)
		{
			parameters.Iterations = 1;
		}

		if (parameters.Iterations > 16)
		{
			parameters.Iterations = 16;
		}

		if (parameters.Density < 0.01f)
		{
			parameters.Density = 0.01f;
		}

		return parameters;
	}

	void LoadParametersFile()
	{
		const std::filesystem::path& path = ParametersFilePath;

		if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);

			if (file != INVALID_HANDLE_VALUE)
			{
				DWORD written = 0;

				WriteFile(file, DefaultParametersFile, (DWORD)strlen(DefaultParametersFile), &written, NULL);
				CloseHandle(file);
			}
		}

		WIN32_FILE_ATTRIBUTE_DATA attributes = {};

		if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes))
		{
			return;
		}

		IniFile reader;

		if (!reader.Load(path))
		{
			return;
		}

		ClothParameters defaults = ReadParameters(reader, "Default", ClothParameters());
		std::unordered_map<uint64_t, ClothParameters> overrides;

		for (const std::string& name : reader.Names)
		{
			if (name.compare(0, 9, "SoftBody_") != 0)
			{
				continue;
			}

			uint64_t id = strtoull(name.c_str() + 9, nullptr, 0);

			if (id == 0)
			{
				continue;
			}

			overrides[id] = ReadParameters(reader, name, defaults);
		}

		unsigned int overrideCount = (unsigned int)overrides.size();

		AcquireSRWLockExclusive(&ParametersLock);
		DefaultParameters = defaults;
		SoftBodyParameters.swap(overrides);
		ParametersFileTime = attributes.ftLastWriteTime;
		ReleaseSRWLockExclusive(&ParametersLock);

		InterlockedIncrement(&ParametersGeneration);

		cp::Log("Loaded %s (%u cloth overrides)", reinterpret_cast<const char*>(path.u8string().c_str()), overrideCount);
	}

	volatile LONG ParametersCheckBusy = 0;

	// Reloads the parameters file when it changed (or always when forced, from the GUI), checked at most twice a second
	// by one thread at a time
	void CheckParametersFile(bool force)
	{
		ULONGLONG now = GetTickCount64();

		if (!force && now - LastParametersCheck < 500)
		{
			return;
		}

		if (InterlockedCompareExchange(&ParametersCheckBusy, 1, 0) != 0)
		{
			return;
		}

		LastParametersCheck = now;

		if (force)
		{
			LoadParametersFile();
		}
		else
		{
			WIN32_FILE_ATTRIBUTE_DATA attributes = {};

			if (GetFileAttributesExW(ParametersFilePath.c_str(), GetFileExInfoStandard, &attributes))
			{
				if (CompareFileTime(&attributes.ftLastWriteTime, &ParametersFileTime) != 0)
				{
					LoadParametersFile();
				}
			}
		}

		InterlockedExchange(&ParametersCheckBusy, 0);
	}

	ClothParameters GetParameters(uint64_t softBodyID)
	{
		ClothParameters parameters;

		AcquireSRWLockShared(&ParametersLock);

		auto found = SoftBodyParameters.find(softBodyID);

		if (found != SoftBodyParameters.end())
		{
			parameters = found->second;
		}
		else
		{
			parameters = DefaultParameters;
		}

		ReleaseSRWLockShared(&ParametersLock);

		return parameters;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Per-instance solver state
	// -----------------------------------------------------------------------------------------------------------------

	struct Triangle
	{
		WORD Indices[3];
	};

	struct Capsule
	{
		Vector3 A;
		Vector3 B;
		float Radius;
	};

	struct InstanceState
	{
		BYTE* LOD = nullptr;
		int VertexCount = 0;
		uint64_t SoftBodyID = 0;
		bool LocalSimulation = false;
		LONG Generation = 0;
		ClothParameters Parameters;
		bool Initialized = false;
		ULONGLONG LastUsed = 0;

		// Simulated time already past the last fixed step (always below one step)
		float Accumulator = 0.0f;
		Vector3 PreviousTranslation = {};
		std::vector<Vector3> Positions;
		std::vector<Vector3> PreviousPositions;
		std::vector<Vector3> Velocities;
		std::vector<Vector3> PreviousTargets;
		std::vector<Vector3> Targets;
		std::vector<Vector3> Accelerations;
		std::vector<float> InverseMasses;
		std::vector<float> Weights;
		std::vector<Triangle> Triangles;
		std::vector<Capsule> PreviousCapsules;
		std::vector<Capsule> StepCapsules;
		std::vector<Capsule> LastStepCapsules;

		// Contact of this substep: outward normal and the capsule surface velocity along it
		std::vector<Vector3> ContactNormals;
		std::vector<float> ContactSpeeds;
		std::vector<BYTE> InContact;

		// DebugTiming
		ULONGLONG TimingStart = 0;
		int TimingCalls = 0;
		int TimingSteps = 0;
		float TimingDeltaTime = 0.0f;
	};

	SRWLOCK StatesLock = SRWLOCK_INIT;
	std::unordered_map<void*, InstanceState*> States;
	ULONGLONG LastStatesPrune = 0;
	volatile LONG InitLogCount = 0;

	// Reads through a pointer chain that may be invalid on a bad layout assumption
	// SoftBody: object ID and m_LocalSimulation
	uint64_t ReadSoftBody(BYTE* lodInstance, bool* localSimulation)
	{
		*localSimulation = false;

		__try
		{
			BYTE* softBodyInstance = *(BYTE**)(lodInstance + SoftBodyInstanceOffset);

			if (!softBodyInstance)
			{
				return 0;
			}

			BYTE* softBody = *(BYTE**)(softBodyInstance + 4);

			if (!softBody)
			{
				return 0;
			}

			*localSimulation = *(softBody + SoftBodyLocalSimulationOffset) != 0;

			return reinterpret_cast<GetObjectIDFunc>(GetObjectIDAddr)(softBody);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 0;
		}
	}

	void PruneStates()
	{
		ULONGLONG now = GetTickCount64();

		if (now - LastStatesPrune < 10000)
		{
			return;
		}

		LastStatesPrune = now;

		AcquireSRWLockExclusive(&StatesLock);

		for (auto it = States.begin(); it != States.end();)
		{
			if (now - it->second->LastUsed > 30000)
			{
				delete it->second;
				it = States.erase(it);
			}
			else
			{
				++it;
			}
		}

		ReleaseSRWLockExclusive(&StatesLock);
	}

	InstanceState* GetState(BYTE* lodInstance)
	{
		InstanceState* state = nullptr;

		AcquireSRWLockShared(&StatesLock);

		auto found = States.find(lodInstance);

		if (found != States.end())
		{
			state = found->second;
		}

		ReleaseSRWLockShared(&StatesLock);

		if (state)
		{
			return state;
		}

		state = new InstanceState();

		AcquireSRWLockExclusive(&StatesLock);

		auto inserted = States.emplace(lodInstance, state);

		if (!inserted.second)
		{
			delete state;
			state = inserted.first->second;
		}

		ReleaseSRWLockExclusive(&StatesLock);

		return state;
	}

	// Vertex masses from the rest pose triangle areas (a third of each adjacent triangle)
	void BuildMasses(InstanceState* state, const float* restPositions, int restCount)
	{
		std::vector<float> areas(state->VertexCount, 0.0f);

		for (const Triangle& triangle : state->Triangles)
		{
			if (triangle.Indices[0] >= restCount || triangle.Indices[1] >= restCount || triangle.Indices[2] >= restCount)
			{
				continue;
			}

			Vector3 p0 = Load(restPositions + triangle.Indices[0] * 3);
			Vector3 p1 = Load(restPositions + triangle.Indices[1] * 3);
			Vector3 p2 = Load(restPositions + triangle.Indices[2] * 3);
			float area = 0.5f * Length(Cross(Sub(p1, p0), Sub(p2, p0)));

			for (int i = 0; i < 3; i++)
			{
				areas[triangle.Indices[i]] += area / 3.0f;
			}
		}

		float averageArea = 0.0f;
		int counted = 0;

		for (float area : areas)
		{
			if (area > 0.0f)
			{
				averageArea += area;
				counted++;
			}
		}

		averageArea = counted > 0 ? averageArea / counted : 0.0025f;

		state->InverseMasses.resize(state->VertexCount);

		for (int i = 0; i < state->VertexCount; i++)
		{
			float area = areas[i] > 0.0f ? areas[i] : averageArea;

			state->InverseMasses[i] = 1.0f / (state->Parameters.Density * area);
		}
	}

	bool InitializeState(InstanceState* state, BYTE* lodInstance, int vertexCount)
	{
		BYTE* lod = *(BYTE**)(lodInstance + LODOffset);

		state->LOD = lod;
		state->VertexCount = vertexCount;
		state->SoftBodyID = ReadSoftBody(lodInstance, &state->LocalSimulation);
		state->Generation = ParametersGeneration;
		state->Parameters = GetParameters(state->SoftBodyID);
		state->Initialized = false;

		state->Positions.assign(vertexCount, Vector3());
		state->PreviousPositions.assign(vertexCount, Vector3());
		state->Velocities.assign(vertexCount, Vector3());
		state->PreviousTargets.assign(vertexCount, Vector3());
		state->Targets.assign(vertexCount, Vector3());
		state->Accelerations.assign(vertexCount, Vector3());
		state->Weights.assign(vertexCount, 1.0f);
		state->Triangles.clear();
		state->PreviousCapsules.clear();
		state->StepCapsules.clear();
		state->LastStepCapsules.clear();
		state->ContactNormals.assign(vertexCount, Vector3());
		state->ContactSpeeds.assign(vertexCount, 0.0f);
		state->InContact.assign(vertexCount, 0);

		WORD* indices = *(WORD**)(lod + LODIndicesOffset);
		int indexCount = *(WORD*)(lod + LODIndexCountOffset);

		for (int i = 0; i + 2 < indexCount; i += 3)
		{
			Triangle triangle = { { indices[i], indices[i + 1], indices[i + 2] } };

			if (triangle.Indices[0] < vertexCount && triangle.Indices[1] < vertexCount && triangle.Indices[2] < vertexCount)
			{
				state->Triangles.push_back(triangle);
			}
		}

		BuildMasses(state, *(float**)(lod + LODRestPositionsOffset), *(WORD*)(lod + LODRestPositionCountOffset));

		if (SolverSettings.LogInit && InterlockedIncrement(&InitLogCount) <= 32)
		{
			cp::Log("Cloth %08X SoftBody %llu: %d vertices, %u constraints, %u triangles, %s simulation, %s",
				(unsigned int)(uintptr_t)lodInstance, state->SoftBodyID, vertexCount, (unsigned int)*(WORD*)(lodInstance + ConstraintCountOffset),
				(unsigned int)state->Triangles.size(), state->LocalSimulation ? "local" : "global",
				state->Parameters.Enabled ? "custom solver" : "stock solver");
		}

		return true;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Solver
	// -----------------------------------------------------------------------------------------------------------------

	struct FrameInput
	{
		BYTE* Instance;
		BYTE* Context;
		float* SimPositions;
		float* SimOldPositions;
		BYTE* Flags;
		float* SphereRadius;
		SoftBodyConstraint* Constraints;
		int ConstraintCount;
		float* SkinFactors;
		int SkinFactorCount;
		float BlendFactor;
		float MaxStretch;
		Vector3 Gravity;
		Vector3 Wind;
		std::vector<Capsule> Capsules;

		// Stock MoveVertices damping (per 30 FPS step, scaled by the vertex weight) and the inertia of locally simulated
		// cloth: SoftBodyComponent::UpdateGraphic sets ctx+0x130 to GlobalToLocalVelocityFactor * the entity's
		// displacement this frame (zero for globally simulated cloth), subtracted from the velocity every step
		Vector3 EntityVelocity;
		float AirFriction;
		float UpwardFriction;
	};

	void AddCapsule(FrameInput& input, BYTE* capsuleInstance, const Vector3& translation)
	{
		if (!capsuleInstance)
		{
			return;
		}

		BYTE* definition = *(BYTE**)(capsuleInstance + CapsuleDefinitionOffset);

		if (!definition)
		{
			return;
		}

		Capsule capsule;

		capsule.A = Sub(Load((float*)capsuleInstance), translation);
		capsule.B = Sub(Load((float*)(capsuleInstance + 0x10)), translation);
		capsule.Radius = *(float*)(definition + CapsuleRadiusOffset);

		if (IsFinite(capsule.A) && IsFinite(capsule.B) && capsule.Radius > 0.0f)
		{
			input.Capsules.push_back(capsule);
		}
	}

	void GatherCapsules(FrameInput& input)
	{
		BYTE* ragdoll = *(BYTE**)(input.Context + ContextRagdollOffset);

		if (!ragdoll)
		{
			return;
		}

		Vector3 translation = Load((float*)(input.Context + ContextTranslationOffset));
		BYTE* capsules = *(BYTE**)(ragdoll + RagdollCapsulesOffset);
		int capsuleCount = *(WORD*)(ragdoll + RagdollCapsuleCountOffset);

		for (int i = 0; i < capsuleCount; i++)
		{
			AddCapsule(input, capsules + i * CapsuleInstanceSize, translation);
		}

		BYTE** externals = *(BYTE***)(ragdoll + RagdollExternalCapsulesOffset);
		int externalCount = *(WORD*)(ragdoll + RagdollExternalCapsuleCountOffset);

		for (int i = 0; i < externalCount; i++)
		{
			AddCapsule(input, externals[i], translation);
		}
	}

	Vector3 ClosestPointOnSegment(const Vector3& a, const Vector3& b, const Vector3& p)
	{
		Vector3 ab = Sub(b, a);
		float lengthSquared = Dot(ab, ab);

		if (lengthSquared < Epsilon)
		{
			return a;
		}

		float t = Dot(Sub(p, a), ab) / lengthSquared;

		t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);

		return Add(a, Scale(ab, t));
	}

	bool IsPinned(const FrameInput& input, int i)
	{
		return (input.Flags[i] & VertexPinnedFlag) != 0;
	}

	// Per-triangle aerodynamic forces: pressure drag along the normal and skin friction along the surface
	void ComputeAerodynamics(InstanceState* state, const FrameInput& input)
	{
		const ClothParameters& parameters = state->Parameters;

		for (int i = 0; i < state->VertexCount; i++)
		{
			state->Accelerations[i] = Scale(input.Gravity, parameters.GravityScale);
		}

		if (parameters.Drag <= 0.0f && parameters.TangentialDrag <= 0.0f)
		{
			return;
		}

		Vector3 wind = Scale(input.Wind, parameters.WindScale);

		for (const Triangle& triangle : state->Triangles)
		{
			int i0 = triangle.Indices[0];
			int i1 = triangle.Indices[1];
			int i2 = triangle.Indices[2];
			Vector3 normal = Cross(Sub(state->Positions[i1], state->Positions[i0]), Sub(state->Positions[i2], state->Positions[i0]));
			float doubleArea = Length(normal);

			if (doubleArea < Epsilon)
			{
				continue;
			}

			normal = Scale(normal, 1.0f / doubleArea);

			Vector3 velocity = Scale(Add(Add(state->Velocities[i0], state->Velocities[i1]), state->Velocities[i2]), 1.0f / 3.0f);
			Vector3 relative = Sub(velocity, wind);
			float normalSpeed = Dot(relative, normal);
			Vector3 tangential = Sub(relative, Scale(normal, normalSpeed));
			float area = 0.5f * doubleArea;
			Vector3 force = Scale(normal, -parameters.Drag * area * normalSpeed * fabsf(normalSpeed));

			force = Sub(force, Scale(tangential, parameters.TangentialDrag * area * Length(tangential)));
			force = Scale(force, 1.0f / 3.0f);

			for (int corner = 0; corner < 3; corner++)
			{
				int index = triangle.Indices[corner];

				state->Accelerations[index] = Add(state->Accelerations[index], Scale(force, state->InverseMasses[index]));
			}
		}
	}

	void SolveDistanceConstraints(InstanceState* state, const FrameInput& input, float step)
	{
		const ClothParameters& parameters = state->Parameters;
		float stretchAlpha = parameters.StretchCompliance / (step * step);
		float compressionAlpha = parameters.CompressionCompliance / (step * step);

		for (int c = 0; c < input.ConstraintCount; c++)
		{
			const SoftBodyConstraint& constraint = input.Constraints[c];
			int a = constraint.A;
			int b = constraint.B;

			if (a >= state->VertexCount || b >= state->VertexCount)
			{
				continue;
			}

			float wa = IsPinned(input, a) ? 0.0f : state->InverseMasses[a];
			float wb = IsPinned(input, b) ? 0.0f : state->InverseMasses[b];

			if (wa + wb <= 0.0f)
			{
				continue;
			}

			Vector3 delta = Sub(state->Positions[b], state->Positions[a]);
			float distance = Length(delta);

			if (distance < Epsilon)
			{
				continue;
			}

			float restLength = sqrtf(constraint.SquareRestLength);
			float minimumLength = restLength * (1.0f - 0.5f * constraint.Contractibility / 65535.0f);
			float error;
			float alpha;

			if (distance > restLength)
			{
				error = distance - restLength;
				alpha = stretchAlpha;
			}
			else if (distance < minimumLength)
			{
				error = distance - minimumLength;
				alpha = compressionAlpha;
			}
			else
			{
				continue;
			}

			float lambda = -error / (wa + wb + alpha);
			Vector3 direction = Scale(delta, 1.0f / distance);

			state->Positions[a] = Sub(state->Positions[a], Scale(direction, lambda * wa));
			state->Positions[b] = Add(state->Positions[b], Scale(direction, lambda * wb));
		}
	}

	// Stock hard constraints (SatisfyHardConstraints): never longer than MaxStretch * rest length, moving only the
	// child end (flag bit 0 = B is the child)
	void SolveHardConstraints(InstanceState* state, const FrameInput& input)
	{
		for (int c = 0; c < input.ConstraintCount; c++)
		{
			const SoftBodyConstraint& constraint = input.Constraints[c];

			if (constraint.HardFlags == 0 || constraint.HardFlags == 3)
			{
				continue;
			}

			int a = constraint.A;
			int b = constraint.B;

			if (a >= state->VertexCount || b >= state->VertexCount)
			{
				continue;
			}

			Vector3 delta = Sub(state->Positions[b], state->Positions[a]);
			float distance = Length(delta);
			float maximumLength = sqrtf(constraint.SquareRestLength) * input.MaxStretch;

			if (distance <= maximumLength || distance < Epsilon)
			{
				continue;
			}

			Vector3 clamped = Scale(delta, maximumLength / distance);

			if ((constraint.HardFlags & 1) != 0)
			{
				if (!IsPinned(input, b))
				{
					state->Positions[b] = Add(state->Positions[a], clamped);
				}
			}
			else if (!IsPinned(input, a))
			{
				state->Positions[a] = Sub(state->Positions[b], clamped);
			}
		}
	}

	// Pushes vertices out of the body capsules towards the side the animated pose is on (stock collision mode 0 uses the
	// capsule to skinned vertex direction too), so a deeply penetrating vertex is never pushed through to the wrong side.
	// Vertices whose animated pose is itself inside the capsule are left alone.
	void SolveCollisions(InstanceState* state, const FrameInput& input, float step)
	{
		const ClothParameters& parameters = state->Parameters;
		bool haveLastCapsules = state->LastStepCapsules.size() == state->StepCapsules.size();

		for (int i = 0; i < state->VertexCount; i++)
		{
			state->InContact[i] = 0;
		}

		if (state->StepCapsules.empty())
		{
			return;
		}

		for (int i = 0; i < state->VertexCount; i++)
		{
			if (IsPinned(input, i) || (input.Flags[i] & VertexCollidesFlag) == 0)
			{
				continue;
			}

			float vertexRadius = input.SphereRadius[i] + parameters.Thickness;

			for (size_t c = 0; c < state->StepCapsules.size(); c++)
			{
				const Capsule& capsule = state->StepCapsules[c];
				float radius = capsule.Radius + vertexRadius;
				Vector3 position = state->Positions[i];
				Vector3 closest = ClosestPointOnSegment(capsule.A, capsule.B, position);
				Vector3 offset = Sub(position, closest);
				float distance = Length(offset);

				if (distance >= radius)
				{
					continue;
				}

				Vector3 target = state->Targets[i];
				Vector3 targetClosest = ClosestPointOnSegment(capsule.A, capsule.B, target);
				Vector3 targetOffset = Sub(target, targetClosest);
				float targetDistance = Length(targetOffset);

				if (targetDistance < capsule.Radius)
				{
					continue;
				}

				Vector3 normal = Scale(targetOffset, 1.0f / targetDistance);

				// Depth along the normal: the vertex has to get radius away from the capsule axis
				float along = Dot(offset, normal);
				float sideSquared = distance * distance - along * along;
				float outside = sqrtf(radius * radius - (sideSquared < 0.0f ? 0.0f : (sideSquared > radius * radius ? radius * radius : sideSquared)));
				float depth = outside - along;

				if (depth <= 0.0f)
				{
					continue;
				}

				Vector3 corrected = Add(position, Scale(normal, depth));

				// Friction: remove part of this step's sliding motion along the surface
				Vector3 motion = Sub(corrected, state->PreviousPositions[i]);
				Vector3 sliding = Sub(motion, Scale(normal, Dot(motion, normal)));

				state->Positions[i] = Sub(corrected, Scale(sliding, parameters.Friction));

				float surfaceSpeed = 0.0f;

				if (haveLastCapsules && step > Epsilon)
				{
					const Capsule& last = state->LastStepCapsules[c];
					Vector3 lastClosest = ClosestPointOnSegment(last.A, last.B, position);

					surfaceSpeed = Dot(Sub(closest, lastClosest), normal) / step;
				}

				state->InContact[i] = 1;
				state->ContactNormals[i] = normal;
				state->ContactSpeeds[i] = surfaceSpeed;
			}
		}
	}

	// Pushing a vertex out turns into velocity; keep the outward part to the body's own motion plus a small allowance
	void LimitContactVelocities(InstanceState* state)
	{
		float allowance = state->Parameters.MaxDepenetrationSpeed;

		for (int i = 0; i < state->VertexCount; i++)
		{
			if (!state->InContact[i])
			{
				continue;
			}

			const Vector3& normal = state->ContactNormals[i];
			float normalSpeed = Dot(state->Velocities[i], normal);
			float allowed = (state->ContactSpeeds[i] > 0.0f ? state->ContactSpeeds[i] : 0.0f) + allowance;

			if (normalSpeed > allowed)
			{
				state->Velocities[i] = Sub(state->Velocities[i], Scale(normal, normalSpeed - allowed));
			}
		}
	}

	void PullTowardsAnimation(InstanceState* state, const FrameInput& input, float step)
	{
		float steps = step * ReferenceFrameRate;

		for (int i = 0; i < state->VertexCount; i++)
		{
			if (IsPinned(input, i))
			{
				continue;
			}

			float skinFactor = i < input.SkinFactorCount ? input.SkinFactors[i] : 0.0f;
			float follow = (input.BlendFactor > skinFactor ? input.BlendFactor : skinFactor) * state->Parameters.AnimationFollow;

			if (follow <= 0.0f)
			{
				continue;
			}

			if (follow >= 1.0f)
			{
				state->Positions[i] = state->Targets[i];
				continue;
			}

			// The game lerps by 'follow' once per 30 FPS step
			float rate = 1.0f - powf(1.0f - follow, steps);

			state->Positions[i] = Lerp(state->Positions[i], state->Targets[i], rate);
		}
	}

	void SetTargets(InstanceState* state, const float* skinned, float fraction)
	{
		for (int i = 0; i < state->VertexCount; i++)
		{
			state->Targets[i] = Lerp(state->PreviousTargets[i], Load(skinned + i * 4), fraction);
		}
	}

	// Body capsules only update once per frame, they are moved along with the animated targets so a substep never sees
	// them jump (that turned their push into huge velocities at low FPS)
	void SetCapsules(InstanceState* state, const FrameInput& input, float fraction)
	{
		state->LastStepCapsules = state->StepCapsules;
		state->StepCapsules = input.Capsules;

		if (state->PreviousCapsules.size() != input.Capsules.size())
		{
			return;
		}

		for (size_t c = 0; c < input.Capsules.size(); c++)
		{
			state->StepCapsules[c].A = Lerp(state->PreviousCapsules[c].A, input.Capsules[c].A, fraction);
			state->StepCapsules[c].B = Lerp(state->PreviousCapsules[c].B, input.Capsules[c].B, fraction);
		}
	}

	// Fraction of a velocity component kept over 'steps' 30 FPS steps for a per-step damping rate
	float GetDampingFactor(float rate, float steps)
	{
		if (rate <= 0.0f)
		{
			return 1.0f;
		}

		if (rate >= 1.0f)
		{
			return 0.0f;
		}

		return powf(1.0f - rate, steps);
	}

	// Stock per 30 FPS step: v = (v - E) * f. Over a substep of 'steps' 30 FPS steps: v = v * f^steps - E * f * steps,
	// which keeps the stock steady state (the cloth trailing behind a moving character) at any substep length
	float ApplyStockDampingComponent(float velocity, float inertia, float rate, float steps)
	{
		float keep = 1.0f - (rate < 0.0f ? 0.0f : (rate > 1.0f ? 1.0f : rate));

		return velocity * GetDampingFactor(1.0f - keep, steps) - inertia * keep * steps;
	}

	Vector3 ApplyStockDamping(const FrameInput& input, const ClothParameters& parameters, const Vector3& velocity, float weight, float steps)
	{
		Vector3 inertia = Scale(input.EntityVelocity, parameters.Inertia);
		float scale = parameters.StockDamping > 0.0f ? parameters.StockDamping : 0.0f;
		float horizontal = input.AirFriction * weight * scale;
		float vertical = ((velocity.Z - inertia.Z) >= 0.0f ? input.UpwardFriction : input.AirFriction) * weight * scale;
		Vector3 result;

		result.X = ApplyStockDampingComponent(velocity.X, inertia.X, horizontal, steps);
		result.Y = ApplyStockDampingComponent(velocity.Y, inertia.Y, horizontal, steps);
		result.Z = ApplyStockDampingComponent(velocity.Z, inertia.Z, vertical, steps);

		return result;
	}

	void SimulateStep(InstanceState* state, const FrameInput& input, const float* skinned, float step, float fraction)
	{
		const ClothParameters& parameters = state->Parameters;
		float damping = expf(-parameters.Damping * step);
		float steps = step * ReferenceFrameRate;
		float maxSpeed = parameters.MaxSpeed;

		SetTargets(state, skinned, fraction);
		SetCapsules(state, input, fraction);
		ComputeAerodynamics(state, input);

		for (int i = 0; i < state->VertexCount; i++)
		{
			state->PreviousPositions[i] = state->Positions[i];

			if (IsPinned(input, i))
			{
				state->Positions[i] = state->Targets[i];
				continue;
			}

			Vector3 velocity = Add(state->Velocities[i], Scale(state->Accelerations[i], step));

			velocity = ApplyStockDamping(input, parameters, velocity, state->Weights[i], steps);
			velocity = Scale(velocity, damping);

			float speed = Length(velocity);

			if (speed > maxSpeed)
			{
				velocity = Scale(velocity, maxSpeed / speed);
			}

			state->Velocities[i] = velocity;
			state->Positions[i] = Add(state->Positions[i], Scale(velocity, step));
		}

		for (int iteration = 0; iteration < parameters.Iterations; iteration++)
		{
			SolveDistanceConstraints(state, input, step);
			SolveHardConstraints(state, input);
		}

		PullTowardsAnimation(state, input, step);
		SolveCollisions(state, input, step);

		for (int i = 0; i < state->VertexCount; i++)
		{
			state->Velocities[i] = Scale(Sub(state->Positions[i], state->PreviousPositions[i]), 1.0f / step);
		}

		LimitContactVelocities(state);
	}

	void ResetToTargets(InstanceState* state, const float* skinned)
	{
		state->Accumulator = 0.0f;

		for (int i = 0; i < state->VertexCount; i++)
		{
			Vector3 target = Load(skinned + i * 4);

			state->Positions[i] = target;
			state->PreviousPositions[i] = target;
			state->PreviousTargets[i] = target;
			state->Velocities[i] = Vector3();
		}
	}

	bool StateIsFinite(InstanceState* state)
	{
		for (int i = 0; i < state->VertexCount; i++)
		{
			if (!IsFinite(state->Positions[i]) || !IsFinite(state->Velocities[i]))
			{
				return false;
			}
		}

		return true;
	}

	// DebugTiming: once every 2 seconds per cloth, how often the step ran and how much time it simulated
	void LogTiming(InstanceState* state, BYTE* instance, float dt, int steps)
	{
		if (!SolverSettings.DebugTiming)
		{
			return;
		}

		ULONGLONG now = GetTickCount64();

		if (state->TimingStart == 0)
		{
			state->TimingStart = now;
		}

		state->TimingCalls++;
		state->TimingSteps += steps;
		state->TimingDeltaTime += dt;

		ULONGLONG elapsed = now - state->TimingStart;

		if (elapsed < 2000)
		{
			return;
		}

		cp::Log("Cloth %08X SoftBody %llu: %d updates in %.2f s real time, %.3f s simulated, %d substeps",
			(unsigned int)(uintptr_t)instance, state->SoftBodyID, state->TimingCalls, elapsed / 1000.0, (double)state->TimingDeltaTime, state->TimingSteps);

		state->TimingStart = now;
		state->TimingCalls = 0;
		state->TimingSteps = 0;
		state->TimingDeltaTime = 0.0f;
	}

	void Simulate(InstanceState* state, BYTE* instance, float dt, unsigned int passes)
	{
		BYTE* context = *(BYTE**)(instance + ContextOffset);
		BYTE* lod = state->LOD;
		float* skinned = *(float**)(instance + SkinnedPositionsOffset);
		FrameInput input;

		input.Instance = instance;
		input.Context = context;
		input.SimPositions = *(float**)(instance + PositionsOffset);
		input.SimOldPositions = *(float**)(instance + OldPositionsOffset);
		input.Flags = *(BYTE**)(instance + FlagsOffset);
		input.SphereRadius = *(float**)(instance + SphereRadiusOffset);
		input.Constraints = *(SoftBodyConstraint**)(instance + ConstraintsOffset);
		input.ConstraintCount = *(WORD*)(instance + ConstraintCountOffset);
		input.SkinFactors = *(float**)(lod + LODSkinFactorsOffset);
		input.SkinFactorCount = *(WORD*)(lod + LODSkinFactorCountOffset);
		input.BlendFactor = *(float*)(instance + BlendFactorOffset);
		input.Gravity = Load((float*)(context + ContextGravityOffset));
		input.Wind = Load((float*)(context + ContextWindOffset));

		BYTE* stockSettings = *(BYTE**)(context + ContextSettingsOffset);
		float maxStretch = stockSettings ? *(float*)(stockSettings + StockMaxStretchOffset) : 0.0f;

		input.MaxStretch = (maxStretch > 1.0f && maxStretch <= 2.0f) ? maxStretch : 1.05f;

		// ctx+0x130 is the entity's displacement this frame
		input.EntityVelocity = dt > Epsilon ? Scale(Load((float*)(context + ContextDisplacementOffset)), 1.0f / dt) : Vector3();
		input.AirFriction = 0.0f;
		input.UpwardFriction = 0.0f;

		if (stockSettings)
		{
			float upwardVelocity = *(float*)(context + ContextUpwardVelocityOffset);
			float upward = upwardVelocity * *(float*)(stockSettings + StockUpwardVelocityFactorOffset) + *(float*)(stockSettings + StockWeightFactorOffset);
			float maximum = *(float*)(stockSettings + StockMaxAdjustedWeightFactorOffset);

			upward = upward < 0.0f ? 0.0f : (upward > maximum ? maximum : upward);

			input.AirFriction = *(float*)(stockSettings + StockAirFrictionOffset);
			input.UpwardFriction = upward;
		}

		for (int i = 0; i < state->VertexCount; i++)
		{
			state->Weights[i] = input.SimOldPositions[i * 4 + 3];
		}

		GatherCapsules(input);

		Vector3 translation = Load((float*)(context + ContextTranslationOffset));
		bool teleported = *(bool*)(context + ContextTeleportedOffset);
		bool cameraCut = *(bool*)(context + ContextCameraCutOffset);

		if (!state->Initialized || teleported)
		{
			ResetToTargets(state, skinned);
			state->PreviousCapsules = input.Capsules;
			state->StepCapsules.clear();
			state->Initialized = true;
		}
		else if (!state->LocalSimulation)
		{
			// Everything is simulated relative to the entity position (ctx+0x120). For globally simulated cloth the game
			// re-bases the vertices between frames by ctx+0x80 (RecomputeVerticesRelativePositions), which UpdateGraphic
			// scales by (1/30)/dt as its inertia compensation, so it does not match the origin change. The solver keeps its
			// own vertices and moves them, the previous targets and the capsules by the exact origin change instead.
			// Locally simulated cloth stays relative to the entity, nothing moves.
			Vector3 shift = Sub(state->PreviousTranslation, translation);

			for (int i = 0; i < state->VertexCount; i++)
			{
				state->Positions[i] = Add(state->Positions[i], shift);
				state->PreviousPositions[i] = Add(state->PreviousPositions[i], shift);
				state->PreviousTargets[i] = Add(state->PreviousTargets[i], shift);
			}

			for (Capsule& capsule : state->PreviousCapsules)
			{
				capsule.A = Add(capsule.A, shift);
				capsule.B = Add(capsule.B, shift);
			}
		}

		state->PreviousTranslation = translation;

		// Stock: a teleport without camera cut skips the simulation, a camera cut or the first update settles it
		if (teleported && !cameraCut)
		{
			ResetToTargets(state, skinned);
		}
		else
		{
			const ClothParameters& parameters = state->Parameters;
			int settleFrames = passes > 1 ? (int)passes - 1 : 0;

			if (cameraCut)
			{
				settleFrames += 3;
			}

			if (settleFrames > 60)
			{
				settleFrames = 60;
			}

			if (settleFrames > 0)
			{
				state->PreviousCapsules = input.Capsules;
			}

			float step = 1.0f / parameters.SubstepRate;

			for (int frame = 0; frame < settleFrames; frame++)
			{
				int settleSteps = (int)ceilf(parameters.SubstepRate / ReferenceFrameRate);

				for (int s = 0; s < settleSteps; s++)
				{
					SimulateStep(state, input, skinned, step, 1.0f);
				}
			}

			// Fixed steps of 1 / SubstepRate: the step that ends at 'end' (frame time, 0 = previous frame, dt = this
			// frame) sees the animated targets and capsules interpolated to that time
			float available = state->Accumulator + dt;
			int steps = (int)floorf(available / step);
			bool capped = steps > parameters.MaxSubsteps;

			if (capped)
			{
				steps = parameters.MaxSubsteps;
			}

			for (int s = 1; s <= steps; s++)
			{
				float end = s * step - state->Accumulator;
				float fraction = dt > Epsilon ? end / dt : 1.0f;

				fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);

				SimulateStep(state, input, skinned, step, fraction);
			}

			state->Accumulator = capped ? 0.0f : available - steps * step;

			LogTiming(state, instance, dt, steps);

			if (!StateIsFinite(state))
			{
				ResetToTargets(state, skinned);
			}
		}

		state->PreviousCapsules = input.Capsules;

		// The simulation runs up to one step behind the frame: show the pose between the last two steps (a constant one
		// step delay, smooth even when a frame has no step), pinned vertices at the current animated pose
		float stepLength = 1.0f / state->Parameters.SubstepRate;
		float blend = state->Accumulator / stepLength;

		blend = blend < 0.0f ? 0.0f : (blend > 1.0f ? 1.0f : blend);

		for (int i = 0; i < state->VertexCount; i++)
		{
			Vector3 target = Load(skinned + i * 4);
			Vector3 shown = IsPinned(input, i) ? target : Lerp(state->PreviousPositions[i], state->Positions[i], blend);

			state->PreviousTargets[i] = target;

			Store(input.SimPositions + i * 4, shown);
			Store(input.SimOldPositions + i * 4, Sub(shown, Scale(state->Velocities[i], dt)));
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// ClothLODInstance::UpdateSpuCommon replacement (thiscall this, float dt, uint passes)
	// -----------------------------------------------------------------------------------------------------------------

	uintptr_t GetVirtual(BYTE* instance, int slot)
	{
		return (*(uintptr_t**)instance)[slot];
	}

	int CallOriginal(BYTE* instance, float dt, unsigned int passes)
	{
		return reinterpret_cast<UpdateSpuCommonFunc>(OriginalUpdateSpuCommonAddr)(instance, dt, passes);
	}

	int __fastcall UpdateSpuCommon(BYTE* instance, void*, float dt, unsigned int passes)
	{
		if (!SolverSettings.Enabled)
		{
			return CallOriginal(instance, dt, passes);
		}

		CheckParametersFile(false);
		PruneStates();

		int vertexCount = *(WORD*)(instance + VertexCountOffset);
		BYTE* lod = *(BYTE**)(instance + LODOffset);
		InstanceState* state = GetState(instance);

		state->LastUsed = GetTickCount64();

		if (state->LOD != lod || state->VertexCount != vertexCount)
		{
			InitializeState(state, instance, vertexCount);
		}
		else if (state->Generation != ParametersGeneration)
		{
			float density = state->Parameters.Density;

			state->Generation = ParametersGeneration;
			state->Parameters = GetParameters(state->SoftBodyID);

			if (state->Parameters.Density != density)
			{
				BuildMasses(state, *(float**)(lod + LODRestPositionsOffset), *(WORD*)(lod + LODRestPositionCountOffset));
			}
		}

		if (!state->Parameters.Enabled || vertexCount == 0)
		{
			state->Initialized = false;

			return CallOriginal(instance, dt, passes);
		}

		BYTE* context = *(BYTE**)(instance + ContextOffset);

		reinterpret_cast<RecomputeBoneMatricesFunc>(RecomputeBoneMatricesAddr)(instance, *(DWORD*)(context + ContextSkeletonStateOffset), *(float*)(context + ContextEntityScaleOffset));
		reinterpret_cast<InstanceFunc>(GetVirtual(instance, PrepareSlot))(instance);
		reinterpret_cast<InstanceFunc>(ComputeVerticesSkinningAddr)(instance);
		reinterpret_cast<ComputeSkinningBlendFactorFunc>(ComputeSkinningBlendFactorAddr)(instance, dt);

		Simulate(state, instance, dt, passes);

		return reinterpret_cast<InstanceFunc>(GetVirtual(instance, UpdateSubMeshSlot))(instance);
	}

	void __cdecl RenderPanel(void*)
	{
		if (ImGui::Checkbox("Custom cloth solver", &SolverSettings.Enabled))
		{
			cp::Config::SetBool("ClothSolver", "Enabled", SolverSettings.Enabled);
		}

		cp::Gui::HelpMarker("Simulates character cloth with the XPBD solver: substepped, framerate independent, with body collisions and wind drag. Tuned per cloth in config\\ClothSolver_Cloth.ini.\nStill in development.");

		if (ImGui::Checkbox("Debug timing", &SolverSettings.DebugTiming))
		{
			cp::Config::SetBool("ClothSolver", "DebugTiming", SolverSettings.DebugTiming);
		}

		cp::Gui::HelpMarker("Logs every 2 seconds per cloth how often the solver ran and how much time it simulated.");

		if (ImGui::Button("Reload cloth tuning"))
		{
			CheckParametersFile(true);
		}

		cp::Gui::HelpMarker("Reloads config\\ClothSolver_Cloth.ini now. While the solver runs, changes to it are also picked up automatically.");
	}
}

bool ModuleLoad()
{
	SolverSettings.Enabled = cp::Config::GetBool("ClothSolver", "Enabled", false);
	// Logs the first 32 cloths the solver sees
	SolverSettings.LogInit = cp::Config::GetBool("ClothSolver", "LogInit", true);
	SolverSettings.DebugTiming = cp::Config::GetBool("ClothSolver", "DebugTiming", false);

	std::filesystem::path configDirectory = cp::GetDirectory() / "config";
	std::error_code error;

	std::filesystem::create_directories(configDirectory, error);
	ParametersFilePath = configDirectory / "ClothSolver_Cloth.ini";

	// The solver is always installed, Enabled is checked every update so it can be toggled while the game runs
	uintptr_t hook = reinterpret_cast<uintptr_t>(&UpdateSpuCommon);

	if (!cp::Patch::Bytes(UpdateSpuCommonSlotAddr, { 0x90, 0xBB, 0x53, 0x00 }, {
		(uint8_t)hook, (uint8_t)(hook >> 8), (uint8_t)(hook >> 16), (uint8_t)(hook >> 24) }))
	{
		return false;
	}

	LoadParametersFile();

	cp::Gui::AddPanel("Cloth Solver", RenderPanel);

	cp::Log("Custom cloth solver %s", SolverSettings.Enabled ? "enabled" : "disabled");

	return true;
}
