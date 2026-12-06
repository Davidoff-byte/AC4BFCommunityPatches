#pragma once

#include <cstdint>

struct ID3D11ShaderResourceView;

// The alpha textures of alpha tested materials, streamed to the worker, see AlphaTextures.cpp
namespace AlphaTextures
{
	// The texture's id for a draw, from any render thread. 0 if the view can't be used. The worker may not have the data
	// yet, it treats the draw as opaque until then.
	uint32_t GetId(ID3D11ShaderResourceView* view);
	// Copies new textures on the immediate context and sends the finished copies, once per frame on the thread that
	// presents
	void OnPresent();
}
