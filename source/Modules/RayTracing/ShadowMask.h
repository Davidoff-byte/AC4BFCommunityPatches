#pragma once

#include <cstdint>
#include <vector>

// The game's screen space sun shadow mask, see ShadowMask.cpp
namespace ShadowMask
{
	enum class TestMode
	{
		Off,
		// Clear the mask to 1 / 0 after the game wrote it, to see what it controls
		Lit,
		Shadowed,
	};

	bool Install();
	void SetTestMode(TestMode mode);
	// Logs the textures bound for the next sun light pass and dumps the shaders around it to RayTracing_Shaders.txt
	void RequestLog();
	// Called by the DrawIndexed hook (Capture.cpp) for the shader dump
	void OnDrawIndexed(const uint8_t* state);
	// Bit n set if the pixel shader bound in state reads texture slot n (from its reflection, cached per shader). All
	// bits if its bytecode is unknown.
	uint32_t GetPixelShaderTextures(const uint8_t* state);
	// The DXBC of a pixel shader (the ID3D11PixelShader bound at OglESState+972), false if it wasn't captured
	bool GetPixelShaderCode(const void* shader, std::vector<uint8_t>& code);
}
