// First person camera. Ported from AC4Tweaker's bone anchor camera (Camera.cpp, ToggleBoneAnchor). A bit buggy

#include <CommunityPatches/Module.h>
#include <AC4/SharedData.h>
#include <AC4/Camera2.h>
#include <AC4/GraphicObject.h>
#include <AC4/Global.h>
#include <AC4/Scimitar/World/World.h>
#include <AC4/Scimitar/World/WorldComponent.h>
#include <AC4/Scimitar/Entity/Entity.h>
#include <AC4/Scimitar/Entity/AI/Human.h>
#include <AC4/Scimitar/Entity/AI/AIEntityHelper.h>
#include <AC4/Scimitar/Entity/Components/SkeletonComponent.h>
#include <AC4/Scimitar/Entity/Components/VisualComponent.h>
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <mutex>
#include <vector>

CP_MODULE("FirstPerson", "1.0.0", CP_CATEGORY_OTHER, "First person camera")

namespace
{
	constexpr uintptr_t CameraUpdateAddr = 0x4100FA;
	constexpr size_t CameraUpdateSize = 0x6;
	uintptr_t CameraUpdateJumpBack = 0x410100;

	constexpr uintptr_t OcclusionAddr = 0x8B63C1;
	constexpr size_t OcclusionSize = 0x7;
	uintptr_t OcclusionJumpBack = OcclusionAddr + OcclusionSize;

	constexpr uintptr_t OcclusionQueryAddr = 0x88EE92;
	constexpr size_t OcclusionQuerySize = 0x8;
	uintptr_t OcclusionQueryVisible = 0x88EEE0;
	uintptr_t OcclusionQueryHidden = 0x88EE9A;

	constexpr uintptr_t DrawEntryAddr = 0x88ED30;
	constexpr size_t DrawEntrySize = 0x9;
	uintptr_t DrawEntryJumpBack = DrawEntryAddr + DrawEntrySize;

	constexpr uintptr_t WorldGetPlayerFunc = 0x70E810;

	constexpr WORD VisualIsProxyBit = 1 << 4;

	constexpr unsigned int HeadBone = 0x07C159A2;
	constexpr unsigned int EyeBones[] = { 0x1CE92143, 0x18100292 };

	enum TurnMode
	{
		TurnModeGame,
		TurnModeDirect,
	};

	struct
	{
		bool LockOnTarget = true;
		bool NeverOccludePlayer = false;
		bool TurnAlways = false;
		float HeadCutoff = 0.3f;
		float EyeForwardOffset = 0.0f;
		float EyeUpOffset = 0.0f;
		int TurnMode = 1;
		float TurnSpeed = 720.0f;
	} Settings;

	std::atomic<bool> WantEnabled = false;

	uintptr_t UnoccludedEntity = 0;

	struct ProxyVisual
	{
		Visual* Owner;
		bool WasProxy;
	};

	struct
	{
		bool Active = false;
		std::vector<std::pair<Visual*, Mesh*>> Visuals;
		std::vector<ProxyVisual> Proxies;

		Entity* Player = nullptr;
		bool PlayerLockedLOD = false;
		bool PlayerLockedLODFarthest = false;

		float LockWeight = 0.0f;
		LARGE_INTEGER LastUpdate = {};
	} State;

	std::atomic<int> TurnStage = 0;
	std::atomic<int> TurnSubState = 0;
	std::atomic<int> TurnFeet = 0;
	std::atomic<bool> TurnSprint = false;
	std::atomic<bool> TurnApplied = false;
	std::atomic<float> TurnAngle = 0.0f;
	std::atomic<int> UnhideCount = 0;

	std::atomic<int> ProxyCount = 0;
	std::atomic<int> VisualCount = 0;
	std::atomic<bool> Reclassify = false;

	struct MeshInfo
	{
		int Bones;
		int BonesFound;
		float Lowest;
		bool Proxy;
	};

