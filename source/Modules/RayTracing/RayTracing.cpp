// Hardware ray tracing groundwork: the game's static scene in a DXR acceleration structure, for ray traced sun shadows.
// Ported from the standalone AC4RT prototype.
//
// NVIDIA's driver doesn't expose DXR to 32-bit processes, so the ray tracing runs in RayTracingWorker.exe (x64, next
// to this module). The module captures the game's static geometry and per frame draw list (Capture.cpp) and streams
// them to the worker over shared memory (Bridge.cpp), which builds a BLAS per mesh and a TLAS per frame.
//
// Current stage: validating the acceleration structure. "Save view" has the worker trace primary rays from the game's
// camera and write CommunityPatches\RayTracingView.bmp, which should match the game's view. The shadow pass comes
// after that matches.
//
// The prototype's garbage views came from the draw hook dropping DrawIndexed's start index and base vertex: every
// submesh was built from the start of its index buffer. The worker now also validates every index on the CPU before
// anything reaches the GPU, and logs DRED output if its device is removed.

#include "AlphaTextures.h"
#include "Bridge.h"
#include "Capture.h"
#include "ShadowMask.h"
#include "Shadows.h"

#include <AC4/Camera2.h>
#include <CommunityPatches/Module.h>
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <mutex>

CP_MODULE("RayTracing", "0.1.0", CP_CATEGORY_GRAPHICS, "DXR acceleration structure of the scene (x64 worker), groundwork for ray traced shadows")

namespace
{
	struct
	{
		bool Enabled = true;
		bool DebugLayer = false;
		bool GpuValidation = false;
		int MaxNewBlasPerFrame = 64;
		int MaxNewTrianglesPerFrame = 500000;
		float MaxMeshExtent = 4000.0f;
		int EvictAfterFrames = 1800;
		bool FlipX = false;
		bool FlipY = false;
		int ShadowMode = (int)Shadows::Mode::Off;
		bool ShadowBackfaces = true;
		bool SameFrame = true;
		float NormalBias = 0.05f;
		float DepthBias = 0.0005f;
		int ShadowRays = 4;
		float SunSize = 1.0f;
		float WindDistance = 100.0f;
	} Settings;

	bool Running = false;
	bool Paused = false;
	int MaskTest = 0;
	bool KeepOtherLods = false;
	bool SolidAlpha = false;

	// Entity flags at +0x50, bit 25 = Shadow Caster: on from the constructor, then read from the data by Entity_FastLoad.
	// Its last call (0x52A491) is redirected to set the flag again, before the entity's graphics node is built, because a
	// live change doesn't reliably reach a built node's pass mask (see sub_882020, sub_8818F0). esi = the entity.
	constexpr uintptr_t EntityFastLoadEndCallAddr = 0x52A491;
	bool ForceShadowCasters = false;
	volatile LONG ForcedShadowCasters = 0;
	uintptr_t EntityFastLoadEndOriginal = 0;

	__declspec(naked) void EntityFastLoadEndStub()
	{
		__asm
		{
			cmp byte ptr [ForceShadowCasters], 0
			je done
			test dword ptr [esi + 0x50], 0x2000000
			jnz done
			or dword ptr [esi + 0x50], 0x2000000
			lock inc dword ptr [ForcedShadowCasters]
		done:
			jmp dword ptr [EntityFastLoadEndOriginal]
		}
	}

	bool ShadowMaskInstalled = false;
	Capture::Stats LastStats = {};
	uint32_t LastItems = 0;
	uint32_t PushedFrames = 0;
	uint32_t DroppedFrames = 0;
	uint32_t LastCameras = 0;
	float LastEngineEye[3] = {};
	float LastEye[4] = {};
	float LastPresentMs = 0.0f;
	bool LastCameraNegated = false;
	// Set by Save view, the next frame logs its cameras
	volatile bool LogCameras = false;

