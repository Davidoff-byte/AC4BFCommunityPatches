#pragma once

#include <cstdint>

struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

// Ray traced sun shadows, game side, see Shadows.cpp
namespace Shadows
{
	enum class Mode
	{
		Off,
		// The worker's visibility replaces the cascade shadow term
		RayTraced,
		// min(ray traced, game): characters keep their cascade shadows (skinned meshes aren't ray traced yet)
		Combined,
	};

	struct Stats
	{
		uint64_t Frame;
		uint64_t Done;
		uint32_t Width;
		uint32_t Height;
		uint32_t Composited;
		// Of the composited frames: traced in time for the frame itself, and same frame attempts the worker didn't
		// take in time (those used the newest earlier frame)
		uint32_t SameFrame;
		uint32_t Late;
		uint32_t Skipped;
		float TraceMs;
		// Where the last frame's camera came from: "view" (the GfxView matrix), "shader" or "draw list"
		const char* CameraSource;
		// Largest angle between the lighting pass' shader camera and the view camera over about a second, degrees
		float ShaderCameraError;
		const char* Problem;
		// Set while frames are skipped for a missing input
		const char* Waiting;
	};

	void SetMode(Mode mode);
	// Hand each frame to the worker right after the prepass and wait for its trace (no lag, no reprojection)
	void SetSameFrame(bool sameFrame);
	// Called in same frame mode at the lighting pass, before the frame is handed over: sends the frame's draws so its
	// trace uses its own scene
	void SetSceneCallback(void (*callback)(uint64_t frame));
	// rays per pixel spread over a sun disc of sunSize degrees
	void SetFlags(uint32_t flags, float normalBias, float depthBias, uint32_t rays, float sunSize);
	// Debugging: freeze = keep compositing the current traced frame, showRejected = shadow the pixels whose
	// reprojection is rejected instead of keeping the game's shadow there
	void SetDebug(bool freeze, bool showRejected);
	// Logs the next processed frame's inputs (Save view)
	void RequestLog();
	// The oriented draw list camera, used when the lighting pass' shader has no camera fields
	void SetFallbackCamera(const float right[4], const float up[4], const float forward[4], const float eye[4]);

	// Called by the shadow mask hook right after the game's lighting buffer pass, with mask = its output and view = the
	// GfxView being lit
	void OnLightingBuffer(const uint8_t* state, const uint8_t* view, ID3D11DeviceContext* context, ID3D11ShaderResourceView* mask);
	// Called before every Present
	void OnPresent();
	Stats GetStats();
}