	std::mutex MeshInfoMutex;
	std::vector<MeshInfo> MeshInfos;
	LARGE_INTEGER Frequency = {};

	Entity* GetPlayer()
	{
		World* world = World::GetCurrentWorld();

		return world ? reinterpret_cast<Entity*>(Hook::CallClassMethod<int, World*>(WorldGetPlayerFunc, world)) : nullptr;
	}

	SkeletonComponent* GetSkeleton(Entity* entity)
	{
		ClassDescriptor* descriptor = SkeletonComponent::GetStaticClassDescriptor();

		return descriptor ? static_cast<SkeletonComponent*>(entity->GetComponentByType(descriptor)) : nullptr;
	}

	WORD& VisualFlags(Visual* visual)
	{
		return *reinterpret_cast<WORD*>(reinterpret_cast<uint8_t*>(visual) + offsetof(Visual, m_Flags));
	}

	Mesh* GetMesh(Visual* visual)
	{
		GraphicObjectInstanceData* instance = visual->m_InstanceData;

		if (!instance)
		{
			return nullptr;
		}

		ClassDescriptor* descriptor = instance->GetClassDescriptor();

		if (descriptor && descriptor == LODSelectorInstance::GetStaticClassDescriptor())
		{
			instance = static_cast<LODSelectorInstance*>(instance)->m_LODInstanceData[0];
			descriptor = instance ? instance->GetClassDescriptor() : nullptr;
		}

		if (instance && descriptor && descriptor == MeshInstanceData::GetStaticClassDescriptor())
		{
			return static_cast<MeshInstanceData*>(instance)->m_Mesh;
		}

		return nullptr;
	}

	std::vector<std::pair<Visual*, Mesh*>> GetVisuals(Entity* player)
	{
		std::vector<std::pair<Visual*, Mesh*>> visuals;
		ClassDescriptor* visualDescriptor = Visual::GetStaticClassDescriptor();
		int count = player->m_Components.GetSize();

		for (int i = 0; i < count; i++)
		{
			Component** component = player->m_Components.GetElement(i);

			if (!component || !*component || (*component)->GetClassDescriptor() != visualDescriptor)
			{
				continue;
			}

			Visual* visual = static_cast<Visual*>(*component);
			visuals.emplace_back(visual, GetMesh(visual));
		}

		return visuals;
	}

	void RestoreProxies()
	{
		for (const ProxyVisual& proxy : State.Proxies)
		{
			for (const auto& [visual, mesh] : State.Visuals)
			{
				if (visual == proxy.Owner)
				{
					WORD& flags = VisualFlags(visual);
					flags = proxy.WasProxy ? (flags | VisualIsProxyBit) : (flags & ~VisualIsProxyBit);
				}
			}
		}

		State.Proxies.clear();
		ProxyCount = 0;
	}

	void ClassifyVisuals(SkeletonComponent* skeleton)
	{
		HookMath::Vector4 head = {};

		if (!skeleton->GetBonePosition(HeadBone, false, &head))
		{
			return;
		}

		float cutoff = head.z - Settings.HeadCutoff;
		std::vector<MeshInfo> infos;

		for (const auto& [visual, mesh] : State.Visuals)
		{
			if (!mesh)
			{
				infos.push_back({ 0, 0, 0.0f, false });
				continue;
			}

			int bones = mesh->m_Bones.GetSize();
			int found = 0;
			float lowest = FLT_MAX;

			for (int i = 0; i < bones; i++)
			{
				MeshBone* bone = mesh->m_Bones.GetElement(i);
				HookMath::Vector4 position = {};

				if (bone && skeleton->GetBonePosition(bone->m_BoneID, false, &position))
				{
					lowest = std::min(lowest, position.z);
					found++;
				}
			}

			bool proxy = found > 0 && lowest > cutoff;

			if (proxy)
			{
				State.Proxies.push_back({ visual, (VisualFlags(visual) & VisualIsProxyBit) != 0 });
			}

			infos.push_back({ bones, found, found > 0 ? lowest - head.z : 0.0f, proxy });
		}

		ProxyCount = (int)State.Proxies.size();
		cp::Log("%d of %d player visuals are shadow proxies", (int)State.Proxies.size(), (int)State.Visuals.size());

		std::lock_guard lock(MeshInfoMutex);
		MeshInfos = std::move(infos);
	}