	rt::WorkerSettings MakeWorkerSettings()
	{
		rt::WorkerSettings settings = {};
		settings.MaxNewBlasPerFrame = (uint32_t)Settings.MaxNewBlasPerFrame;
		settings.MaxNewTrianglesPerFrame = (uint32_t)Settings.MaxNewTrianglesPerFrame;
		settings.MaxMeshExtent = Settings.MaxMeshExtent;
		settings.EvictAfterFrames = (uint32_t)Settings.EvictAfterFrames;
		settings.FlipX = Settings.FlipX;
		settings.FlipY = Settings.FlipY;
		settings.WindDistance = Settings.WindDistance;
		settings.DebugFlags = (KeepOtherLods ? rt::WorkerDebugKeepOtherLods : 0u) | (SolidAlpha ? rt::WorkerDebugSolidAlpha : 0u);

		return settings;
	}

	void ApplyShadowFlags()
	{
		Shadows::SetFlags(Settings.ShadowBackfaces ? rt::ShadowBackfaces : 0u, Settings.NormalBias, Settings.DepthBias, (uint32_t)Settings.ShadowRays,
			Settings.SunSize);
	}

	// The frame's draws go to the worker once per frame: at the lighting pass in same frame mode (the trace of a frame
	// then uses the frame's own scene, moving objects like the ship and NPCs were a frame off), else at Present.
	// shadowFrame = the shadow frame the scene belongs to, 0 at Present.
	std::mutex SceneMutex;
	std::atomic<bool> SceneSubmitted = false;

