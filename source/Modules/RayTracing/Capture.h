#pragma once

#include "Shared/Protocol.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Capture
{
	struct Camera
	{
		float Right[4];
		float Up[4];
		float Forward[4];
		float Eye[4];
	};

	struct Stats
	{
		uint32_t Draws;
		uint32_t Captured;
		// Skinned draws sent (deduplicated), skipped for an unsupported layout, skipped without a bone palette copy
		uint32_t Skinned;
		// Simulated draws sent (deduplicated), the same draws without their index buffer yet
		uint32_t Simulated;
		uint32_t SimulatedWaiting;
		uint32_t SkippedSkinned;
		uint32_t SkippedNoBones;
		uint32_t SkippedCameraAttached;
		// Alpha blended (transparent) draws
		uint32_t SkippedBlended;
		// Draws of perspective views other than the main view (the water reflection)
		uint32_t SkippedOtherViews;
		uint32_t MainPassDraws;
		uint32_t Passes;
		uint32_t SkippedUncaptured;
		uint32_t SkippedFormat;
		// Vertex shader without g_World in $Globals
		uint32_t SkippedNoWorld;
		uint32_t ShadersReflected;
		uint32_t ShadersWithWorld;
		uint32_t ShadersWithCamera;
		// CPU time spent in the DrawIndexed hook since the last frame, summed over all threads
		float HookMs;
	};

	// One distinct camera of the frame's draws (every pass sets its own vertex shader camera)
	struct CameraInfo
	{
		Camera Camera;
		uint32_t Draws;
		// World translation range of the draws that used it
		float Min[3];
		float Max[3];
	};

	bool Install();

	// While off the draw hook returns right away and captures nothing
	void SetEnabled(bool enabled);
	// Logs the next frame's skinned draws with their layouts and shader resources (Save view)
	void RequestSkinnedLog();
	// Writes the pixel shaders that cut holes (discard) of the next frames' draws to RayTracing_AlphaShaders.txt, with
	// their vertex shaders, layouts, textures and constants (Save view)
	void RequestAlphaLog();
	// Reads back the index buffers simulated meshes need, on the thread that presents
	void OnPresent();
	// g_EarthCurvatureParams and g_EarthCurvatureUpVector of the latest draw using them, false before the first
	// g_CurrentTime.x, g_WeatherInfo.w
	void GetWind(float constants[2]);
	bool GetEarthCurvature(float params[4], float up[4]);

	// The vertex shader camera of the shader bound in an OglESState (shader axes, not yet oriented, see TakeFrame's
	// caller). False if that shader has none.
	bool ReadCamera(const uint8_t* state, Camera& camera);

	// Moves the draws captured since the last call into items and the skinned ones into skinned (deduplicated: the
	// same mesh drawn with the same transform in several passes is one instance) and picks the frame's camera: the one
	// whose eye is closest to
	// referenceEye (the engine camera), or the one most draws used without a reference. cameras receives every
	// camera of the frame. noWorldShaders (optional) receives the shaders skipped for having no g_World, most drawn
	// first, with their draw count and $Globals variables. False if no camera was captured.
	// dynamicItems and dynamicPositions receive the simulated draws (cloth, soft bodies) and their vertices.
	bool TakeFrame(std::vector<rt::DrawItem>& items, std::vector<rt::SkinnedItem>& skinned, std::vector<rt::DynamicItem>& dynamicItems, std::vector<float>& dynamicPositions,
		Camera& camera, Stats& stats, const float* referenceEye, std::vector<CameraInfo>& cameras, std::vector<std::string>* noWorldShaders);
}