	void UpdateProxies(Entity* player, SkeletonComponent* skeleton)
	{
		std::vector<std::pair<Visual*, Mesh*>> visuals = GetVisuals(player);

		if (visuals != State.Visuals || Reclassify.exchange(false))
		{
			RestoreProxies();
			State.Visuals = std::move(visuals);
			VisualCount = (int)State.Visuals.size();
			ClassifyVisuals(skeleton);
		}

		for (const ProxyVisual& proxy : State.Proxies)
		{
			VisualFlags(proxy.Owner) |= VisualIsProxyBit;
		}
	}

	void TurnBody(Entity* player, const HookMath::Vector3& look, float deltaTime, bool apply)
	{
		HookMath::Transform matrix = player->m_GlobalMatrix;
		float forwardLength = std::sqrt(matrix.M21 * matrix.M21 + matrix.M22 * matrix.M22);
		float lookLength = std::sqrt(look.x * look.x + look.y * look.y);

		if (forwardLength < 0.001f || lookLength < 0.001f)
		{
			return;
		}

		float fx = matrix.M21 / forwardLength, fy = matrix.M22 / forwardLength;
		float tx = look.x / lookLength, ty = look.y / lookLength;
		float angle = std::atan2(fx * ty - fy * tx, fx * tx + fy * ty);
		TurnAngle = angle * 180.0f / 3.14159265f;
		TurnApplied = apply;

		if (!apply)
		{
			return;
		}

		float maxStep = Settings.TurnSpeed * 3.14159265f / 180.0f * deltaTime;
		float step = std::clamp(angle, -maxStep, maxStep);

		if (std::fabs(step) < 0.0001f)
		{
			return;
		}

		float c = std::cos(step), sn = std::sin(step);
		auto rotate = [c, sn](float& x, float& y)
		{
			float rx = x * c - y * sn;
			y = x * sn + y * c;
			x = rx;
		};

		rotate(matrix.M11, matrix.M12);
		rotate(matrix.M21, matrix.M22);
		rotate(matrix.M31, matrix.M32);
		player->SetGlobalMatrixInternal(&matrix, true);
	}

	bool GetTargetRotation(Entity* player, HookMath::Quaternion* rotation)
	{
		World* world = World::GetCurrentWorld();
		FightManager* fightManager = world ? world->GetFightManagerComponent() : nullptr;
		Entity* target = fightManager ? fightManager->GetTarget(player) : nullptr;

		if (!target)
		{
			return false;
		}

		HookMath::Transform playerTransform = player->m_GlobalMatrix;
		HookMath::Vector3 playerDirection = { playerTransform.M21, playerTransform.M22, playerTransform.M23 };
		HookMath::Vector4 direction = target->GetPosition() - player->GetPosition();
		HookMath::Vector3 forward = HookMath::Normalize(HookMath::Vector3{ direction.x, direction.y, direction.z });

		if (HookMath::Dot(forward, playerDirection) < 0.3f)
		{
			forward = playerDirection;
		}

		HookMath::Vector3 right = { 0.0f, 0.0f, 1.0f };
		HookMath::Vector3 up = HookMath::Cross(forward, right);

		HookMath::Transform transform = {};
		transform.M11 = up.x;
		transform.M12 = up.y;
		transform.M13 = up.z;
		transform.M21 = forward.x;
		transform.M22 = forward.y;
		transform.M23 = forward.z;
		transform.M31 = right.x;
		transform.M32 = right.y;
		transform.M33 = right.z;
		transform.M44 = 1.0f;

		HookMath::FromMatrix(&transform, rotation);

		return true;
	}

