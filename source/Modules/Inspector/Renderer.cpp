// Debug renderer: draws navigation meshes, the loading grids, collision shapes, lights, guidance system objects,
// entity gizmos and lite ragdoll capsules into the game's frame with D3D11. Ported from AC4Tweaker's
// Scimitar\Renderer.cpp.
//
// It is drawn from scimitar::FireManager::RenderCallback (0x804ED0), after its setup code but before
// GetEnableMenusAndHUDs, so it sits under the HUD and the HUD toggle doesn't hide it. The game's render target is the
// one bound at that point, occlusion uses a copy of the game's depth buffer (taken from the GfxDirectDisplay context)
// so the game's own depth state isn't touched, and the whole D3D11 pipeline state is saved and restored around it.

#include "Renderer.h"
#include "InspectorModule.h"
#include "GameView.h"
#include "Reflection.h"
#include <AC4/Scimitar/World/World.h>
#include <AC4/Scimitar/ObjectShape.h>
#include <AC4/Scimitar/Entity/Entity.h>
#include <AC4/Scimitar/Entity/Components/PhysicComponent.h>
#include <AC4/Scimitar/Entity/Components/VisualComponent.h>
#include <AC4/Scimitar/Entity/Components/GuidanceSystemComponent.h>
#include <AC4/Scimitar/Navigation/NavMeshManager.h>
#include <AC4/GraphicObject.h>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>

namespace RenderHelper
{
	void BuildBox(const HookMath::Vector4& halfExtents,
		const HookMath::PosQuat& transform,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		DirectX::FXMVECTOR color)
	{
		vertices.clear();
		indices.clear();

		HookMath::Vector3 corners[8] =
		{
			{ -halfExtents.x, -halfExtents.y, -halfExtents.z },
			{ -halfExtents.x, -halfExtents.y,  halfExtents.z },
			{ -halfExtents.x,  halfExtents.y, -halfExtents.z },
			{ -halfExtents.x,  halfExtents.y,  halfExtents.z },
			{  halfExtents.x, -halfExtents.y, -halfExtents.z },
			{  halfExtents.x, -halfExtents.y,  halfExtents.z },
			{  halfExtents.x,  halfExtents.y, -halfExtents.z },
			{  halfExtents.x,  halfExtents.y,  halfExtents.z }
		};

		HookMath::Quaternion rot = transform.m_Quat;
		HookMath::Vector3 pos = { transform.m_Pos.x, transform.m_Pos.y, transform.m_Pos.z };

		for (int i = 0; i < 8; i++)
		{
			HookMath::Vector3 rotated = rot * corners[i];
			HookMath::Vector3 world = { rotated.x + pos.x, rotated.y + pos.y, rotated.z + pos.z };
			vertices.emplace_back(DebugDraw::VertexPositionColor({ world.x, world.y, world.z }, color));
		}

		static const uint16_t boxIndices[] =
		{
			0,1,2,2,1,3,
			4,6,5,6,7,5,
			0,4,1,1,4,5,
			2,3,6,3,7,6,
			0,2,4,2,6,4,
			1,5,3,3,5,7 
		};

		indices.insert(indices.end(), std::begin(boxIndices), std::end(boxIndices));
	}

	void BuildSphere(float radius,
		const HookMath::PosQuat& transform,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments,
		int rings,
		DirectX::FXMVECTOR color)
	{
		vertices.clear();
		indices.clear();

		HookMath::Quaternion rot = transform.m_Quat;
		HookMath::Vector3 pos = { transform.m_Pos.x, transform.m_Pos.y, transform.m_Pos.z };

		for (int y = 0; y <= rings; y++)
		{
			float v = (float)y / (float)rings;
			float theta = v * (float)PI;

			for (int x = 0; x <= segments; x++)
			{
				float u = (float)x / (float)segments;
				float phi = u * ((float)PI * 2.0f);

				float px = radius * sinf(theta) * cosf(phi);
				float py = radius * cosf(theta);
				float pz = radius * sinf(theta) * sinf(phi);

				HookMath::Vector3 local = { px, py, pz };
				HookMath::Vector3 rotated = rot * local;
				HookMath::Vector3 world = { rotated.x + pos.x, rotated.y + pos.y, rotated.z + pos.z };

				vertices.emplace_back(DebugDraw::VertexPositionColor({ world.x, world.y, world.z }, color));
			}
		}

		for (int y = 0; y < rings; y++)
		{
			for (int x = 0; x < segments; x++)
			{
				uint16_t i0 = (uint16_t)(y * (segments + 1) + x);
				uint16_t i1 = (uint16_t)(i0 + 1);
				uint16_t i2 = (uint16_t)(i0 + segments + 1);
				uint16_t i3 = (uint16_t)(i2 + 1);

				indices.push_back(i0);
				indices.push_back(i2);
				indices.push_back(i1);

				indices.push_back(i1);
				indices.push_back(i2);
				indices.push_back(i3);
			}
		}
	}

	void BuildSphere(float radius,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments,
		int rings,
		DirectX::FXMVECTOR color)
	{
		vertices.clear();
		indices.clear();

		for (int y = 0; y <= rings; y++)
		{
			float v = (float)y / (float)rings;
			float theta = v * (float)PI;

			for (int x = 0; x <= segments; x++)
			{
				float u = (float)x / (float)segments;
				float phi = u * ((float)PI * 2.0f);

				float px = radius * sinf(theta) * cosf(phi);
				float py = radius * cosf(theta);
				float pz = radius * sinf(theta) * sinf(phi);

				vertices.emplace_back(DebugDraw::VertexPositionColor({ px, py, pz }, color));
			}
		}

		for (int y = 0; y < rings; y++)
		{
			for (int x = 0; x < segments; x++)
			{
				uint16_t i0 = (uint16_t)(y * (segments + 1) + x);
				uint16_t i1 = (uint16_t)(i0 + 1);
				uint16_t i2 = (uint16_t)(i0 + segments + 1);
				uint16_t i3 = (uint16_t)(i2 + 1);

				indices.push_back(i0);
				indices.push_back(i2);
				indices.push_back(i1);

				indices.push_back(i1);
				indices.push_back(i2);
				indices.push_back(i3);
			}
		}
	}

	void BuildCylinder(float radius,
		const HookMath::Vector4& top,
		const HookMath::Vector4& bottom,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments,
		DirectX::FXMVECTOR color)
	{
		vertices.clear();
		indices.clear();

		HookMath::Vector3 topPos = { top.x, top.y, top.z };
		HookMath::Vector3 bottomPos = { bottom.x, bottom.y, bottom.z };

		HookMath::Vector3 axis = { topPos.x - bottomPos.x, topPos.y - bottomPos.y, topPos.z - bottomPos.z };
		axis = HookMath::Normalize(axis);

		HookMath::Vector3 up = { 0.0f, 1.0f, 0.0f };
		if (fabsf(HookMath::Dot(axis, up)) > 0.99f) {
			up = { 1.0f, 0.0f, 0.0f };
		}

		HookMath::Vector3 tangent = Normalize(Cross(up, axis));
		HookMath::Vector3 bitangent = Normalize(Cross(axis, tangent));

		int topStartIndex = 0;
		int bottomStartIndex = segments + 1;

		for (int i = 0; i <= segments; i++)
		{
			float theta = ((float)i / (float)segments) * ((float)PI * 2.0f);
			float cosT = cosf(theta);
			float sinT = sinf(theta);

			HookMath::Vector3 offset = tangent * cosT * radius + bitangent * sinT * radius;

			HookMath::Vector3 topVertex = { topPos.x + offset.x, topPos.y + offset.y, topPos.z + offset.z };
			HookMath::Vector3 bottomVertex = { bottomPos.x + offset.x, bottomPos.y + offset.y, bottomPos.z + offset.z };

			vertices.emplace_back(DebugDraw::VertexPositionColor({ topVertex.x, topVertex.y, topVertex.z }, color));
			vertices.emplace_back(DebugDraw::VertexPositionColor({ bottomVertex.x, bottomVertex.y, bottomVertex.z }, color));
		}

		int topCenterIndex = (int)vertices.size();
		vertices.emplace_back(DebugDraw::VertexPositionColor({ topPos.x, topPos.y, topPos.z }, color));

		int bottomCenterIndex = (int)vertices.size();
		vertices.emplace_back(DebugDraw::VertexPositionColor({ bottomPos.x, bottomPos.y, bottomPos.z }, color));

		for (int i = 0; i < segments; i++)
		{
			uint16_t top0 = (uint16_t)(i * 2);
			uint16_t bottom0 = (uint16_t)(i * 2 + 1);
			uint16_t top1 = (uint16_t)((i + 1) * 2);
			uint16_t bottom1 = (uint16_t)((i + 1) * 2 + 1);

			indices.push_back(top0);
			indices.push_back(bottom0);
			indices.push_back(top1);

			indices.push_back(top1);
			indices.push_back(bottom0);
			indices.push_back(bottom1);
		}

		for (int i = 0; i < segments; i++)
		{
			uint16_t top0 = (uint16_t)(i * 2);
			uint16_t top1 = (uint16_t)((i + 1) * 2);

			indices.push_back(topCenterIndex);
			indices.push_back(top0);
			indices.push_back(top1);
		}

		for (int i = 0; i < segments; i++)
		{
			uint16_t bottom0 = (uint16_t)(i * 2 + 1);
			uint16_t bottom1 = (uint16_t)((i + 1) * 2 + 1);

			indices.push_back(bottomCenterIndex);
			indices.push_back(bottom1);
			indices.push_back(bottom0);
		}
	}