	void SubmitScene(uint64_t shadowFrame)
	{
		LARGE_INTEGER start;
		QueryPerformanceCounter(&start);

		// The engine camera picks which pass's vertex shader camera is the main view
		float engineEye[3] = {};
		HookMath::Vector4 engineDirection = {};
		bool engineValid = false;

		if (Camera2* engineCamera = Camera2::GetCurrentCamera())
		{
			engineEye[0] = engineCamera->m_Position.x;
			engineEye[1] = engineCamera->m_Position.y;
			engineEye[2] = engineCamera->m_Position.z;
			Camera2::GetViewDir(&engineDirection);
			engineValid = true;
		}

		static std::vector<rt::DrawItem> items;
		static std::vector<rt::SkinnedItem> skinned;
		static std::vector<rt::DynamicItem> dynamicItems;
		static std::vector<float> dynamicPositions;
		static std::vector<Capture::CameraInfo> cameras;
		static std::vector<std::string> noWorldShaders;
		bool logging = LogCameras;
		Capture::Camera camera;
		bool cameraValid = Capture::TakeFrame(items, skinned, dynamicItems, dynamicPositions, camera, LastStats, engineValid ? engineEye : nullptr, cameras, logging ? &noWorldShaders : nullptr);
		// Passes without the camera fields (most of them in some areas) leave a zero camera
		cameraValid = cameraValid && (camera.Eye[0] != 0.0f || camera.Eye[1] != 0.0f || camera.Eye[2] != 0.0f);

		Capture::Camera chosen = camera;

		// The shader's eye axes are the view basis of a camera looking down -Z: the ray basis is the negated axes.
		// The engine's view direction decides, so a pass with the opposite convention still comes out right.
		if (cameraValid && engineValid)
		{
			float facing = camera.Forward[0] * engineDirection.x + camera.Forward[1] * engineDirection.y + camera.Forward[2] * engineDirection.z;
			LastCameraNegated = facing < 0.0f;

			if (LastCameraNegated)
			{
				for (int i = 0; i < 3; i++)
				{
					camera.Right[i] = -camera.Right[i];
					camera.Up[i] = -camera.Up[i];
					camera.Forward[i] = -camera.Forward[i];
				}
			}
		}

		if (cameraValid)
		{
			Shadows::SetFallbackCamera(camera.Right, camera.Up, camera.Forward, camera.Eye);
		}

		LastItems = (uint32_t)items.size();
		LastCameras = (uint32_t)cameras.size();
		memcpy(LastEngineEye, engineEye, sizeof(LastEngineEye));
		memcpy(LastEye, camera.Eye, sizeof(LastEye));

		if (logging)
		{
			LogCameras = false;
			cp::Log("Ray tracing: engine camera %s %.2f %.2f %.2f looking %.3f %.3f %.3f, %u cameras this frame, shader axes %s", engineValid ? "at" : "missing",
				engineEye[0], engineEye[1], engineEye[2], engineDirection.x, engineDirection.y, engineDirection.z, (unsigned)cameras.size(),
				LastCameraNegated ? "negated" : "used as is");
			cp::Log("Ray tracing: %u vertex shaders reflected, %u with g_World, %u with the camera; %u draws skipped without g_World",
				LastStats.ShadersReflected, LastStats.ShadersWithWorld, LastStats.ShadersWithCamera, LastStats.SkippedNoWorld);

			for (const std::string& shader : noWorldShaders)
			{
				cp::Log("  No g_World: %s", shader.c_str());
			}

			for (const Capture::CameraInfo& info : cameras)
			{
				const Capture::Camera& c = info.Camera;
				cp::Log("  %s%4u draws, eye %.2f %.2f %.2f, forward %.3f %.3f %.3f, right %.3f %.3f %.3f, up %.3f %.3f %.3f, translations x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f",
					cameraValid && memcmp(&c, &chosen, sizeof(c)) == 0 ? "* " : "  ", info.Draws, c.Eye[0], c.Eye[1], c.Eye[2], c.Forward[0], c.Forward[1],
					c.Forward[2], c.Right[0], c.Right[1], c.Right[2], c.Up[0], c.Up[1], c.Up[2], info.Min[0], info.Max[0], info.Min[1], info.Max[1], info.Min[2],
					info.Max[2]);
			}
		}

		if (Bridge::PushFrame(items, skinned, dynamicItems, dynamicPositions, cameraValid ? &camera : nullptr, MakeWorkerSettings(), shadowFrame))
		{
			PushedFrames++;
		}
		else
		{
			DroppedFrames++;
		}

		LARGE_INTEGER end;
		LARGE_INTEGER frequency;
		QueryPerformanceCounter(&end);
		QueryPerformanceFrequency(&frequency);
		LastPresentMs = (float)((end.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart);
	}

	// From the lighting pass hook (Shadows.cpp), before the frame's shadow slot is published
	void OnSceneReady(uint64_t shadowFrame)
	{
		if (Paused)
		{
			return;
		}

		std::lock_guard lock(SceneMutex);
		SubmitScene(shadowFrame);
		SceneSubmitted = true;
	}

	void __cdecl OnPresent(void*, void*, CP_PresentPhase phase, int32_t)
	{
		if (phase != CP_PRESENT_BEFORE)
		{
			return;
		}

		// The shadows keep running while the capture is paused, the worker just stops getting new frames
		Shadows::OnPresent();
		AlphaTextures::OnPresent();
		Capture::OnPresent();
		bool submitted = SceneSubmitted.exchange(false);

		if (Paused || submitted)
		{
			return;
		}

		std::lock_guard lock(SceneMutex);
		SubmitScene(0);
	}

	const char* StatusText(uint32_t status)
	{
		switch (status)
		{
		case rt::StatusStarting:
			return "Starting";
		case rt::StatusRunning:
			return "Running";
		case rt::StatusUnsupported:
			return "No DXR capable GPU";
		case rt::StatusDeviceRemoved:
			return "GPU device removed, see RayTracingWorker.log";
		default:
			return "Stopped";
		}
	}

	void IntSetting(const char* label, const char* key, int* value, int minimum, int maximum, const char* help)
	{
		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::SliderInt(label, value, minimum, maximum))
		{
			cp::Config::SetInt("RayTracing", key, *value);
		}

		cp::Gui::HelpMarker(help);
	}

	bool BoolSetting(const char* label, const char* key, bool* value, const char* help)
	{
		bool changed = ImGui::Checkbox(label, value);

		if (changed)
		{
			cp::Config::SetBool("RayTracing", key, *value);
		}

		if (help)
		{
			cp::Gui::HelpMarker(help);
		}

		return changed;
	}