	void Activate(Entity* player)
	{
		State.Active = true;
		State.Player = player;
		State.PlayerLockedLOD = player->m_EntityFlags.m_LockLODToNearest;
		State.PlayerLockedLODFarthest = player->m_EntityFlags.m_LockLODToFarthest;
		State.Visuals.clear();
		State.Proxies.clear();
		State.LockWeight = 0.0f;
		QueryPerformanceCounter(&State.LastUpdate);

		cp::Log("First person on");
	}

	void Deactivate(Camera2* camera)
	{
		Entity* player = GetPlayer();

		if (player && player == State.Player)
		{
			RestoreProxies();
			player->m_EntityFlags.m_LockLODToNearest = State.PlayerLockedLOD;
			player->m_EntityFlags.m_LockLODToFarthest = State.PlayerLockedLODFarthest;
		}

		if (camera)
		{
			camera->m_CameraFlags.m_HideMainCharacter = true;
		}

		State.Active = false;
		State.Player = nullptr;
		State.Visuals.clear();
		State.Proxies.clear();
		ProxyCount = 0;
		VisualCount = 0;

		cp::Log("First person off");
	}

	void __stdcall UpdateCamera(Camera2* camera)
	{
		SharedData::CameraState* cameraState = SharedData::GetCameraState();
		bool freecam = cameraState && cameraState->FreecamActive;
		Entity* player = GetPlayer();

		if (State.Active && (!WantEnabled || freecam || !player || player != State.Player))
		{
			Deactivate(camera);
		}

		if (!State.Active && WantEnabled && !freecam && player)
		{
			Activate(player);
		}

		UnoccludedEntity = (State.Active || Settings.NeverOccludePlayer) ? reinterpret_cast<uintptr_t>(player) : 0;

		if (!State.Active)
		{
			return;
		}

		SkeletonComponent* skeleton = GetSkeleton(player);
		Human* human = reinterpret_cast<Human*>(AIEntityHelper::GetHuman(reinterpret_cast<int>(player)));

		if (!skeleton || !human)
		{
			return;
		}

		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		float deltaTime = std::clamp((float)(now.QuadPart - State.LastUpdate.QuadPart) / (float)Frequency.QuadPart, 0.0f, 0.1f);
		State.LastUpdate = now;

		camera->m_CameraFlags.m_HideMainCharacter = false;

		if (player->GetIsHidden())
		{
			player->SetIsHidden(false);

			if (UnhideCount++ < 5)
			{
				cp::Log("The player was hidden, shown again");
			}
		}

		player->m_EntityFlags.m_LockLODToNearest = true;
		player->m_EntityFlags.m_LockLODToFarthest = false;

		skeleton->ResolveBoneHierarchy(false, false);

		HookMath::Vector4 eyes = {};
		int eyeCount = 0;

		for (unsigned int bone : EyeBones)
		{
			HookMath::Vector4 position = {};

			if (skeleton->GetBonePosition(bone, false, &position))
			{
				eyes = eyes + position;
				eyeCount++;
			}
		}

		HookMath::Quaternion rotation = camera->m_Orientation;
		HookMath::Quaternion targetRotation = {};
		bool hasTarget = Settings.LockOnTarget && GetTargetRotation(player, &targetRotation);

		State.LockWeight = std::clamp(State.LockWeight + (hasTarget ? deltaTime : -deltaTime) * 5.0f, 0.0f, 1.0f);

		if (hasTarget && State.LockWeight > 0.0f)
		{
			rotation = HookMath::slerp(rotation, targetRotation, State.LockWeight);
		}

		camera->m_Orientation = rotation;

		HookMath::Vector3 look = rotation * HookMath::Vector3{ 0.0f, 1.0f, 0.0f };

		if (eyeCount > 0)
		{
			HookMath::Vector4 position = eyes / (float)eyeCount;
			position.x += look.x * Settings.EyeForwardOffset;
			position.y += look.y * Settings.EyeForwardOffset;
			position.z += look.z * Settings.EyeForwardOffset + Settings.EyeUpOffset;
			position.w = camera->m_Position.w;
			camera->m_Position = position;
		}

		if (HumanDataBundle* bundle = human->m_Data.m_HumanDataBundle)
		{
			HumanGroundData& ground = bundle->m_GroundData;

			if (!ground.m_Sprint)
			{
				human->m_NewDesiredFacingDirection.x = look.x;
				human->m_NewDesiredFacingDirection.y = look.y;
				human->m_NewDesiredFacingDirection.z = look.z;
			}

			bool onFeet = *reinterpret_cast<const uint8_t*>(&human->m_Data.m_Feet_On_Ground_Flags) != 0;
			bool walking = ground.m_HumanGroundStage == HumanGroundData::HumanGroundStage_Navigation &&
				(ground.m_SubState == HumanGroundData::SubState_Movement || ground.m_SubState == HumanGroundData::SubState_Stealth ||
				ground.m_SubState == HumanGroundData::SubState_OrientedMove);

			TurnStage = (int)ground.m_HumanGroundStage;
			TurnSubState = (int)ground.m_SubState;
			TurnFeet = *reinterpret_cast<const uint8_t*>(&human->m_Data.m_Feet_On_Ground_Flags);
			TurnSprint = ground.m_Sprint;

			bool direct = Settings.TurnMode == TurnModeDirect && (Settings.TurnAlways || (onFeet && walking && !ground.m_Sprint));
			TurnBody(player, look, deltaTime, direct);
		}

		UpdateProxies(player, skeleton);
	}