	void BuildCapsule(const HookMath::Vector4& top,
		const HookMath::Vector4& bottom,
		float radius,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments,
		int rings,
		DirectX::FXMVECTOR color)
	{
		vertices.clear();
		indices.clear();

		HookMath::Vector3 axis = { top.x - bottom.x, top.y - bottom.y, top.z - bottom.z };
		float height = sqrtf(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
		HookMath::Vector3 dir = HookMath::Normalize(axis);

		HookMath::Vector3 up = { 0, 1, 0 };
		if (fabsf(HookMath::Dot(dir, up)) > 0.99f)
			up = { 1, 0, 0 };

		HookMath::Vector3 tangent = HookMath::Normalize(Cross(up, dir));
		HookMath::Vector3 bitangent = HookMath::Normalize(Cross(dir, tangent));

		HookMath::Vector3 cylTop = { top.x - dir.x * radius, top.y - dir.y * radius, top.z - dir.z * radius };
		HookMath::Vector3 cylBottom = { bottom.x + dir.x * radius, bottom.y + dir.y * radius, bottom.z + dir.z * radius };

		int baseIndex = 0;

		// Body
		for (int i = 0; i <= segments; i++)
		{
			float angle = (2.0f * (float)PI * i) / segments;
			float ca = cosf(angle);
			float sa = sinf(angle);

			HookMath::Vector3 circleDir = {
				tangent.x * ca + bitangent.x * sa,
				tangent.y * ca + bitangent.y * sa,
				tangent.z * ca + bitangent.z * sa
			};

			HookMath::Vector3 vBottom = {
				cylBottom.x + circleDir.x * radius,
				cylBottom.y + circleDir.y * radius,
				cylBottom.z + circleDir.z * radius
			};

			HookMath::Vector3 vTop = {
				cylTop.x + circleDir.x * radius,
				cylTop.y + circleDir.y * radius,
				cylTop.z + circleDir.z * radius
			};

			vertices.emplace_back(DebugDraw::VertexPositionColor({ vBottom.x, vBottom.y, vBottom.z }, color));
			vertices.emplace_back(DebugDraw::VertexPositionColor({ vTop.x, vTop.y, vTop.z }, color));
		}

		for (int i = 0; i < segments; i++)
		{
			int i0 = baseIndex + i * 2;
			int i1 = i0 + 1;
			int i2 = baseIndex + ((i + 1) % (segments + 1)) * 2;
			int i3 = i2 + 1;

			indices.push_back(i0);
			indices.push_back(i1);
			indices.push_back(i2);

			indices.push_back(i2);
			indices.push_back(i1);
			indices.push_back(i3);
		}

		baseIndex = static_cast<int>(vertices.size());

		// Top
		for (int r = 1; r <= rings; r++)
		{
			float theta = ((float)PI * 0.5f * r) / rings;
			float st = sinf(theta);
			float ct = cosf(theta);

			for (int i = 0; i <= segments; i++)
			{
				float angle = (2.0f * (float)PI * i) / segments;
				float ca = cosf(angle);
				float sa = sinf(angle);

				HookMath::Vector3 circleDir = {
					tangent.x * ca + bitangent.x * sa,
					tangent.y * ca + bitangent.y * sa,
					tangent.z * ca + bitangent.z * sa
				};

				HookMath::Vector3 pos = {
					cylTop.x + radius * (st * circleDir.x + ct * dir.x),
					cylTop.y + radius * (st * circleDir.y + ct * dir.y),
					cylTop.z + radius * (st * circleDir.z + ct * dir.z)
				};

				vertices.emplace_back(DebugDraw::VertexPositionColor({ pos.x, pos.y, pos.z }, color));
			}
		}

		int ringVerts = segments + 1;
		for (int r = 0; r < rings; r++)
		{
			for (int i = 0; i < segments; i++)
			{
				int i0 = baseIndex + r * ringVerts + i;
				int i1 = i0 + 1;
				int i2 = 0;
				int i3 = 0;

				if (r == 0)
				{
					i2 = (i * 2 + 1);
					i3 = (i * 2 + 3);
				}
				else
				{
					i2 = (baseIndex + (r - 1) * ringVerts + i);
					i3 = (i2 + 1);
				}

				indices.push_back(i0);
				indices.push_back(i2);
				indices.push_back(i1);

				indices.push_back(i1);
				indices.push_back(i2);
				indices.push_back(i3);
			}
		}

		baseIndex = static_cast<int>(vertices.size());

		// Bottom
		for (int r = 1; r <= rings; r++)
		{
			float theta = ((float)PI * 0.5f * r) / rings;
			float st = sinf(theta);
			float ct = cosf(theta);

			for (int i = 0; i <= segments; i++)
			{
				float angle = (2.0f * (float)PI * i) / segments;
				float ca = cosf(angle);
				float sa = sinf(angle);

				HookMath::Vector3 circleDir = {
					tangent.x * ca + bitangent.x * sa,
					tangent.y * ca + bitangent.y * sa,
					tangent.z * ca + bitangent.z * sa
				};

				HookMath::Vector3 pos = {
					cylBottom.x - radius * (st * circleDir.x + ct * dir.x),
					cylBottom.y - radius * (st * circleDir.y + ct * dir.y),
					cylBottom.z - radius * (st * circleDir.z + ct * dir.z)
				};

				vertices.emplace_back(DebugDraw::VertexPositionColor({ pos.x, pos.y, pos.z }, color));
			}
		}

		for (int r = 0; r < rings; r++)
		{
			for (int i = 0; i < segments; i++)
			{
				int i0 = baseIndex + r * ringVerts + i;
				int i1 = i0 + 1;
				int i2 = 0;
				int i3 = 0;

				if (r == 0)
				{
					i2 = (i * 2);
					i3 = (i * 2 + 2);
				}
				else
				{
					i2 = (baseIndex + (r - 1) * ringVerts + i);
					i3 = (i2 + 1);
				}

				indices.push_back(i0);
				indices.push_back(i1);
				indices.push_back(i2);

				indices.push_back(i1);
				indices.push_back(i3);
				indices.push_back(i2);
			}
		}
	}

	void BuildSpotLightCone(float littleAlpha,
		float bigAlpha,
		float nearDist,
		float farDist,
		std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		int segments,
		DirectX::FXMVECTOR innerColor,
		DirectX::FXMVECTOR outerColor)
	{
		vertices.clear();
		indices.clear();

		if (nearDist < 0.0f) nearDist = 0.0f;
		if (farDist <= nearDist) farDist = nearDist + 0.01f;

		float innerNearR = tanf(littleAlpha * 0.5f) * nearDist;
		float innerFarR = tanf(littleAlpha * 0.5f) * farDist;
		float outerNearR = tanf(bigAlpha * 0.5f) * nearDist;
		float outerFarR = tanf(bigAlpha * 0.5f) * farDist;

		for (int i = 0; i <= segments; i++)
		{
			float theta = (float)i / (float)segments * 2.0f * (float)PI;
			float cosT = cosf(theta);
			float sinT = sinf(theta);

			vertices.emplace_back(DebugDraw::VertexPositionColor({ innerNearR * cosT, nearDist, innerNearR * sinT }, innerColor));
			vertices.emplace_back(DebugDraw::VertexPositionColor({ innerFarR * cosT,  farDist,  innerFarR * sinT }, innerColor));

			vertices.emplace_back(DebugDraw::VertexPositionColor({ outerNearR * cosT, nearDist, outerNearR * sinT }, outerColor));
			vertices.emplace_back(DebugDraw::VertexPositionColor({ outerFarR * cosT,  farDist,  outerFarR * sinT }, outerColor));
		}

		for (int i = 0; i < segments; i++)
		{
			uint16_t on0 = (uint16_t)(i * 4 + 2);
			uint16_t of0 = (uint16_t)(i * 4 + 3);
			uint16_t on1 = (uint16_t)((i + 1) * 4 + 2);
			uint16_t of1 = (uint16_t)((i + 1) * 4 + 3);

			indices.push_back(on0);
			indices.push_back(of0);
			indices.push_back(on1);

			indices.push_back(on1);
			indices.push_back(of0);
			indices.push_back(of1);
		}

		for (int i = 0; i < segments; i++)
		{
			uint16_t in0 = (uint16_t)(i * 4 + 0);
			uint16_t if0 = (uint16_t)(i * 4 + 1);
			uint16_t in1 = (uint16_t)((i + 1) * 4 + 0);
			uint16_t if1 = (uint16_t)((i + 1) * 4 + 1);

			indices.push_back(in0);
			indices.push_back(if0);
			indices.push_back(in1);

			indices.push_back(in1);
			indices.push_back(if0);
			indices.push_back(if1);
		}
	}

	void BuildDirectionalLightArrow(std::vector<DebugDraw::VertexPositionColor>& vertices,
		std::vector<uint16_t>& indices,
		float shaftLength,
		float shaftRadius,
		float headLength,
		float headRadius,
		int segments,
		DirectX::FXMVECTOR color)
	{
		vertices.clear();
		indices.clear();

		for (int i = 0; i <= segments; i++)
		{
			float theta = (float)i / (float)segments * 2.0f * (float)PI;
			float x = cosf(theta);
			float z = sinf(theta);

			vertices.emplace_back(DebugDraw::VertexPositionColor({ x * shaftRadius, 0.0f, z * shaftRadius }, color));
			vertices.emplace_back(DebugDraw::VertexPositionColor({ x * shaftRadius, shaftLength, z * shaftRadius }, color));
		}

		for (int i = 0; i < segments; i++)
		{
			uint16_t i0 = (uint16_t)(i * 2);
			uint16_t i1 = (uint16_t)(i * 2 + 1);
			uint16_t i2 = (uint16_t)((i + 1) * 2);
			uint16_t i3 = (uint16_t)((i + 1) * 2 + 1);

			indices.push_back(i0);
			indices.push_back(i1);
			indices.push_back(i2);

			indices.push_back(i2);
			indices.push_back(i1);
			indices.push_back(i3);
		}

		uint16_t tipIndex = (uint16_t)vertices.size();
		vertices.emplace_back(DebugDraw::VertexPositionColor({ 0.0f, shaftLength + headLength, 0.0f }, color));

		uint16_t baseStart = (uint16_t)vertices.size();
		for (int i = 0; i <= segments; i++)
		{
			float theta = (float)i / (float)segments * 2.0f * (float)PI;
			float x = cosf(theta) * headRadius;
			float z = sinf(theta) * headRadius;
			vertices.emplace_back(DebugDraw::VertexPositionColor({ x, shaftLength, z }, color));
		}

		for (int i = 0; i < segments; i++)
		{
			indices.push_back(tipIndex);
			indices.push_back(baseStart + i);
			indices.push_back(baseStart + i + 1);
		}
	}
}

namespace Renderer
{
	using namespace DirectX;
	using namespace DebugDraw;
	using namespace Microsoft::WRL;

	bool init = false;

	ID3D11Device* pDevice = NULL;
	ID3D11DeviceContext* pContext = NULL;
	ID3D11RenderTargetView* mainRenderTargetView = NULL;
	ID3D11DepthStencilView* depthStencilView = NULL;
	UINT depthWidth = 0;
	UINT depthHeight = 0;
	DXGI_FORMAT depthFormat = DXGI_FORMAT_UNKNOWN;
	ID3D11InputLayout* inputLayout = NULL;
	std::unique_ptr<DebugDraw::CommonStates> states = NULL;
	std::unique_ptr<DebugDraw::BasicEffect> lineEffect = NULL;
	std::unique_ptr<DebugDraw::BasicEffect> gizmoEffect = NULL;
	std::unique_ptr<DebugDraw::PrimitiveBatch> lineBatch = NULL;
	std::unique_ptr<DebugDraw::PrimitiveBatch> gizmoBatch = NULL;