	void __cdecl RenderPanel(void*)
	{
		const rt::FrameHeader* header = Bridge::GetHeader();

		if (!Running || !header)
		{
			ImGui::TextUnformatted(Settings.Enabled ? "Not running, see the log." : "Disabled in the ini.");

			return;
		}

		const rt::WorkerStats& stats = header->Stats;
		bool workerRunning = Bridge::IsWorkerRunning();

		ImGui::SeparatorText("Worker");
		ImGui::Text("Status: %s", workerRunning ? StatusText(stats.Status) : "Worker process exited, see RayTracingWorker.log");
		ImGui::Text("Frames: %llu, GPU %.2f ms", (unsigned long long)stats.Frames, stats.GpuMs);
		ImGui::Text("Instances: %u (%u kept from earlier frames), BLAS: %u (%u MB), waiting: %u", stats.Instances, stats.PersistedInstances, stats.BlasCount,
			stats.BlasMB, stats.PendingMeshes);
		ImGui::Text("Skinned: %u instances of %u meshes, %.2f ms CPU to record", stats.SkinnedInstances, stats.SkinnedMeshes, stats.SkinningMs);
		ImGui::Text("Cloth: %u instances", stats.DynamicInstances);
		ImGui::Text("Wind: %u static instances swaying", stats.WindInstances);
		ImGui::Text("Alpha tested: %u instances, %u meshes, %u textures (%u MB)", stats.AlphaInstances, stats.AlphaMeshes, stats.AlphaTextures, stats.AlphaTextureMB);
		ImGui::Text("Skipped meshes: %u (%u out of range, %u too large, %u invisible walls and proxies)", stats.Banned, stats.BannedOutOfRange, stats.BannedExtent,
			stats.BannedFlat);

		Bridge::StreamStats stream = Bridge::GetStreamStats();
		ImGui::Text("Geometry: %u buffers in the worker (%u MB), %u live in the game", stats.GeometryCount, stats.GeometryMB, stream.Buffers);

		if (stream.Refused || stream.QueuedBytes)
		{
			ImGui::Text("Backlog: %.1f MB, %u buffers not streamed", stream.QueuedBytes / (1024.0 * 1024.0), stream.Refused);
		}

		ImGui::SeparatorText("Capture");

		if (ImGui::Checkbox("Pause", &Paused))
		{
			Capture::SetEnabled(!Paused);
		}

		cp::Gui::HelpMarker("Stops capturing draws and sending frames to the worker, to compare the frame rate.");
		ImGui::Text("Draws: %u, captured %u, unique %u", LastStats.Draws, LastStats.Captured, LastItems);
		ImGui::Text("Skinned draws: %u sent, %u with an unsupported layout, %u without bones", LastStats.Skinned, LastStats.SkippedSkinned,
			LastStats.SkippedNoBones);
		ImGui::Text("Cloth draws: %u sent, %u waiting for their indices", LastStats.Simulated, LastStats.SimulatedWaiting);
		ImGui::Text("Skipped draws: %u transparent, %u camera attached, %u dynamic geometry, %u unknown layout, %u shader without g_World",
			LastStats.SkippedBlended, LastStats.SkippedCameraAttached, LastStats.SkippedUncaptured, LastStats.SkippedFormat, LastStats.SkippedNoWorld);
		ImGui::Text("Passes: %u, main view %u draws, %u draws of other views (reflection) left out, %u other LODs of main view draws left out", LastStats.Passes,
			LastStats.MainPassDraws, LastStats.SkippedOtherViews, header->Stats.LodDuplicates);
		ImGui::Text("CPU: %.2f ms in draw hooks, %.2f ms at present", LastStats.HookMs, LastPresentMs);
		ImGui::Text("Camera: %.1f %.1f %.1f (engine %.1f %.1f %.1f), %u cameras", LastEye[0], LastEye[1], LastEye[2], LastEngineEye[0], LastEngineEye[1],
			LastEngineEye[2], LastCameras);

		ImGui::SeparatorText("Validation view");
		ImGui::TextDisabled("Only affects the saved images, the game's own rendering is unchanged for now.");
		BoolSetting("Flip X", "FlipX", &Settings.FlipX, nullptr);
		ImGui::SameLine();
		BoolSetting("Flip Y", "FlipY", &Settings.FlipY, nullptr);

		ImGui::BeginDisabled(!workerRunning || stats.Status != rt::StatusRunning);

		if (ImGui::Button("Save view"))
		{
			Bridge::RequestDump();
			ShadowMask::RequestLog();
			Shadows::RequestLog();
			Capture::RequestSkinnedLog();
			Capture::RequestAlphaLog();
			LogCameras = true;
		}

		ImGui::EndDisabled();
		cp::Gui::HelpMarker("Traces the acceleration structure from the game's camera and saves RayTracingView.bmp (distance), RayTracingView_Instances.bmp and RayTracingView_Triangles.bmp in the CommunityPatches folder. They should match what the game shows, minus characters and other moving objects. What the center rays hit is written to RayTracingWorker.log.");

		if (stats.DumpDone)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("Saved %u", stats.DumpDone);
		}