	void __declspec(naked) OcclusionStub()
	{
		__asm
		{
			cmp esi, UnoccludedEntity
			jne Occlude
			mov byte ptr [esi + 0xF1], 0
			jmp OcclusionJumpBack

		Occlude:
			mov byte ptr [esi + 0xF1], 1
			jmp OcclusionJumpBack
		}
	}

	void __declspec(naked) OcclusionQueryStub()
	{
		__asm
		{
			cmp eax, dword ptr ds:[0x027D6590]
			jae Visible
			cmp UnoccludedEntity, 0
			je Hidden
			push eax
			mov eax, [edi + 0xC8]
			cmp eax, UnoccludedEntity
			pop eax
			je Visible

		Hidden:
			jmp OcclusionQueryHidden

		Visible:
			jmp OcclusionQueryVisible
		}
	}

	void __declspec(naked) DrawEntryStub()
	{
		__asm
		{
			mov edi, [ecx - 0x0A]
			cmp UnoccludedEntity, 0
			je Done
			push eax
			push edx
			mov eax, [edi + 0xC8]
			cmp eax, UnoccludedEntity
			jne Restore
			movzx eax, word ptr [edi + 0xF4]
			cmp eax, dword ptr ds:[0x04DD2404]
			jae Restore
			mov edx, dword ptr ds:[0x04DD2400]
			mov dword ptr [edx + eax * 4], 1000

		Restore:
			pop edx
			pop eax

		Done:
			mov edx, [edi + 0xF0]
			jmp DrawEntryJumpBack
		}
	}

	void __declspec(naked) CameraUpdateStub()
	{
		__asm
		{
			pushad
			sub esp, 0x80
			movups xmmword ptr [esp + 0x00], xmm0
			movups xmmword ptr [esp + 0x10], xmm1
			movups xmmword ptr [esp + 0x20], xmm2
			movups xmmword ptr [esp + 0x30], xmm3
			movups xmmword ptr [esp + 0x40], xmm4
			movups xmmword ptr [esp + 0x50], xmm5
			movups xmmword ptr [esp + 0x60], xmm6
			movups xmmword ptr [esp + 0x70], xmm7
			push esi
			call UpdateCamera
			movups xmm0, xmmword ptr [esp + 0x00]
			movups xmm1, xmmword ptr [esp + 0x10]
			movups xmm2, xmmword ptr [esp + 0x20]
			movups xmm3, xmmword ptr [esp + 0x30]
			movups xmm4, xmmword ptr [esp + 0x40]
			movups xmm5, xmmword ptr [esp + 0x50]
			movups xmm6, xmmword ptr [esp + 0x60]
			movups xmm7, xmmword ptr [esp + 0x70]
			add esp, 0x80
			popad
			fld dword ptr [edi + 0xC8]
			jmp CameraUpdateJumpBack
		}
	}