	DebugDraw::Vector4 GuidanceObjectColors[] =
	{
		DebugDraw::Vector4(0.8f, 0.8f, 0.8f, 1.0f),   // None - light gray
		DebugDraw::Vector4(1.0f, 0.0f, 0.0f, 1.0f),   // LedgeGrab - red
		DebugDraw::Vector4(0.0f, 1.0f, 0.0f, 1.0f),   // Beam - green
		DebugDraw::Vector4(0.0f, 0.0f, 1.0f, 1.0f),   // Ladder - blue
		DebugDraw::Vector4(1.0f, 0.5f, 0.0f, 1.0f),   // Pole - orange
		DebugDraw::Vector4(0.6f, 0.3f, 1.0f, 1.0f),   // Rope - purple
		DebugDraw::Vector4(0.0f, 1.0f, 1.0f, 1.0f),   // Surface - cyan
		DebugDraw::Vector4(1.0f, 1.0f, 0.0f, 1.0f),   // Kiosk - yellow
		DebugDraw::Vector4(0.8f, 0.2f, 0.2f, 1.0f),   // BoatPlank - dark red
		DebugDraw::Vector4(0.2f, 0.8f, 0.2f, 1.0f),   // BoatInnerEndEdge - dark green
		DebugDraw::Vector4(0.2f, 0.2f, 0.8f, 1.0f),   // BoatInnerSideEdge - dark blue
		DebugDraw::Vector4(0.8f, 0.4f, 0.0f, 1.0f),   // BoatMiddleEdge - burnt orange
		DebugDraw::Vector4(0.6f, 0.4f, 0.2f, 1.0f),   // HayStack - brown
		DebugDraw::Vector4(1.0f, 0.2f, 0.6f, 1.0f),   // LedgeGrabHandsOnly - pink
		DebugDraw::Vector4(0.5f, 0.0f, 0.5f, 1.0f),   // Fork_Hangfork - deep purple
		DebugDraw::Vector4(0.0f, 0.5f, 0.5f, 1.0f),   // Fork_Hangwall - teal
		DebugDraw::Vector4(0.4f, 0.4f, 0.4f, 1.0f),   // Parallel - medium gray
		DebugDraw::Vector4(0.7f, 0.7f, 0.2f, 1.0f),   // HorizontalParallel - olive
		DebugDraw::Vector4(0.9f, 0.3f, 0.7f, 1.0f),   // LedgeGrabPole - magenta-pink
		DebugDraw::Vector4(0.3f, 0.9f, 0.7f, 1.0f),   // PassOver - aqua-mint
		DebugDraw::Vector4(0.0f, 0.3f, 0.7f, 1.0f),   // UnderwaterRope - deep sea blue
		DebugDraw::Vector4(0.7f, 0.3f, 0.0f, 1.0f),   // HorizontalRope - dark orange
		DebugDraw::Vector4(0.9f, 0.9f, 0.4f, 1.0f),   // LedgeLookDown - pale yellow
	};

	bool Setup()
	{
		if (init)
		{
			return true;
		}

		if (!pDevice || !pContext)
		{
			return false;
		}

		lineBatch = std::make_unique<DebugDraw::PrimitiveBatch>(pContext);
		gizmoBatch = std::make_unique<DebugDraw::PrimitiveBatch>(pContext);
		lineEffect = std::make_unique<DebugDraw::BasicEffect>(pDevice);
		gizmoEffect = std::make_unique<DebugDraw::BasicEffect>(pDevice);
		states = std::make_unique<DebugDraw::CommonStates>(pDevice);

		if (!lineEffect->IsValid() || !gizmoEffect->IsValid() || !states->IsValid())
		{
			return false;
		}

		void const* shaderByteCode;
		size_t byteCodeLength;

		lineEffect->GetVertexShaderBytecode(&shaderByteCode, &byteCodeLength);

		HRESULT hr = pDevice->CreateInputLayout(
			DebugDraw::VertexPositionColor::InputElements,
			DebugDraw::VertexPositionColor::InputElementCount,
			shaderByteCode, byteCodeLength,
			&inputLayout
		);

		if (FAILED(hr))
		{
			return false;
		}

		lineEffect->SetWorld(DebugDraw::Matrix::Identity);
		gizmoEffect->SetWorld(DebugDraw::Matrix::Identity);
		lineEffect->SetView(DebugDraw::Matrix::Identity);
		gizmoEffect->SetView(DebugDraw::Matrix::Identity);
		lineEffect->SetProjection(DebugDraw::Matrix::Identity);
		gizmoEffect->SetProjection(DebugDraw::Matrix::Identity);

		init = true;

		return true;
	}

	void RenderGizmo(HookMath::Transform* transform)
	{
		if (!transform)
		{
			return;
		}

		HookMath::Vector3 pos = HookMath::Vector3{ transform->M41, transform->M42, transform->M43 };
		HookMath::Vector3 dirx = HookMath::Vector3{ transform->M11 + pos.x, transform->M12 + pos.y, transform->M13 + pos.z };
		HookMath::Vector3 diry = HookMath::Vector3{ transform->M21 + pos.x, transform->M22 + pos.y, transform->M23 + pos.z };
		HookMath::Vector3 dirz = HookMath::Vector3{ transform->M31 + pos.x, transform->M32 + pos.y, transform->M33 + pos.z };

		pContext->IASetInputLayout(inputLayout);

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, nullptr);

		DebugDraw::VertexPositionColor vertX00(DebugDraw::Vector3(pos.x, pos.y, pos.z), DebugDraw::Vector4(1.0f * Settings.GizmoOpacity, 0.0f, 0.0f, Settings.GizmoOpacity));
		DebugDraw::VertexPositionColor vertX01(DebugDraw::Vector3(dirx.x, dirx.y, dirx.z), DebugDraw::Vector4(1.0f * Settings.GizmoOpacity, 0.0f, 0.0f, Settings.GizmoOpacity));

		DebugDraw::VertexPositionColor vertY00(DebugDraw::Vector3(pos.x, pos.y, pos.z), DebugDraw::Vector4(0.0f, 1.0f * Settings.GizmoOpacity, 0.0f, Settings.GizmoOpacity));
		DebugDraw::VertexPositionColor vertY01(DebugDraw::Vector3(diry.x, diry.y, diry.z), DebugDraw::Vector4(0.0f, 1.0f * Settings.GizmoOpacity, 0.0f, Settings.GizmoOpacity));

		DebugDraw::VertexPositionColor vertZ00(DebugDraw::Vector3(pos.x, pos.y, pos.z), DebugDraw::Vector4(0.0f, 0.0f, 1.0f * Settings.GizmoOpacity, Settings.GizmoOpacity));
		DebugDraw::VertexPositionColor vertZ01(DebugDraw::Vector3(dirz.x, dirz.y, dirz.z), DebugDraw::Vector4(0.0f, 0.0f, 1.0f * Settings.GizmoOpacity, Settings.GizmoOpacity));

		gizmoBatch->DrawLine(vertX00, vertX01);
		gizmoBatch->DrawLine(vertY00, vertY01);
		gizmoBatch->DrawLine(vertZ00, vertZ01);
	}

