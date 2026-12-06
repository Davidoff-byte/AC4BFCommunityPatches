#pragma once

// Debug renderer, see Renderer.cpp

#include <CommunityPatches/Module.h>
#include "DebugDraw.h"
#include <AC4/HookMath.h>
#include <dxgi.h>
#include <vector>

namespace RenderHelper
{
	void BuildBox(const HookMath::Vector4& halfExtents,
		const HookMath::PosQuat& transform,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		DirectX::FXMVECTOR color = DirectX::Colors::White);

	void BuildSphere(float radius,
		const HookMath::PosQuat& transform,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments = 16,
		int rings = 16,
		DirectX::FXMVECTOR color = DirectX::Colors::White);

	void BuildSphere(float radius,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments = 16,
		int rings = 16,
		DirectX::FXMVECTOR color = DirectX::Colors::White);

	void BuildCylinder(float radius,
		const HookMath::Vector4& top,
		const HookMath::Vector4& bottom,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments = 24,
		DirectX::FXMVECTOR color = DirectX::Colors::White);

	void BuildCapsule(const HookMath::Vector4& top,
		const HookMath::Vector4& bottom,
		float radius,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments = 24,
		int rings = 12,
		DirectX::FXMVECTOR color = DirectX::Colors::White);

	void BuildSpotLightCone(float littleAlpha,
		float bigAlpha,
		float nearDist,
		float farDist,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments = 32,
		DirectX::FXMVECTOR innerColor = DirectX::Colors::Yellow,
		DirectX::FXMVECTOR outerColor = DirectX::Colors::Orange);

	void BuildDirectionalLightArrow(std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		float shaftLength = 1.0f,
		float shaftRadius = 0.02f,
		float headLength = 0.25f,
		float headRadius = 0.1f,
		int segments = 8,
		DirectX::FXMVECTOR color = DirectX::Colors::White);
}

namespace Renderer
{
	extern bool init;
	extern ID3D11Device* pDevice;
	extern ID3D11DeviceContext* pContext;
	extern ID3D11RenderTargetView* mainRenderTargetView;
	extern ID3D11DepthStencilView* depthStencilView;

	bool Setup();
	void Render();
	void UpdateDepthStencilView(ID3D11DepthStencilView* newDSV);
	void QueueLiteRagdollCapsule(const HookMath::Transform& world, const HookMath::Transform& end1, const HookMath::Transform& end2, float height, float radius);
	bool HasQueuedCapsules();

	// Saves the back buffer to Screenshots\AC4BFSP_<date>.png in the game folder, see Screenshot.cpp
	void Screenshot(IDXGISwapChain* pSwapChain);
}

namespace FireHook
{
	// Hooks scimitar::FireManager::RenderCallback, returns false if the patch was refused
	bool Install();
}