		ImGui::SeparatorText("Shadows");

		if (!ShadowMaskInstalled)
		{
			ImGui::TextUnformatted("The shadow mask hook failed, see the log.");
		}

		ImGui::BeginDisabled(!ShadowMaskInstalled);
		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::Combo("Sun shadows", &Settings.ShadowMode, "Game\0Ray traced\0Combined\0"))
		{
			cp::Config::SetInt("RayTracing", "ShadowMode", Settings.ShadowMode);
			Shadows::SetMode((Shadows::Mode)Settings.ShadowMode);
		}

		cp::Gui::HelpMarker("Ray traced replaces the game's shadow maps. Combined keeps the game's shadows on top as well.");

		bool flagsChanged = BoolSetting("Shadow backfaces", "ShadowBackfaces", &Settings.ShadowBackfaces,
			"Surfaces facing away from the sun are shadowed without tracing a ray. Off traces them too.");
		ImGui::SetNextItemWidth(300.0f);
		flagsChanged |= ImGui::SliderFloat("Normal bias", &Settings.NormalBias, 0.0f, 0.5f, "%.3f m");
		cp::Gui::HelpMarker("How far rays start off the surface. Raise it if surfaces shadow themselves in stripes, lower it if shadows detach from their casters.");
		ImGui::SetNextItemWidth(300.0f);
		flagsChanged |= ImGui::SliderFloat("Distance bias", &Settings.DepthBias, 0.0f, 0.005f, "%.4f");
		cp::Gui::HelpMarker("Extra start offset per metre of distance from the camera, for the lower depth precision far away.");
		ImGui::SetNextItemWidth(300.0f);
		flagsChanged |= ImGui::SliderInt("Rays per pixel", &Settings.ShadowRays, 1, 16);
		cp::Gui::HelpMarker("Rays toward different points of the sun's disc, averaged into soft shadow edges. One ray gives hard edges that shimmer on detailed geometry.");
		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::SliderFloat("Wind distance", &Settings.WindDistance, 0.0f, 500.0f, "%.0f m"))
		{
			cp::Config::SetFloat("RayTracing", "WindDistance", Settings.WindDistance);
		}

		cp::Gui::HelpMarker("Plants and trees up to this far from the camera sway in the wind in the traced scene, like the rendered ones. Further away they stay still. 0 turns it off. Raising it costs frame rate in forests, see the Wind line above.");
		ImGui::SetNextItemWidth(300.0f);
		flagsChanged |= ImGui::SliderFloat("Sun size", &Settings.SunSize, 0.0f, 5.0f, "%.2f deg");
		cp::Gui::HelpMarker("Angular diameter of the sun's disc, the larger the softer the shadow edges. The real sun is 0.53 degrees.");

		if (flagsChanged)
		{
			cp::Config::SetFloat("RayTracing", "NormalBias", Settings.NormalBias);
			cp::Config::SetFloat("RayTracing", "DepthBias", Settings.DepthBias);
			cp::Config::SetInt("RayTracing", "ShadowRays", Settings.ShadowRays);
			cp::Config::SetFloat("RayTracing", "SunSize", Settings.SunSize);
			ApplyShadowFlags();
		}

		Shadows::Stats shadowStats = Shadows::GetStats();

		if (shadowStats.Problem)
		{
			ImGui::Text("Shadows disabled: %s", shadowStats.Problem);
		}
		else if (Settings.ShadowMode && shadowStats.Waiting)
		{
			ImGui::Text("Waiting for %s", shadowStats.Waiting);
		}
		else if (Settings.ShadowMode)
		{
			ImGui::Text("%ux%u, trace %.2f ms GPU (scene update %.2f ms), %s camera (shader camera off by %.1f deg)", shadowStats.Width,
				shadowStats.Height, shadowStats.TraceMs, header->Stats.GpuMs, shadowStats.CameraSource, shadowStats.ShaderCameraError);
		}

		// Frames per second the ray traced shadows were composited or the game's showed instead
		static uint32_t composited = 0, skipped = 0, sameFrame = 0, late = 0, shownComposited = 0, shownSkipped = 0, shownSameFrame = 0, shownLate = 0;
		static ULONGLONG countStart = 0;
		composited += shadowStats.Composited;
		skipped += shadowStats.Skipped;
		sameFrame += shadowStats.SameFrame;
		late += shadowStats.Late;

		if (GetTickCount64() - countStart >= 1000)
		{
			shownComposited = composited;
			shownSkipped = skipped;
			shownSameFrame = sameFrame;
			shownLate = late;
			composited = skipped = sameFrame = late = 0;
			countStart = GetTickCount64();
		}

		if (Settings.ShadowMode && !shadowStats.Problem)
		{
			ImGui::Text("Per second: %u frames ray traced (%u traced for the frame itself, %u late, the rest from an earlier frame), %u with the game's shadows",
				shownComposited, shownSameFrame, shownLate, shownSkipped);
		}

		if (BoolSetting("Same frame shadows", "SameFrame", &Settings.SameFrame,
			"Each frame waits for its own trace: no lag and no shifting of older shadows (which flickered on detailed surfaces). Costs about the trace time per frame. Off uses the newest earlier frame, reprojected."))
		{
			Shadows::SetSameFrame(Settings.SameFrame);
		}

		static bool freezeShadows = false;
		static bool showRejected = false;
		bool debugChanged = ImGui::Checkbox("Freeze ray traced shadows", &freezeShadows);
		cp::Gui::HelpMarker("Debugging: keeps showing the current traced frame. If something still flickers while frozen, the flicker doesn't come from the traced shadows.");
		debugChanged |= ImGui::Checkbox("Show rejected pixels", &showRejected);
		cp::Gui::HelpMarker("Debugging: pixels whose shadow can't be taken from the traced frame (seen at another depth there, or off screen) are drawn shadowed instead of keeping the game's shadow.");

		if (debugChanged)
		{
			Shadows::SetDebug(freezeShadows, showRejected);
		}

		ImGui::Checkbox("Keep other LODs", &KeepOtherLods);
		cp::Gui::HelpMarker("Debugging: objects the shadow cascades draw with another LOD than the main view stay in the scene, both LODs cast.");
		ImGui::Checkbox("Solid alpha tested meshes", &SolidAlpha);
		cp::Gui::HelpMarker("Debugging: alpha tested meshes cast solid shadows, their textures are ignored.");
		BoolSetting("Force shadow casters", "ForceShadowCasters", &ForceShadowCasters,
			"Every entity loaded from now on gets the Shadow Caster flag, so the game also draws it in its shadow cascades. Reload a save to apply it to what's already loaded.");
		ImGui::Text("Entities that had the flag off: %ld", ForcedShadowCasters);

		ImGui::SetNextItemWidth(300.0f);

		if (ImGui::Combo("Lighting buffer test", &MaskTest, "Off\0Fully lit\0Fully shadowed\0"))
		{
			ShadowMask::SetTestMode((ShadowMask::TestMode)MaskTest);
		}

		cp::Gui::HelpMarker("Overwrites the game's lighting buffer (ambient light and sun visibility) after it's drawn, for testing. Overrides the shadow mode while on.");
		ImGui::EndDisabled();

		ImGui::SeparatorText("Budget");
		IntSetting("New meshes per frame", "MaxNewBlasPerFrame", &Settings.MaxNewBlasPerFrame, 1, 512,
			"How many new meshes the worker builds per frame. Lower spreads the work after loading over more frames.");
		IntSetting("New triangles per frame", "MaxNewTrianglesPerFrame", &Settings.MaxNewTrianglesPerFrame, 10000, 4000000,
			"Triangle budget of the new meshes per frame.");
	}
}