	void DrawNavMesh(NavMesh* navMesh, DebugDraw::Vector4 color, DebugDraw::Vector3 offset)
	{
		std::vector<DebugDraw::VertexPositionColor> vertices2;

		vertices2.reserve(navMesh->m_VertexList.GetSize());

		for (int i = 0; i < navMesh->m_VertexList.GetSize(); ++i)
		{
			HookMath::Vector3* vertex = navMesh->m_VertexList.GetElement(i);

			vertices2.push_back(DebugDraw::VertexPositionColor(DebugDraw::Vector3(vertex->x + offset.x, vertex->y + offset.y, vertex->z + offset.z), color));
		}

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, (uint16_t*)navMesh->m_TriangleVertex.GetData(), navMesh->m_TriangleVertex.GetSize(), vertices2.data(), vertices2.size());
	}

	void DrawNavStaticMeshes(DebugDraw::Vector4 color, DebugDraw::Vector3 offset)
	{
		World* world = World::GetCurrentWorld();

		if (!world)
		{
			return;
		}

		NavigationManager* navigation = world->GetNavigationManagerComponent();

		if (!navigation)
		{
			return;
		}

		BigArray<NavMeshManager*> navMeshManagers = navigation->m_NavInfoManager.m_StaticNavMeshManagers;

		for (int i = 0; i < navMeshManagers.GetSize(); i++)
		{
			NavMeshManager* manager = *navMeshManagers.GetElement(i);

			if (!manager)
			{
				continue;
			}

			DebugDraw::Matrix m_world = *(DebugDraw::Matrix*)&manager->m_SpatialReferential.m_ReferentialMatrix;
			lineEffect->SetWorld(m_world);
			lineEffect->Apply(pContext);

			for (int j = 0; j < manager->m_NavigationMeshes.GetSize(); j++)
			{
				NavMesh* mesh = manager->m_NavigationMeshes.GetElement(j);

				if (!mesh || mesh->m_VertexList.GetSize() == 0 || mesh->m_TriangleVertex.GetSize() == 0)
				{
					continue;
				}

				DrawNavMesh(mesh, color, offset);
			}
		}
	}

	void DrawNavMovingMeshes(DebugDraw::Vector4 color, DebugDraw::Vector3 offset)
	{
		World* world = World::GetCurrentWorld();

		if (!world)
		{
			return;
		}

		NavigationManager* navigation = world->GetNavigationManagerComponent();

		if (!navigation)
		{
			return;
		}

		BigArray<NavMeshManager*> navMeshManagers = navigation->m_NavInfoManager.m_MovingNavMeshManagers;

		for (int i = 0; i < navMeshManagers.GetSize(); i++)
		{
			NavMeshManager* manager = *navMeshManagers.GetElement(i);

			if (!manager)
			{
				continue;
			}

			DebugDraw::Matrix m_world = *(DebugDraw::Matrix*)&manager->m_SpatialReferential.m_ReferentialMatrix;

			if (manager->m_SpatialReferential.m_ReferentialEntity.IsValid())
			{
				if (manager->m_SpatialReferential.m_ReferentialEntity.m_HandleContainer->m_Object)
				{
					BaseEntity* ent = (BaseEntity*)manager->m_SpatialReferential.m_ReferentialEntity.m_HandleContainer->m_Object;
					m_world = *(DebugDraw::Matrix*)&ent->m_GlobalMatrix;
				}
			}

			lineEffect->SetWorld(m_world);
			lineEffect->Apply(pContext);

			for (int j = 0; j < manager->m_NavigationMeshes.GetSize(); j++)
			{
				NavMesh* mesh = manager->m_NavigationMeshes.GetElement(j);

				if (!mesh || mesh->m_VertexList.GetSize() == 0 || mesh->m_TriangleVertex.GetSize() == 0)
				{
					continue;
				}

				DrawNavMesh(mesh, color, offset);
			}
		}
	}

	void RenderStaticNavMeshes()
	{
		pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->CullNone());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		DrawNavStaticMeshes(DebugDraw::Vector4(0.0f, 0.05f, 0.0f, 0.3f), DebugDraw::Vector3(0.0f, 0.0f, 0.01f));

		lineBatch->End();

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		DrawNavStaticMeshes(DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f), DebugDraw::Vector3(0.0f, 0.0f, 0.01f));

		lineBatch->End();
	}

	void RenderMovingNavMeshes()
	{
		pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->CullNone());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		DrawNavMovingMeshes(DebugDraw::Vector4(0.05f, 0.05f, 0.0f, 0.3f), DebugDraw::Vector3(0.0f, 0.0f, 0.01f));

		lineBatch->End();

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		DrawNavMovingMeshes(DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f), DebugDraw::Vector3(0.0f, 0.0f, 0.01f));

		lineBatch->End();
	}

	void RenderLongRangeGridCells(DebugDraw::Vector4 color, DebugDraw::Vector4 activeCellColor, DebugDraw::Vector4 playerCellColor)
	{
		World* currentWorld = World::GetCurrentWorld();

		if (!currentWorld)
		{
			return;
		}

		if (!currentWorld->m_LongRangeGrid.IsValid() || !currentWorld->m_LongRangeGrid.m_HandleContainer->m_Object)
		{
			return;
		}

		GridPartition* partition = (GridPartition*)currentWorld->m_LongRangeGrid.m_HandleContainer->m_Object;

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthNone(), 0);
		pContext->RSSetState(states->CullNone());

		lineEffect->SetWorld(DebugDraw::Matrix::Identity);

		lineEffect->Apply(pContext);

		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		Entity* player = (Entity*)Player::GetPlayer();

		if (player)
		{
			int playerCellX = (int)((player->m_GlobalMatrix.M41 - currentWorld->m_LongRangeGridLayout.m_BottomLeftX) / currentWorld->m_LongRangeGridLayout.m_CellSize);
			int playerCellY = (int)((player->m_GlobalMatrix.M42 - currentWorld->m_LongRangeGridLayout.m_BottomLeftY) / currentWorld->m_LongRangeGridLayout.m_CellSize);
			int playerCellCorner00X = currentWorld->m_LongRangeGridLayout.m_BottomLeftX + playerCellX * currentWorld->m_LongRangeGridLayout.m_CellSize;
			int playerCellCorner00Y = currentWorld->m_LongRangeGridLayout.m_BottomLeftY + playerCellY * currentWorld->m_LongRangeGridLayout.m_CellSize;
			int playerCellCorner01X = playerCellCorner00X;
			int playerCellCorner01Y = playerCellCorner00Y + currentWorld->m_LongRangeGridLayout.m_CellSize;
			int playerCellCorner02X = playerCellCorner00X + currentWorld->m_LongRangeGridLayout.m_CellSize;
			int playerCellCorner02Y = playerCellCorner00Y;
			int playerCellCorner03X = playerCellCorner00X + currentWorld->m_LongRangeGridLayout.m_CellSize;
			int playerCellCorner03Y = playerCellCorner00Y + currentWorld->m_LongRangeGridLayout.m_CellSize;

			VertexPositionColor corner00(DebugDraw::Vector3((float)playerCellCorner00X, (float)playerCellCorner00Y, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ), playerCellColor);
			VertexPositionColor corner01(DebugDraw::Vector3((float)playerCellCorner01X, (float)playerCellCorner01Y, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ), playerCellColor);
			VertexPositionColor corner02(DebugDraw::Vector3((float)playerCellCorner02X, (float)playerCellCorner02Y, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ), playerCellColor);
			VertexPositionColor corner03(DebugDraw::Vector3((float)playerCellCorner03X, (float)playerCellCorner03Y, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ), playerCellColor);

			lineBatch->DrawLine(corner00, corner03);
			lineBatch->DrawLine(corner01, corner02);

			if (currentWorld->m_LongRangeLoadingAdvisor && currentWorld->m_LongRangeLoadingAdvisor->m_LastLoadingDistance >= currentWorld->m_LongRangeGridLayout.m_CellSize)
			{
				int cellsInLoadingDistance = currentWorld->m_LongRangeLoadingAdvisor->m_LastLoadingDistance / currentWorld->m_LongRangeGridLayout.m_CellSize;
				int loadingDistance = currentWorld->m_LongRangeGridLayout.m_CellSize * cellsInLoadingDistance * 2 + currentWorld->m_LongRangeGridLayout.m_CellSize;
				int loadingCount = loadingDistance / currentWorld->m_LongRangeGridLayout.m_CellSize;
				int firstLoadedCellCorner00X = playerCellCorner00X - (currentWorld->m_LongRangeGridLayout.m_CellSize * cellsInLoadingDistance);
				int firstLoadedCellCorner00Y = playerCellCorner00Y - (currentWorld->m_LongRangeGridLayout.m_CellSize * cellsInLoadingDistance);

				for (int i = 0; i < loadingCount; i++)
				{
					for (int j = 0; j < loadingCount; j++)
					{
						int cellCorner00X = firstLoadedCellCorner00X + i * currentWorld->m_LongRangeGridLayout.m_CellSize;
						int cellCorner00Y = firstLoadedCellCorner00Y + j * currentWorld->m_LongRangeGridLayout.m_CellSize;
						int cellCorner01X = cellCorner00X;
						int cellCorner01Y = cellCorner00Y + currentWorld->m_LongRangeGridLayout.m_CellSize;
						int cellCorner02X = cellCorner00X + currentWorld->m_LongRangeGridLayout.m_CellSize;
						int cellCorner02Y = cellCorner00Y;
						int cellCorner03X = cellCorner00X + currentWorld->m_LongRangeGridLayout.m_CellSize;
						int cellCorner03Y = cellCorner00Y + currentWorld->m_LongRangeGridLayout.m_CellSize;

						if (cellCorner00X == playerCellCorner00X && cellCorner00Y == playerCellCorner00Y)
						{
							continue;
						}

						VertexPositionColor cellCorner00(DebugDraw::Vector3((float)cellCorner00X, (float)cellCorner00Y, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ), activeCellColor);
						VertexPositionColor cellCorner01(DebugDraw::Vector3((float)cellCorner01X, (float)cellCorner01Y, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ), activeCellColor);
						VertexPositionColor cellCorner02(DebugDraw::Vector3((float)cellCorner02X, (float)cellCorner02Y, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ), activeCellColor);
						VertexPositionColor cellCorner03(DebugDraw::Vector3((float)cellCorner03X, (float)cellCorner03Y, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ), activeCellColor);

						lineBatch->DrawLine(cellCorner00, cellCorner03);
						lineBatch->DrawLine(cellCorner01, cellCorner02);
					}
				}
			}
		}

		DebugDraw::Vector3 origin((float)currentWorld->m_LongRangeGridLayout.m_BottomLeftX, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftY, (float)currentWorld->m_LongRangeGridLayout.m_BottomLeftZ);
		DebugDraw::Vector3 xaxis((float)currentWorld->m_LongRangeGridLayout.m_GridDimensionLevel0 * currentWorld->m_LongRangeGridLayout.m_CellSize, 0.0f, 0.0f);
		DebugDraw::Vector3 yaxis(0.0f, (float)currentWorld->m_LongRangeGridLayout.m_GridDimensionLevel0 * currentWorld->m_LongRangeGridLayout.m_CellSize, 0.0f);

		size_t divisions = currentWorld->m_LongRangeGridLayout.m_GridDimensionLevel0;

		for (size_t i = 0; i <= divisions; ++i)
		{
			float fPercent = float(i) / float(divisions);

			DebugDraw::Vector3 scale = xaxis * fPercent + origin;

			VertexPositionColor v1(scale, color);
			VertexPositionColor v2(scale + yaxis, color);
			lineBatch->DrawLine(v1, v2);
		}

		for (size_t i = 0; i <= divisions; i++)
		{
			float fPercent = float(i) / float(divisions);

			DebugDraw::Vector3 scale = yaxis * fPercent + origin;

			VertexPositionColor v1(scale, color);
			VertexPositionColor v2(scale + xaxis, color);
			lineBatch->DrawLine(v1, v2);
		}

		lineBatch->End();
	}

	void RenderGridCells(DebugDraw::Vector4 color, DebugDraw::Vector4 activeCellColor, DebugDraw::Vector4 playerCellColor)
	{
		World* currentWorld = World::GetCurrentWorld();

		if (!currentWorld)
		{
			return;
		}

		if (!currentWorld->m_Grid.IsValid() || !currentWorld->m_Grid.m_HandleContainer->m_Object)
		{
			return;
		}

		GridPartition* partition = (GridPartition*)currentWorld->m_Grid.m_HandleContainer->m_Object;

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthNone(), 0);
		pContext->RSSetState(states->CullNone());

		lineEffect->SetWorld(DebugDraw::Matrix::Identity);

		lineEffect->Apply(pContext);

		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		Entity* player = (Entity*)Player::GetPlayer();

		if (player)
		{
			int playerCellX = (int)((player->m_GlobalMatrix.M41 - currentWorld->m_GridLayout.m_BottomLeftX) / currentWorld->m_GridLayout.m_CellSize);
			int playerCellY = (int)((player->m_GlobalMatrix.M42 - currentWorld->m_GridLayout.m_BottomLeftY) / currentWorld->m_GridLayout.m_CellSize);
			int playerCellCorner00X = currentWorld->m_GridLayout.m_BottomLeftX + playerCellX * currentWorld->m_GridLayout.m_CellSize;
			int playerCellCorner00Y = currentWorld->m_GridLayout.m_BottomLeftY + playerCellY * currentWorld->m_GridLayout.m_CellSize;
			int playerCellCorner01X = playerCellCorner00X;
			int playerCellCorner01Y = playerCellCorner00Y + currentWorld->m_GridLayout.m_CellSize;
			int playerCellCorner02X = playerCellCorner00X + currentWorld->m_GridLayout.m_CellSize;
			int playerCellCorner02Y = playerCellCorner00Y;
			int playerCellCorner03X = playerCellCorner00X + currentWorld->m_GridLayout.m_CellSize;
			int playerCellCorner03Y = playerCellCorner00Y + currentWorld->m_GridLayout.m_CellSize;

			VertexPositionColor corner00(DebugDraw::Vector3((float)playerCellCorner00X, (float)playerCellCorner00Y, (float)currentWorld->m_GridLayout.m_BottomLeftZ), playerCellColor);
			VertexPositionColor corner01(DebugDraw::Vector3((float)playerCellCorner01X, (float)playerCellCorner01Y, (float)currentWorld->m_GridLayout.m_BottomLeftZ), playerCellColor);
			VertexPositionColor corner02(DebugDraw::Vector3((float)playerCellCorner02X, (float)playerCellCorner02Y, (float)currentWorld->m_GridLayout.m_BottomLeftZ), playerCellColor);
			VertexPositionColor corner03(DebugDraw::Vector3((float)playerCellCorner03X, (float)playerCellCorner03Y, (float)currentWorld->m_GridLayout.m_BottomLeftZ), playerCellColor);

			lineBatch->DrawLine(corner00, corner03);
			lineBatch->DrawLine(corner01, corner02);

			if (currentWorld->m_LoadingAdvisor && currentWorld->m_LoadingAdvisor->m_LastLoadingDistance >= currentWorld->m_GridLayout.m_CellSize)
			{
				int cellsInLoadingDistance = currentWorld->m_LoadingAdvisor->m_LastLoadingDistance / currentWorld->m_GridLayout.m_CellSize;
				int loadingDistance = currentWorld->m_GridLayout.m_CellSize * cellsInLoadingDistance * 2 + currentWorld->m_GridLayout.m_CellSize;
				int loadingCount = loadingDistance / currentWorld->m_GridLayout.m_CellSize;
				int firstLoadedCellCorner00X = playerCellCorner00X - (currentWorld->m_GridLayout.m_CellSize * cellsInLoadingDistance);
				int firstLoadedCellCorner00Y = playerCellCorner00Y - (currentWorld->m_GridLayout.m_CellSize * cellsInLoadingDistance);

				for (int i = 0; i < loadingCount; i++)
				{
					for (int j = 0; j < loadingCount; j++)
					{
						int cellCorner00X = firstLoadedCellCorner00X + i * currentWorld->m_GridLayout.m_CellSize;
						int cellCorner00Y = firstLoadedCellCorner00Y + j * currentWorld->m_GridLayout.m_CellSize;
						int cellCorner01X = cellCorner00X;
						int cellCorner01Y = cellCorner00Y + currentWorld->m_GridLayout.m_CellSize;
						int cellCorner02X = cellCorner00X + currentWorld->m_GridLayout.m_CellSize;
						int cellCorner02Y = cellCorner00Y;
						int cellCorner03X = cellCorner00X + currentWorld->m_GridLayout.m_CellSize;
						int cellCorner03Y = cellCorner00Y + currentWorld->m_GridLayout.m_CellSize;

						if (cellCorner00X == playerCellCorner00X && cellCorner00Y == playerCellCorner00Y)
						{
							continue;
						}

						VertexPositionColor cellCorner00(DebugDraw::Vector3((float)cellCorner00X, (float)cellCorner00Y, (float)currentWorld->m_GridLayout.m_BottomLeftZ), activeCellColor);
						VertexPositionColor cellCorner01(DebugDraw::Vector3((float)cellCorner01X, (float)cellCorner01Y, (float)currentWorld->m_GridLayout.m_BottomLeftZ), activeCellColor);
						VertexPositionColor cellCorner02(DebugDraw::Vector3((float)cellCorner02X, (float)cellCorner02Y, (float)currentWorld->m_GridLayout.m_BottomLeftZ), activeCellColor);
						VertexPositionColor cellCorner03(DebugDraw::Vector3((float)cellCorner03X, (float)cellCorner03Y, (float)currentWorld->m_GridLayout.m_BottomLeftZ), activeCellColor);

						lineBatch->DrawLine(cellCorner00, cellCorner03);
						lineBatch->DrawLine(cellCorner01, cellCorner02);
					}
				}
			}
		}

		DebugDraw::Vector3 origin((float)currentWorld->m_GridLayout.m_BottomLeftX, (float)currentWorld->m_GridLayout.m_BottomLeftY, (float)currentWorld->m_GridLayout.m_BottomLeftZ);
		DebugDraw::Vector3 xaxis((float)currentWorld->m_GridLayout.m_GridDimensionLevel0 * currentWorld->m_GridLayout.m_CellSize, 0.0f, 0.0f);
		DebugDraw::Vector3 yaxis(0.0f, (float)currentWorld->m_GridLayout.m_GridDimensionLevel0 * currentWorld->m_GridLayout.m_CellSize, 0.0f);

		size_t divisions = currentWorld->m_GridLayout.m_GridDimensionLevel0;

		for (size_t i = 0; i <= divisions; ++i)
		{
			float fPercent = float(i) / float(divisions);

			DebugDraw::Vector3 scale = xaxis * fPercent + origin;

			VertexPositionColor v1(scale, color);
			VertexPositionColor v2(scale + yaxis, color);
			lineBatch->DrawLine(v1, v2);
		}

		for (size_t i = 0; i <= divisions; i++)
		{
			float fPercent = float(i) / float(divisions);

			DebugDraw::Vector3 scale = yaxis * fPercent + origin;

			VertexPositionColor v1(scale, color);
			VertexPositionColor v2(scale + xaxis, color);
			lineBatch->DrawLine(v1, v2);
		}

		lineBatch->End();
	}

	void DrawMeshShape(MeshShape* meshShape, bool wireframe)
	{
		std::vector<DebugDraw::VertexPositionColor> vertices2;
		std::map<int, DebugDraw::Vector4> colorMap;
		bool hasColors = false;

		vertices2.reserve(meshShape->m_Vertices.GetSize());

		if (meshShape->m_TriangleMaterialData.GetSize() > 0 && meshShape->m_IndicesMaterialData.GetSize() > 0 && !wireframe)
		{
			std::vector<DebugDraw::Vector4> colors;
			vertices2.reserve(meshShape->m_TriangleMaterialData.GetSize());

			for (int i = 0; i < meshShape->m_TriangleMaterialData.GetSize(); i++)
			{
				MeshShapeTriangleMaterialData* data = meshShape->m_TriangleMaterialData.GetElement(i);
				
				if (data->m_Material.IsValid() && data->m_Material.m_HandleContainer->m_Object)
				{
					CollisionMaterial* material = (CollisionMaterial*)data->m_Material.m_HandleContainer->m_Object;
					colors.emplace_back(DebugDraw::Vector4(material->m_Color.m_R / 255.0f, material->m_Color.m_G / 255.0f, material->m_Color.m_B / 255.0f, 0.5f));
				}
				else
				{
					colors.emplace_back(DebugDraw::Vector4(0.5f, 0.5f, 0.5f, 0.5f));
				}
			}

			for (int i = 0; i < meshShape->m_IndicesTriangles.GetSize(); i+=3)
			{
				uint16_t* triangle = meshShape->m_IndicesTriangles.GetElement(i);
				BYTE colorIndex = *meshShape->m_IndicesMaterialData.GetElement(i / 3);

				if (!colorMap.contains(triangle[0]))
				{
					colorMap.insert({ triangle[0], colors[colorIndex] });
				}

				if (!colorMap.contains(triangle[1]))
				{
					colorMap.insert({ triangle[1], colors[colorIndex] });
				}

				if (!colorMap.contains(triangle[2]))
				{
					colorMap.insert({ triangle[2], colors[colorIndex] });
				}
			}

			hasColors = true;
		}

		for (int i = 0; i < meshShape->m_Vertices.GetSize(); ++i)
		{
			HookMath::Vector3* vertex = meshShape->m_Vertices.GetElement(i);

			DebugDraw::Vector4 color = DebugDraw::Vector4(0.5f, 0.5f, 0.5f, 0.5f);

			if (hasColors && colorMap.contains(i))
			{
				color = colorMap[i];
			}

			if (wireframe)
			{
				color = DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
			}

			vertices2.push_back(DebugDraw::VertexPositionColor(DebugDraw::Vector3(vertex->x, vertex->y, vertex->z), color));
		}

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, (uint16_t*)meshShape->m_IndicesTriangles.GetData(), meshShape->m_IndicesTriangles.GetSize(), vertices2.data(), vertices2.size());
	}

	void RenderMeshShape(MeshShape* meshShape)
	{
		if (meshShape->m_Vertices.GetSize() == 0 || meshShape->m_IndicesTriangles.GetSize() == 0 || !meshShape->m_IndicesTriangles.GetData())
		{
			return;
		}

		pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->CullClockwise());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		DrawMeshShape(meshShape, false);

		lineBatch->End();

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		DrawMeshShape(meshShape, true);

		lineBatch->End();
	}

	void RenderCapsuleShape(CapsuleShape* capsuleShape)
	{
		if (!capsuleShape->m_Capsule)
		{
			return;
		}

		std::vector<DebugDraw::VertexPositionColor> capsuleVertices;
		std::vector<uint16_t> capsuleIndices;
		DebugDraw::Vector4 color(0.5f, 0.5f, 0.5f, 0.5f);

		if (capsuleShape->m_Material.IsValid() && capsuleShape->m_Material.m_HandleContainer->m_Object)
		{
			CollisionMaterial* material = (CollisionMaterial*)capsuleShape->m_Material.m_HandleContainer->m_Object;
			color.x = material->m_Color.m_R / 255.0f;
			color.y = material->m_Color.m_G / 255.0f;
			color.z = material->m_Color.m_B / 255.0f;
		}

		RenderHelper::BuildCapsule(capsuleShape->m_Capsule->m_Top, capsuleShape->m_Capsule->m_Bottom, capsuleShape->m_Capsule->m_Radius, capsuleVertices, capsuleIndices, 12, 6,  color);

		pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->CullCounterClockwise());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, capsuleIndices.data(), capsuleIndices.size(), capsuleVertices.data(), capsuleVertices.size());

		lineBatch->End();

		for (size_t i = 0; i < capsuleVertices.size(); i++)
		{
			capsuleVertices[i].color = DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
		}

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, capsuleIndices.data(), capsuleIndices.size(), capsuleVertices.data(), capsuleVertices.size());

		lineBatch->End();
	}

	void RenderBoxShape(BoxShape* boxShape)
	{
		if (!boxShape->m_Box || !boxShape->m_TransformShape)
		{
			return;
		}

		std::vector<DebugDraw::VertexPositionColor> boxVertices;
		std::vector<uint16_t> boxIndices;
		DebugDraw::Vector4 color(0.5f, 0.5f, 0.5f, 0.5f);

		if (boxShape->m_Material.IsValid() && boxShape->m_Material.m_HandleContainer->m_Object)
		{
			CollisionMaterial* material = (CollisionMaterial*)boxShape->m_Material.m_HandleContainer->m_Object;
			color.x = material->m_Color.m_R / 255.0f;
			color.y = material->m_Color.m_G / 255.0f;
			color.z = material->m_Color.m_B / 255.0f;
		}

		RenderHelper::BuildBox(boxShape->m_Box->m_HalfExtents, boxShape->m_TransformShape->m_Transform, boxVertices, boxIndices, color);

		pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->CullClockwise());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, boxIndices.data(), boxIndices.size(), boxVertices.data(), boxVertices.size());

		lineBatch->End();

		for (size_t i = 0; i < boxVertices.size(); i++)
		{
			boxVertices[i].color = DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
		}

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, boxIndices.data(), boxIndices.size(), boxVertices.data(), boxVertices.size());

		lineBatch->End();
	}

	void RenderSphereShape(SphereShape* sphereShape)
	{
		if (!sphereShape->m_Sphere || !sphereShape->m_TransformShape)
		{
			return;
		}

		std::vector<DebugDraw::VertexPositionColor> sphereVertices;
		std::vector<uint16_t> sphereIndices;
		DebugDraw::Vector4 color(0.5f, 0.5f, 0.5f, 0.5f);

		if (sphereShape->m_Material.IsValid() && sphereShape->m_Material.m_HandleContainer->m_Object)
		{
			CollisionMaterial* material = (CollisionMaterial*)sphereShape->m_Material.m_HandleContainer->m_Object;
			color.x = material->m_Color.m_R / 255.0f;
			color.y = material->m_Color.m_G / 255.0f;
			color.z = material->m_Color.m_B / 255.0f;
		}

		RenderHelper::BuildSphere(sphereShape->m_Sphere->m_Radius, sphereShape->m_TransformShape->m_Transform, sphereVertices, sphereIndices, 12, 12, color);

		pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->CullCounterClockwise());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, sphereIndices.data(), sphereIndices.size(), sphereVertices.data(), sphereVertices.size());

		lineBatch->End();

		for (size_t i = 0; i < sphereVertices.size(); i++)
		{
			sphereVertices[i].color = DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
		}

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, sphereIndices.data(), sphereIndices.size(), sphereVertices.data(), sphereVertices.size());

		lineBatch->End();
	}

	void RenderCylinderShape(CylinderShape* cylinderShape)
	{
		if (!cylinderShape->m_Cylinder)
		{
			return;
		}

		std::vector<DebugDraw::VertexPositionColor> cylinderVertices;
		std::vector<uint16_t> cylinderIndices;
		DebugDraw::Vector4 color(0.5f, 0.5f, 0.5f, 0.5f);

		if (cylinderShape->m_Material.IsValid() && cylinderShape->m_Material.m_HandleContainer->m_Object)
		{
			CollisionMaterial* material = (CollisionMaterial*)cylinderShape->m_Material.m_HandleContainer->m_Object;
			color.x = material->m_Color.m_R / 255.0f;
			color.y = material->m_Color.m_G / 255.0f;
			color.z = material->m_Color.m_B / 255.0f;
		}

		RenderHelper::BuildCylinder(cylinderShape->m_Cylinder->m_CylBaseRadiusFactorForHeightFieldCollisions, cylinderShape->m_Cylinder->m_Top, cylinderShape->m_Cylinder->m_Bottom, cylinderVertices, cylinderIndices, 12, color);

		pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthNone(), 0);
		pContext->RSSetState(states->CullClockwise());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, nullptr);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, cylinderIndices.data(), cylinderIndices.size(), cylinderVertices.data(), cylinderVertices.size());

		lineBatch->End();

		for (size_t i = 0; i < cylinderVertices.size(); i++)
		{
			cylinderVertices[i].color = DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f);
		}

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, cylinderIndices.data(), cylinderIndices.size(), cylinderVertices.data(), cylinderVertices.size());

		lineBatch->End();
	}

	void RenderObjectShape(ObjectShape* objectShape)
	{
		if (((int)objectShape->vftable) == 0x1E4E610)
		{
			RenderMeshShape((MeshShape*)objectShape);
		}
		else if (((int)objectShape->vftable) == 0x1E63B70)
		{
			RenderCapsuleShape((CapsuleShape*)objectShape);
		}
		else if (((int)objectShape->vftable) == 0x1E41528)
		{
			RenderBoxShape((BoxShape*)objectShape);
		}
		else if (((int)objectShape->vftable) == 0x1E57190)
		{
			RenderSphereShape((SphereShape*)objectShape);
		}
		else if (((int)objectShape->vftable) == 0x1E6D790)
		{
			RenderCylinderShape((CylinderShape*)objectShape);
		}
	}

	void RenderRigidBody(RigidBody* rigidBody)
	{
		if (rigidBody->m_Shape.IsValid() && rigidBody->m_Shape.m_HandleContainer->m_Object)
		{
			RenderObjectShape((ObjectShape*)rigidBody->m_Shape.m_HandleContainer->m_Object);
		}
	}

	void RenderCollisions(Entity* entity)
	{
		if (InertComponent* inertComponent = (InertComponent*)entity->GetComponentByType(InertComponent::GetStaticClassDescriptor()))
		{
			RenderRigidBody(&inertComponent->m_RigidBody);
		}

		if (RigidBodyComponent* rigidComponent = (RigidBodyComponent*)entity->GetComponentByType(RigidBodyComponent::GetStaticClassDescriptor()))
		{
			RenderRigidBody(&rigidComponent->m_RigidBody);
		}
	}

	void RenderOmniLight(OmniLight* light)
	{
		std::vector<DebugDraw::VertexPositionColor> lightVertices;
		std::vector<uint16_t> lightIndices;

		auto depthStencilState = states->DepthDefault();
		auto _depthStencilView = depthStencilView;

		if (Settings.DisplayLightsInFront)
		{
			depthStencilState = states->DepthNone();
			_depthStencilView = nullptr;
		}

		if (light->m_Near != 0.0f)
		{
			DebugDraw::Vector4 color(light->m_LightColor.m_R, light->m_LightColor.m_G, light->m_LightColor.m_B, 1.0f);
			RenderHelper::BuildSphere(light->m_Near, lightVertices, lightIndices, 8, 8, color);

			pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
			pContext->OMSetDepthStencilState(depthStencilState, 0);
			pContext->RSSetState(states->Wireframe());

			lineEffect->Apply(pContext);
			pContext->IASetInputLayout(inputLayout);

			lineBatch->Begin();

			pContext->OMSetRenderTargets(1, &mainRenderTargetView, _depthStencilView);

			lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, lightIndices.data(), lightIndices.size(), lightVertices.data(), lightVertices.size());

			lineBatch->End();
		}

		if (light->m_Far != 0.0f)
		{
			DebugDraw::Vector4 color(std::clamp(light->m_LightColor.m_R - 0.25f, 0.0f, 1.0f), std::clamp(light->m_LightColor.m_G - 0.25f, 0.0f, 1.0f), std::clamp(light->m_LightColor.m_B - 0.25f, 0.0f, 1.0f), 1.0f);
			RenderHelper::BuildSphere(light->m_Far, lightVertices, lightIndices, 8, 8, color);

			pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
			pContext->OMSetDepthStencilState(depthStencilState, 0);
			pContext->RSSetState(states->Wireframe());

			lineEffect->Apply(pContext);
			pContext->IASetInputLayout(inputLayout);

			lineBatch->Begin();

			pContext->OMSetRenderTargets(1, &mainRenderTargetView, _depthStencilView);

			lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, lightIndices.data(), lightIndices.size(), lightVertices.data(), lightVertices.size());

			lineBatch->End();
		}
	}

	void RenderSpotLight(SpotLight* light)
	{
		std::vector<DebugDraw::VertexPositionColor> lightVertices;
		std::vector<uint16_t> lightIndices;

		auto depthStencilState = states->DepthDefault();
		auto _depthStencilView = depthStencilView;

		if (Settings.DisplayLightsInFront)
		{
			depthStencilState = states->DepthNone();
			_depthStencilView = nullptr;
		}

		DebugDraw::Vector4 nearColor(light->m_LightColor.m_R, light->m_LightColor.m_G, light->m_LightColor.m_B, 1.0f);
		DebugDraw::Vector4 farColor(std::clamp(light->m_LightColor.m_R - 0.25f, 0.0f, 1.0f), std::clamp(light->m_LightColor.m_G - 0.25f, 0.0f, 1.0f), std::clamp(light->m_LightColor.m_B - 0.25f, 0.0f, 1.0f), 1.0f);
		RenderHelper::BuildSpotLightCone(light->m_LittleAlpha, light->m_BigAlpha, light->m_Near, light->m_Far, lightVertices, lightIndices, 24, nearColor, farColor);

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(depthStencilState, 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, _depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, lightIndices.data(), lightIndices.size(), lightVertices.data(), lightVertices.size());

		lineBatch->End();
	}

	void RenderDirectionalLight(DirectionalLight* light)
	{
		std::vector<DebugDraw::VertexPositionColor> lightVertices;
		std::vector<uint16_t> lightIndices;

		auto depthStencilState = states->DepthDefault();
		auto _depthStencilView = depthStencilView;

		if (Settings.DisplayLightsInFront)
		{
			depthStencilState = states->DepthNone();
			_depthStencilView = nullptr;
		}

		DebugDraw::Vector4 color(light->m_LightColor.m_R, light->m_LightColor.m_G, light->m_LightColor.m_B, 1.0f);
		RenderHelper::BuildDirectionalLightArrow(lightVertices, lightIndices, 3.0f, 0.075f, 0.75f, 0.3f, 8, color);

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(depthStencilState, 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, _depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, lightIndices.data(), lightIndices.size(), lightVertices.data(), lightVertices.size());

		lineBatch->End();
	}

	void RenderSunLight(SunLight* light)
	{
		std::vector<DebugDraw::VertexPositionColor> lightVertices;
		std::vector<uint16_t> lightIndices;

		auto depthStencilState = states->DepthDefault();
		auto _depthStencilView = depthStencilView;

		if (Settings.DisplayLightsInFront)
		{
			depthStencilState = states->DepthNone();
			_depthStencilView = nullptr;
		}

		DebugDraw::Vector4 color(light->m_LightColor.m_R, light->m_LightColor.m_G, light->m_LightColor.m_B, 1.0f);
		RenderHelper::BuildDirectionalLightArrow(lightVertices, lightIndices, 12.0f, 0.3f, 3.0f, 1.2f, 8, color);

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(depthStencilState, 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, _depthStencilView);

		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, lightIndices.data(), lightIndices.size(), lightVertices.data(), lightVertices.size());

		lineBatch->End();
	}

	void RenderLight(Light* light)
	{
		if (((int)light->vftable) == 0x2594A30)
		{
			RenderOmniLight((OmniLight*)light);
		}
		else if (((int)light->vftable) == 0x25949C8)
		{
			RenderSpotLight((SpotLight*)light);
		}
		else if (((int)light->vftable) == 0x2594A98)
		{
			RenderDirectionalLight((DirectionalLight*)light);
		}
		else if (((int)light->vftable) == 0x2594B68)
		{
			RenderSunLight((SunLight*)light);
		}
	}

	void RenderLights(Entity* entity)
	{
		if (Visual* visualComponent = (Visual*)entity->GetComponentByType(Visual::GetStaticClassDescriptor()))
		{
			if (visualComponent->m_Object.IsValid() && visualComponent->m_Object.m_HandleContainer->m_Object)
			{
				RenderLight((Light*)visualComponent->m_Object.m_HandleContainer->m_Object);
			}
		}
	}

	void RenderGuidanceSystem(GuidanceSystem* guidance)
	{
		if (guidance->m_GuidanceObjects.GetSize() == 0)
		{
			return;
		}

		auto depthStencilState = states->DepthDefault();
		auto _depthStencilView = depthStencilView;

		if (Settings.DisplayGuidanceSystemInFront)
		{
			depthStencilState = states->DepthNone();
			_depthStencilView = nullptr;
		}

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(depthStencilState, 0);
		pContext->RSSetState(states->Wireframe());

		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();

		pContext->OMSetRenderTargets(1, &mainRenderTargetView, _depthStencilView);

		float normalScale = 0.2f;

		for (int i = 0; i < guidance->m_GuidanceObjects.GetSize(); i++)
		{
			GuidanceObject* object = guidance->m_GuidanceObjects.GetElement(i);

			if (((int)object->m_Flags.m_Index0 * 3) > guidance->m_CompressPoints.GetSize() - 1 || ((int)object->m_Flags.m_Index1 * 3) > guidance->m_CompressPoints.GetSize() - 1)
			{
				continue;
			}

			WORD* point0 = guidance->m_CompressPoints.GetElement(object->m_Flags.m_Index0 * 3);
			WORD* point1 = guidance->m_CompressPoints.GetElement(object->m_Flags.m_Index1 * 3);

			DebugDraw::Vector3 pos1((point0[0] / 200.0f) - 163.84f, (point0[1] / 200.0f) - 163.84f, (point0[2] / 200.0f) - 163.84f);
			DebugDraw::Vector3 pos2((point1[0] / 200.0f) - 163.84f, (point1[1] / 200.0f) - 163.84f, (point1[2] / 200.0f) - 163.84f);

			DebugDraw::VertexPositionColor vert0(pos1, GuidanceObjectColors[object->GetType()]);
			DebugDraw::VertexPositionColor vert1(pos2, GuidanceObjectColors[object->GetType()]);

			lineBatch->DrawLine(vert0, vert1);

			HookMath::Vector4 normal0 = {};
			HookMath::Vector4 normal1 = {};

			object->GetNormal0(&normal0);
			object->GetNormal1(&normal1);

			DebugDraw::Vector3 normal0Pos(pos1.x + normal0.x * normalScale, pos1.y + normal0.y * normalScale, pos1.z + normal0.z * normalScale);
			DebugDraw::VertexPositionColor normal0Vert0(pos1, DebugDraw::Vector4(1.0f, 1.0f, 1.0f, 1.0f));
			DebugDraw::VertexPositionColor normal0Vert1(normal0Pos, DebugDraw::Vector4(1.0f, 1.0f, 1.0f, 1.0f));
			lineBatch->DrawLine(normal0Vert0, normal0Vert1);
			
			DebugDraw::Vector3 normal1Pos(pos2.x + normal1.x * normalScale, pos2.y + normal1.y * normalScale, pos2.z + normal1.z * normalScale);
			DebugDraw::VertexPositionColor normal1Vert0(pos2, DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f));
			DebugDraw::VertexPositionColor normal1Vert1(normal1Pos, DebugDraw::Vector4(0.0f, 0.0f, 0.0f, 1.0f));
			lineBatch->DrawLine(normal1Vert0, normal1Vert1);
		}

		lineBatch->End();
	}

	void RenderGuidance(Entity* entity)
	{
		if (GuidanceSystem* guidanceComponent = (GuidanceSystem*)entity->GetComponentByType(GuidanceSystem::GetStaticClassDescriptor()))
		{
			RenderGuidanceSystem(guidanceComponent);
		}
	}

	void ProcessEntities()
	{
		World* world = World::GetCurrentWorld();

		if (world)
		{
			BigArray<Reference> entities = world->m_EntityManager.m_Entities;

			pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
			pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
			pContext->RSSetState(states->Wireframe());

			gizmoEffect->Apply(pContext);

			gizmoBatch->Begin();

			for (int i = 0; i < entities.GetSize(); i++)
			{
				Reference* ref = entities.GetElement(i);

				if (!ref->IsValid() || !ref->m_HandleContainer->m_Object)
				{
					continue;
				}

				Entity* ent = (Entity*)ref->m_HandleContainer->m_Object;

				if (ent && ent->vftable == (int*)0x01E4CE90)
				{
					if (!ent->m_IsOccludedInOpaque)
					{
						DebugDraw::Matrix m_world = *(DebugDraw::Matrix*)&ent->m_GlobalMatrix;

						lineEffect->SetWorld(m_world);

						if (Settings.DisplayCollisions)
						{
							RenderCollisions(ent);
						}

						if (Settings.DisplayLights)
						{
							RenderLights(ent);
						}

						if (Settings.DisplayGuidanceSystem)
						{
							RenderGuidance(ent);
						}

						if (ent->m_CustomFlags.m_RenderGizmo || Settings.RenderAllEntitiesGizmo)
						{
							RenderGizmo(&ent->m_GlobalMatrix);
						}
					}
				}
			}

			// The collision, light and guidance passes above bind their own states and effect, set the gizmo ones
			// again so the batched gizmo lines are drawn with them
			pContext->OMSetBlendState(states->AlphaBlend(), nullptr, 0xFFFFFFFF);
			pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
			pContext->RSSetState(states->Wireframe());
			pContext->OMSetRenderTargets(1, &mainRenderTargetView, nullptr);
			pContext->IASetInputLayout(inputLayout);

			gizmoEffect->Apply(pContext);

			gizmoBatch->End();

			lineEffect->SetWorld(DebugDraw::Matrix::Identity);
		}
	}

	// Lite ragdoll capsules opened in the entity inspector. The tweaker drew them with DirectXTK's GeometricPrimitive
	// from inside the GUI, here the GUI queues them (as world matrices, the capsule may be gone by the next frame) and
	// they are drawn with the rest of the debug rendering on the next frame.
	struct QueuedCapsule
	{
		DebugDraw::Matrix World;
		DebugDraw::Matrix End1;
		DebugDraw::Matrix End2;
		float Height;
		float Radius;
	};

	std::mutex CapsuleMutex;
	std::vector<QueuedCapsule> QueuedCapsules;

	void QueueLiteRagdollCapsule(const HookMath::Transform& world, const HookMath::Transform& end1, const HookMath::Transform& end2, float height, float radius)
	{
		QueuedCapsule capsule;
		capsule.World = *(DebugDraw::Matrix*)&world;
		capsule.End1 = *(DebugDraw::Matrix*)&end1;
		capsule.End2 = *(DebugDraw::Matrix*)&end2;
		capsule.Height = height;
		capsule.Radius = radius;

		std::lock_guard<std::mutex> lock(CapsuleMutex);

		if (QueuedCapsules.size() < 1024)
		{
			QueuedCapsules.push_back(capsule);
		}
	}

	bool HasQueuedCapsules()
	{
		std::lock_guard<std::mutex> lock(CapsuleMutex);

		return !QueuedCapsules.empty();
	}

	void DrawWireframe(const DebugDraw::Matrix& world, std::vector<DebugDraw::VertexPositionColor>& vertices, std::vector<uint16_t>& indices)
	{
		lineEffect->SetWorld(world);
		lineEffect->Apply(pContext);
		pContext->IASetInputLayout(inputLayout);

		lineBatch->Begin();
		lineBatch->DrawIndexed(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST, indices.data(), indices.size(), vertices.data(), vertices.size());
		lineBatch->End();
	}

	void RenderLiteRagdollCapsules()
	{
		std::vector<QueuedCapsule> capsules;

		{
			std::lock_guard<std::mutex> lock(CapsuleMutex);
			capsules.swap(QueuedCapsules);
		}

		if (capsules.empty())
		{
			return;
		}

		pContext->OMSetBlendState(states->Opaque(), nullptr, 0xFFFFFFFF);
		pContext->OMSetDepthStencilState(states->DepthDefault(), 0);
		pContext->RSSetState(states->Wireframe());
		pContext->OMSetRenderTargets(1, &mainRenderTargetView, depthStencilView);

		std::vector<DebugDraw::VertexPositionColor> vertices;
		std::vector<uint16_t> indices;

		for (const QueuedCapsule& capsule : capsules)
		{
			// GeometricPrimitive::CreateCylinder(height * 2, radius * 2, 8) and CreateSphere(radius * 2, 4) of the tweaker:
			// a cylinder along Y centered on the capsule and a sphere on each end
			HookMath::Vector4 top = { 0.0f, capsule.Height, 0.0f, 0.0f };
			HookMath::Vector4 bottom = { 0.0f, -capsule.Height, 0.0f, 0.0f };

			RenderHelper::BuildSphere(capsule.Radius, vertices, indices, 8, 4, DirectX::Colors::White);
			DrawWireframe(capsule.End1, vertices, indices);
			DrawWireframe(capsule.End2, vertices, indices);

			RenderHelper::BuildCylinder(capsule.Radius, top, bottom, vertices, indices, 8, DirectX::Colors::White);
			DrawWireframe(capsule.World, vertices, indices);
		}

		lineEffect->SetWorld(DebugDraw::Matrix::Identity);
	}

	void Render()
	{
		World* currentWorld = World::GetCurrentWorld();

		if (currentWorld && init)
		{
			Entity* player = (Entity*)Player::GetPlayer();
			Camera::CameraView* inputView = Camera::GetView();

			if (player && inputView)
			{
				HookMath::Transform view = {};
				HookMath::Transform* proj = &inputView->m_ProjectionMatrix;

				Global::ConvertToGFXViewMatrix(&view, &inputView->m_ViewMatrix);

				DebugDraw::Matrix m_view = *(DebugDraw::Matrix*)&view;
				DebugDraw::Matrix m_proj = *(DebugDraw::Matrix*)proj;

				lineEffect->SetView(m_view);
				gizmoEffect->SetView(m_view);
				lineEffect->SetProjection(m_proj);
				gizmoEffect->SetProjection(m_proj);

				ID3D11BlendState* oldBlendState = nullptr;
				FLOAT oldBlendFactor[4];
				UINT oldSampleMask = 0;

				ID3D11DepthStencilState* oldDepthStencilState = nullptr;
				UINT oldStencilRef = 0;

				ID3D11RasterizerState* oldRSState = nullptr;

				ID3D11InputLayout* oldInputLayout = nullptr;

				pContext->OMGetBlendState(&oldBlendState, oldBlendFactor, &oldSampleMask);
				pContext->OMGetDepthStencilState(&oldDepthStencilState, &oldStencilRef);
				pContext->RSGetState(&oldRSState);
				pContext->IAGetInputLayout(&oldInputLayout);

				if (Settings.EnableDebugDisplay)
				{
					ProcessEntities();

					if (Settings.DisplayNavMeshes)
					{
						RenderStaticNavMeshes();
						RenderMovingNavMeshes();
					}

					if (Settings.DisplayLoadingGrid)
					{
						RenderLongRangeGridCells(DebugDraw::Vector4(0.5f, 0.25f, 0.0f, 0.5f), DebugDraw::Vector4(0.0f, 0.5f, 0.0f, 0.5f), DebugDraw::Vector4(0.0f, 0.0f, 0.5f, 0.5f));
						RenderGridCells(DebugDraw::Vector4(1.0f, 0.5f, 0.0f, 0.5f), DebugDraw::Vector4(0.0f, 1.0f, 0.0f, 0.5f), DebugDraw::Vector4(0.0f, 0.0f, 1.0f, 0.5f));
					}
				}

				RenderLiteRagdollCapsules();

				pContext->OMSetBlendState(oldBlendState, oldBlendFactor, oldSampleMask);
				pContext->OMSetDepthStencilState(oldDepthStencilState, oldStencilRef);
				pContext->RSSetState(oldRSState);
				pContext->IASetInputLayout(oldInputLayout);

				if (oldBlendState)
				{
					oldBlendState->Release();
				}

				if (oldDepthStencilState)
				{
					oldDepthStencilState->Release();
				}

				if (oldRSState)
				{
					oldRSState->Release();
				}

				if (oldInputLayout)
				{
					oldInputLayout->Release();
				}
			}
		}
	}

	void UpdateDepthStencilView(ID3D11DepthStencilView* newDSV)
	{
		ComPtr<ID3D11Resource> srcResource;
		newDSV->GetResource(&srcResource);

		ComPtr<ID3D11Texture2D> srcTexture;

		if (FAILED(srcResource.As(&srcTexture)))
		{
			return;
		}

		D3D11_TEXTURE2D_DESC desc = {};
		srcTexture->GetDesc(&desc);

		// Recreate the copy when the game's depth buffer changes size (resolution change)
		if (depthStencilView && (desc.Width != depthWidth || desc.Height != depthHeight || desc.Format != depthFormat))
		{
			depthStencilView->Release();
			depthStencilView = nullptr;
		}

		if (!depthStencilView)
		{
			ComPtr<ID3D11Texture2D> dstTexture;
			HRESULT hr = pDevice->CreateTexture2D(&desc, nullptr, &dstTexture);

			if (FAILED(hr))
			{
				return;
			}

			D3D11_DEPTH_STENCIL_VIEW_DESC srcDSVDesc = {};
			newDSV->GetDesc(&srcDSVDesc);

			hr = pDevice->CreateDepthStencilView(dstTexture.Get(), &srcDSVDesc, &depthStencilView);

			if (FAILED(hr))
			{
				return;
			}

			depthWidth = desc.Width;
			depthHeight = desc.Height;
			depthFormat = desc.Format;
		}

		ComPtr<ID3D11Resource> dstResource;
		depthStencilView->GetResource(&dstResource);

		pContext->CopyResource(dstResource.Get(), srcResource.Get());
	}
}