	void __cdecl ToggleKey(void*)
	{
		WantEnabled = !WantEnabled;
	}

	void SliderSetting(const char* label, const char* key, float* value, float min, float max, const char* format, const char* help)
	{
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
		ImGui::SliderFloat(label, value, min, max, format);

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("FirstPerson", key, *value);
		}

		cp::Gui::HelpMarker(help);
	}

	void __cdecl RenderPanel(void*)
	{
		ImGui::SeparatorText("First person");

		bool enabled = WantEnabled;

		if (ImGui::Checkbox("First person camera", &enabled))
		{
			WantEnabled = enabled;
		}

		cp::Gui::HelpMarker("Also toggled with the ToggleFirstPerson key. Off while the free camera is on.");

		if (ImGui::Checkbox("Turn towards fight targets", &Settings.LockOnTarget))
		{
			cp::Config::SetBool("FirstPerson", "LockOnTarget", Settings.LockOnTarget);
		}

		if (ImGui::Checkbox("Never occlude the player", &Settings.NeverOccludePlayer))
		{
			cp::Config::SetBool("FirstPerson", "NeverOccludePlayer", Settings.NeverOccludePlayer);
		}

		cp::Gui::HelpMarker("The player is never culled as occluded by other geometry, also outside first person. Always on in first person.");

		SliderSetting("Eye offset forward", "EyeForwardOffset", &Settings.EyeForwardOffset, -0.2f, 0.3f, "%.2f m", "Moves the camera forward from between the eyes.");
		SliderSetting("Eye offset up", "EyeUpOffset", &Settings.EyeUpOffset, -0.2f, 0.2f, "%.2f m", "Moves the camera up from between the eyes.");

		ImGui::SeparatorText("Head");

		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);

		if (ImGui::SliderFloat("Head cutoff", &Settings.HeadCutoff, 0.05f, 1.0f, "%.2f m"))
		{
			Reclassify = true;
		}

		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			cp::Config::SetFloat("FirstPerson", "HeadCutoff", Settings.HeadCutoff);
		}

		cp::Gui::HelpMarker("Meshes skinned only to bones higher than this below the head (head, hair, hood) only cast shadows in first person.");
		ImGui::Text("Shadow proxies: %d of %d player meshes", ProxyCount.load(), VisualCount.load());

		if (ImGui::TreeNode("Player meshes"))
		{
			std::lock_guard lock(MeshInfoMutex);

			if (ImGui::BeginTable("##Meshes", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit))
			{
				ImGui::TableSetupColumn("Mesh");
				ImGui::TableSetupColumn("Bones found");
				ImGui::TableSetupColumn("Lowest bone below head");
				ImGui::TableSetupColumn("Shadow proxy");
				ImGui::TableHeadersRow();

				for (size_t i = 0; i < MeshInfos.size(); i++)
				{
					const MeshInfo& info = MeshInfos[i];
					ImGui::TableNextColumn();
					ImGui::Text("%d", (int)i);
					ImGui::TableNextColumn();
					ImGui::Text("%d / %d", info.BonesFound, info.Bones);
					ImGui::TableNextColumn();

					if (info.BonesFound > 0)
					{
						ImGui::Text("%.2f m", -info.Lowest);
					}
					else
					{
						ImGui::TextDisabled("-");
					}

					ImGui::TableNextColumn();
					ImGui::TextUnformatted(info.Proxy ? "yes" : "");
				}

				ImGui::EndTable();
			}

			ImGui::TreePop();
		}

		ImGui::SeparatorText("Turning");

		const char* turnModes[] = { "Game", "Direct" };
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);

		if (ImGui::Combo("Turn mode", &Settings.TurnMode, turnModes, IM_ARRAYSIZE(turnModes)))
		{
			cp::Config::SetInt("FirstPerson", "TurnMode", Settings.TurnMode);
		}

		cp::Gui::HelpMarker("Game: the player turns towards the view at the game's own pace, which trails behind fast camera movements.\nDirect: while standing, walking or sneaking on the ground the player is turned towards the view directly.");

		ImGui::BeginDisabled(Settings.TurnMode != TurnModeDirect);
		SliderSetting("Turn speed", "TurnSpeed", &Settings.TurnSpeed, 90.0f, 2000.0f, "%.0f deg/s", "How fast the player turns towards the view in direct mode.");
		ImGui::Checkbox("Turn directly in every state (testing)", &Settings.TurnAlways);
		ImGui::EndDisabled();

		ImGui::TextDisabled("Ground stage %d, substate %d, feet %X, sprint %d", TurnStage.load(), TurnSubState.load(), TurnFeet.load(), (int)TurnSprint.load());
		ImGui::TextDisabled("Body to view %.1f deg, direct turn %s", TurnAngle.load(), TurnApplied.load() ? "on" : "off");
		ImGui::TextDisabled("Player unhidden %d times", UnhideCount.load());
	}
}