bool ModuleLoad()
{
	Settings.Enabled = cp::Config::GetBool("RayTracing", "Enabled", true);
	Settings.DebugLayer = cp::Config::GetBool("RayTracing", "DebugLayer", false);
	Settings.GpuValidation = cp::Config::GetBool("RayTracing", "GpuValidation", false);
	Settings.MaxNewBlasPerFrame = std::clamp(cp::Config::GetInt("RayTracing", "MaxNewBlasPerFrame", 64), 1, 512);
	Settings.MaxNewTrianglesPerFrame = std::clamp(cp::Config::GetInt("RayTracing", "MaxNewTrianglesPerFrame", 500000), 10000, 4000000);
	Settings.MaxMeshExtent = cp::Config::GetFloat("RayTracing", "MaxMeshExtent", 4000.0f);
	Settings.EvictAfterFrames = std::max(cp::Config::GetInt("RayTracing", "EvictAfterFrames", 1800), 60);
	Settings.FlipX = cp::Config::GetBool("RayTracing", "FlipX", false);
	Settings.FlipY = cp::Config::GetBool("RayTracing", "FlipY", false);
	Settings.ShadowMode = std::clamp(cp::Config::GetInt("RayTracing", "ShadowMode", (int)Shadows::Mode::Off), 0, 2);
	Settings.ShadowBackfaces = cp::Config::GetBool("RayTracing", "ShadowBackfaces", true);
	Settings.SameFrame = cp::Config::GetBool("RayTracing", "SameFrame", true);
	Shadows::SetSameFrame(Settings.SameFrame);
	Settings.NormalBias = std::clamp(cp::Config::GetFloat("RayTracing", "NormalBias", 0.05f), 0.0f, 0.5f);
	Settings.DepthBias = std::clamp(cp::Config::GetFloat("RayTracing", "DepthBias", 0.0005f), 0.0f, 0.005f);
	Settings.ShadowRays = std::clamp(cp::Config::GetInt("RayTracing", "ShadowRays", 4), 1, 16);
	Settings.SunSize = std::clamp(cp::Config::GetFloat("RayTracing", "SunSize", 1.0f), 0.0f, 5.0f);
	ForceShadowCasters = cp::Config::GetBool("RayTracing", "ForceShadowCasters", false);
	Settings.WindDistance = std::clamp(cp::Config::GetFloat("RayTracing", "WindDistance", 100.0f), 0.0f, 500.0f);
	Shadows::SetMode((Shadows::Mode)Settings.ShadowMode);
	ApplyShadowFlags();

	cp::Gui::AddPanel("Ray Tracing", RenderPanel);

	if (!Settings.Enabled)
	{
		return true;
	}

	std::filesystem::path directory = cp::GetDirectory();

	Bridge::Options options;
	options.WorkerPath = directory / L"modules" / L"RayTracingWorker.exe";
	options.LogPath = directory / L"RayTracingWorker.log";
	options.DumpPath = directory / L"RayTracingView.bmp";
	options.DebugLayer = Settings.DebugLayer;
	options.GpuValidation = Settings.GpuValidation;

	// The channels have to exist before the hooks stream the first buffer
	if (!Bridge::Start(options))
	{
		return true;
	}

	if (!Capture::Install())
	{
		return true;
	}

	ShadowMaskInstalled = ShadowMask::Install();
	EntityFastLoadEndOriginal = reinterpret_cast<uintptr_t>(cp::Patch::Call(EntityFastLoadEndCallAddr, &EntityFastLoadEndStub));

	cp::Gui::AddPresentCallback(OnPresent);
	Shadows::SetSceneCallback(OnSceneReady);
	Running = true;
	cp::Log("Ray tracing: capturing, worker log at %s", options.LogPath.string().c_str());

	return true;
}