void Gui::RenderLiteRagdollCapsule(LiteRagdollCapsuleInstance* instance)
{
	Camera::CameraView* cameraView = Camera::GetView();

	if (!cameraView)
	{
		return;
	}

	if (!instance || !instance->m_Capsule)
	{
		return;
	}

	HookMath::Transform boneTransform = {};
	HookMath::Transform mainTransform = {};
	HookMath::Transform globalEnd1 = {};
	HookMath::Transform globalEnd2 = {};
	globalEnd1.M11 = 1.0f;
	globalEnd1.M22 = 1.0f;
	globalEnd1.M33 = 1.0f;
	globalEnd1.M44 = 1.0f;
	globalEnd1.M41 = -instance->m_Capsule->m_Height;
	globalEnd2.M11 = 1.0f;
	globalEnd2.M22 = 1.0f;
	globalEnd2.M33 = 1.0f;
	globalEnd2.M44 = 1.0f;
	globalEnd2.M41 = instance->m_Capsule->m_Height;
	instance->m_BoneInstance.GetTransform(&boneTransform);
	mainTransform = HookMath::Multiply(instance->m_Capsule->m_LocalMatrix, boneTransform);
	mainTransform = HookMath::Multiply(HookMath::RzNeg90(), mainTransform);

	globalEnd1 = HookMath::Multiply(globalEnd1, instance->m_Capsule->m_LocalMatrix);
	globalEnd1 = HookMath::Multiply(globalEnd1, boneTransform);
	globalEnd1 = HookMath::Multiply(HookMath::RzNeg90(), globalEnd1);

	globalEnd2 = HookMath::Multiply(globalEnd2, instance->m_Capsule->m_LocalMatrix);
	globalEnd2 = HookMath::Multiply(globalEnd2, boneTransform);
	globalEnd2 = HookMath::Multiply(HookMath::RzNeg90(), globalEnd2);

	Renderer::QueueLiteRagdollCapsule(mainTransform, globalEnd1, globalEnd2, instance->m_Capsule->m_Height, instance->m_Capsule->m_Radius);
}