bool ModuleLoad()
{
	Settings.LockOnTarget = cp::Config::GetBool("FirstPerson", "LockOnTarget", true);
	Settings.NeverOccludePlayer = cp::Config::GetBool("FirstPerson", "NeverOccludePlayer", false);
	Settings.HeadCutoff = cp::Config::GetFloat("FirstPerson", "HeadCutoff", 0.3f);
	Settings.EyeForwardOffset = cp::Config::GetFloat("FirstPerson", "EyeForwardOffset", 0.0f);
	Settings.EyeUpOffset = cp::Config::GetFloat("FirstPerson", "EyeUpOffset", 0.0f);
	Settings.TurnMode = std::clamp(cp::Config::GetInt("FirstPerson", "TurnMode", TurnModeDirect), (int)TurnModeGame, (int)TurnModeDirect);
	Settings.TurnSpeed = cp::Config::GetFloat("FirstPerson", "TurnSpeed", 720.0f);

	QueryPerformanceFrequency(&Frequency);

	cp::Gui::AddPanel("First Person", RenderPanel);
	cp::Gui::AddKeybind("ToggleFirstPerson", VK_F7, ToggleKey);

	if (!cp::Patch::Jump(OcclusionAddr, OcclusionSize, &OcclusionStub, { 0xC6, 0x86, 0xF1, 0x00, 0x00, 0x00, 0x01 }))
	{
		cp::LogWarning("Player occlusion hook not installed, the player may be culled in first person");
	}

	if (!cp::Patch::Jump(DrawEntryAddr, DrawEntrySize, &DrawEntryStub, { 0x8B, 0x79, 0xF6, 0x8B, 0x97, 0xF0, 0x00, 0x00, 0x00 }))
	{
		cp::LogWarning("Player occlusion result hook not installed, the player may be culled in first person");
	}

	if (!cp::Patch::Jump(OcclusionQueryAddr, OcclusionQuerySize, &OcclusionQueryStub, { 0x3B, 0x05, 0x90, 0x65, 0x7D, 0x02, 0x73, 0x46 }))
	{
		cp::LogWarning("Player occlusion query hook not installed, the player may be culled in first person");
	}

	if (!cp::Patch::Jump(CameraUpdateAddr, CameraUpdateSize, &CameraUpdateStub, { 0xD9, 0x87, 0xC8, 0x00, 0x00, 0x00 }))
	{
		cp::LogWarning("First person camera not installed");
	}

	return true;
}