void Gui::RenderLiteRagdoll(LiteRagdollInstance* instance)
{
	SmallArray<LiteRagdollCapsuleInstance> capsuleInstances = instance->m_CapsuleInstances;

	for (int i = 0; i < capsuleInstances.GetSize(); i++)
	{
		LiteRagdollCapsuleInstance* capsule = capsuleInstances.GetElement(i);

		if (!capsule)
		{
			continue;
		}

		RenderLiteRagdollCapsule(capsule);
	}
}

namespace FireHook
{
	// Hook inside scimitar::FireManager::RenderCallback, after its setup
	// code (sub_7F3C60 + loop) but before GetEnableMenusAndHUDs, so our
	// rendering doesn't interfere with Fire's internal state and the HUD
	// toggle doesn't disable our rendering.
	// mov ecx, [ebp + 0x10]; add ecx, 0x40 (the DisplayOptions argument of GetEnableMenusAndHUDs)
	constexpr uintptr_t RenderCallbackAddr = 0x804F10;
	constexpr size_t RenderCallbackSize = 0x6;
	uintptr_t RenderCallbackJumpBack = RenderCallbackAddr + RenderCallbackSize;

	bool SetupFailed = false;

	void LoadDepthBuffer()
	{
		GfxHardware* hardware = GfxHardware::Get();
		GfxGraphicDevice* device = GfxGraphicDevice::Get();

		if (device->m_DirectDisplay && hardware)
		{
			if (device->m_DirectDisplay->m_Context)
			{
				IUnknown*** unk = ((IUnknown****)device->m_DirectDisplay->m_Context)[1];

				if (!unk)
				{
					return;
				}

				IUnknown** unk1 = unk[310];

				if (!unk1)
				{
					return;
				}

				IUnknown* buffer = unk1[167];

				if (!buffer)
				{
					return;
				}

				ID3D11DepthStencilView* dsv = nullptr;
				HRESULT hr = buffer->QueryInterface(__uuidof(ID3D11DepthStencilView), (void**)&dsv);

				if (SUCCEEDED(hr) && dsv)
				{
					Renderer::UpdateDepthStencilView(dsv);
					dsv->Release();
				}
			}
		}
	}

	struct BACKUP_DX11_STATE
	{
		UINT                        ScissorRectsCount, ViewportsCount;
		D3D11_RECT                  ScissorRects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
		D3D11_VIEWPORT              Viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
		ID3D11RasterizerState*      RS;
		ID3D11BlendState*           BlendState;
		FLOAT                       BlendFactor[4];
		UINT                        SampleMask;
		UINT                        StencilRef;
		ID3D11DepthStencilState*    DepthStencilState;
		ID3D11ShaderResourceView*   PSShaderResource;
		ID3D11SamplerState*         PSSampler;
		ID3D11PixelShader*          PS;
		ID3D11VertexShader*         VS;
		ID3D11GeometryShader*       GS;
		UINT                        PSInstancesCount, VSInstancesCount, GSInstancesCount;
		ID3D11ClassInstance*        PSInstances[256], *VSInstances[256], *GSInstances[256];
		D3D11_PRIMITIVE_TOPOLOGY    PrimitiveTopology;
		ID3D11Buffer*               IndexBuffer, *VertexBuffer, *VSConstantBuffer, *PSConstantBuffer;
		UINT                        IndexBufferOffset, VertexBufferStride, VertexBufferOffset;
		DXGI_FORMAT                 IndexBufferFormat;
		ID3D11InputLayout*          InputLayout;
		ID3D11RenderTargetView*     RenderTargets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
		ID3D11DepthStencilView*     DepthStencilView;
	};

	void SaveDX11State(ID3D11DeviceContext* ctx, BACKUP_DX11_STATE& old)
	{
		old.ScissorRectsCount = old.ViewportsCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
		ctx->RSGetScissorRects(&old.ScissorRectsCount, old.ScissorRects);
		ctx->RSGetViewports(&old.ViewportsCount, old.Viewports);
		ctx->RSGetState(&old.RS);
		ctx->OMGetBlendState(&old.BlendState, old.BlendFactor, &old.SampleMask);
		ctx->OMGetDepthStencilState(&old.DepthStencilState, &old.StencilRef);
		ctx->PSGetShaderResources(0, 1, &old.PSShaderResource);
		ctx->PSGetSamplers(0, 1, &old.PSSampler);
		old.PSInstancesCount = old.VSInstancesCount = old.GSInstancesCount = 256;
		ctx->PSGetShader(&old.PS, old.PSInstances, &old.PSInstancesCount);
		ctx->VSGetShader(&old.VS, old.VSInstances, &old.VSInstancesCount);
		ctx->VSGetConstantBuffers(0, 1, &old.VSConstantBuffer);
		ctx->PSGetConstantBuffers(0, 1, &old.PSConstantBuffer);
		ctx->GSGetShader(&old.GS, old.GSInstances, &old.GSInstancesCount);
		ctx->IAGetPrimitiveTopology(&old.PrimitiveTopology);
		ctx->IAGetIndexBuffer(&old.IndexBuffer, &old.IndexBufferFormat, &old.IndexBufferOffset);
		ctx->IAGetVertexBuffers(0, 1, &old.VertexBuffer, &old.VertexBufferStride, &old.VertexBufferOffset);
		ctx->IAGetInputLayout(&old.InputLayout);
		memset(old.RenderTargets, 0, sizeof(old.RenderTargets));
		old.DepthStencilView = nullptr;
		ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, old.RenderTargets, &old.DepthStencilView);
	}

	void RestoreDX11State(ID3D11DeviceContext* ctx, BACKUP_DX11_STATE& old)
	{
		ctx->RSSetScissorRects(old.ScissorRectsCount, old.ScissorRects);
		ctx->RSSetViewports(old.ViewportsCount, old.Viewports);
		ctx->RSSetState(old.RS); if (old.RS) old.RS->Release();
		ctx->OMSetBlendState(old.BlendState, old.BlendFactor, old.SampleMask); if (old.BlendState) old.BlendState->Release();
		ctx->OMSetDepthStencilState(old.DepthStencilState, old.StencilRef); if (old.DepthStencilState) old.DepthStencilState->Release();
		ctx->PSSetShaderResources(0, 1, &old.PSShaderResource); if (old.PSShaderResource) old.PSShaderResource->Release();
		ctx->PSSetSamplers(0, 1, &old.PSSampler); if (old.PSSampler) old.PSSampler->Release();
		ctx->PSSetShader(old.PS, old.PSInstances, old.PSInstancesCount); if (old.PS) old.PS->Release();
		for (UINT i = 0; i < old.PSInstancesCount; i++) if (old.PSInstances[i]) old.PSInstances[i]->Release();
		ctx->VSSetShader(old.VS, old.VSInstances, old.VSInstancesCount); if (old.VS) old.VS->Release();
		for (UINT i = 0; i < old.VSInstancesCount; i++) if (old.VSInstances[i]) old.VSInstances[i]->Release();
		ctx->VSSetConstantBuffers(0, 1, &old.VSConstantBuffer); if (old.VSConstantBuffer) old.VSConstantBuffer->Release();
		ctx->PSSetConstantBuffers(0, 1, &old.PSConstantBuffer); if (old.PSConstantBuffer) old.PSConstantBuffer->Release();
		ctx->GSSetShader(old.GS, old.GSInstances, old.GSInstancesCount); if (old.GS) old.GS->Release();
		for (UINT i = 0; i < old.GSInstancesCount; i++) if (old.GSInstances[i]) old.GSInstances[i]->Release();
		ctx->IASetPrimitiveTopology(old.PrimitiveTopology);
		ctx->IASetIndexBuffer(old.IndexBuffer, old.IndexBufferFormat, old.IndexBufferOffset); if (old.IndexBuffer) old.IndexBuffer->Release();
		ctx->IASetVertexBuffers(0, 1, &old.VertexBuffer, &old.VertexBufferStride, &old.VertexBufferOffset); if (old.VertexBuffer) old.VertexBuffer->Release();
		ctx->IASetInputLayout(old.InputLayout); if (old.InputLayout) old.InputLayout->Release();
		ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, old.RenderTargets, old.DepthStencilView);
		for (int i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) if (old.RenderTargets[i]) old.RenderTargets[i]->Release();
		if (old.DepthStencilView) old.DepthStencilView->Release();
	}

	// The tweaker set up the renderer from its Present hook once the device existed, here it is done on the first
	// frame the device is known to the core
	bool EnsureRenderer()
	{
		if (Renderer::init)
		{
			return true;
		}

		if (SetupFailed)
		{
			return false;
		}

		if (!Renderer::pDevice)
		{
			Renderer::pDevice = (ID3D11Device*)cp::GetD3D11Device();

			if (!Renderer::pDevice)
			{
				return false;
			}

			Renderer::pDevice->GetImmediateContext(&Renderer::pContext);
		}

		if (!Renderer::Setup())
		{
			SetupFailed = true;
			cp::LogError("Couldn't create the debug renderer's D3D11 resources, debug display disabled");

			return false;
		}

		return true;
	}

	void __cdecl RenderBeforeUI()
	{
		if (!Settings.EnableDebugDisplay && !Renderer::HasQueuedCapsules())
		{
			return;
		}

		if (!EnsureRenderer())
		{
			return;
		}

		BACKUP_DX11_STATE old = {};
		SaveDX11State(Renderer::pContext, old);

		// Copy the game's depth buffer for correct occlusion.
		LoadDepthBuffer();

		// Use the game's currently bound render target (current frame's
		// scene) but our copied depth buffer (avoids corrupting the
		// game's depth state).
		ID3D11RenderTargetView* gameRTV = nullptr;
		Renderer::pContext->OMGetRenderTargets(1, &gameRTV, nullptr);

		if (gameRTV)
		{
			ID3D11RenderTargetView* savedRTV = Renderer::mainRenderTargetView;
			Renderer::mainRenderTargetView = gameRTV;

			Renderer::Render();

			Renderer::mainRenderTargetView = savedRTV;
			gameRTV->Release();
		}

		RestoreDX11State(Renderer::pContext, old);
	}

	void __declspec(naked) RenderCallbackHook()
	{
		__asm
		{
			pushad
			call RenderBeforeUI
			popad

			// Original instructions
			mov ecx, [ebp + 0x10]
			add ecx, 0x40
			jmp RenderCallbackJumpBack
		}
	}

	bool Install()
	{
		return cp::Patch::Jump(RenderCallbackAddr, RenderCallbackSize, &RenderCallbackHook, { 0x8B, 0x4D, 0x10, 0x83, 0xC1, 0x40 });
	}
}
