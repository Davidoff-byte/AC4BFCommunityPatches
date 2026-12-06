// Player lookup and camera view helpers, ported from AC4Tweaker's Player.cpp and Camera.cpp.

#include "GameView.h"
#include <AC4/Scimitar/World/World.h>
#include <AC4/Scimitar/Entity/Entity.h>

namespace Player
{
	Entity* GetPlayer()
	{
		World* world = World::GetCurrentWorld();

		if (!world)
		{
			return nullptr;
		}

		return Hook::CallClassMethod<Entity*, World*>(0x0070E810, world);
	}
}

namespace Camera
{
	CameraView* GetView()
	{
		return *(CameraView**)0x02ABE514;
	}

	void ToScreenSpace(HookMath::Vector4* pos, HookMath::Vector3* coords)
	{
		CameraView* view = GetView();

		HookMath::Vector4 output;

		Hook::CallCdeclMethod<char, HookMath::Transform*, HookMath::Vector4*, HookMath::Vector4*>(0x006B6670, &view->m_ViewProjectionMatrix, pos, &output);

		coords->x = (output.x + 1.0f) * 0.5f * view->m_LastWidth;
		coords->y = (1.0f - output.y) * 0.5f * view->m_LastHeight;
		coords->z = output.z;
	}

	void ScreenToWorldSpace(HookMath::Vector2* point, HookMath::Vector4* origin, HookMath::Vector4* direction)
	{
		CameraView* view = GetView();
		HookMath::Transform viewProj = view->m_ViewProjectionMatrix;
		HookMath::Transform invViewProj = view->m_ViewProjectionMatrix;

		if (HookMath::Invert(viewProj, invViewProj))
		{
			float xNDC = (2.0f * point->x / view->m_LastWidth) - 1.0f;
			float yNDC = 1.0f - (2.0f * point->y / view->m_LastHeight);

			HookMath::Vector4 nearPoint = { xNDC, yNDC, 0.0f, 1.0f };
			HookMath::Vector4 farPoint = { xNDC, yNDC, 1.0f, 1.0f };

			HookMath::Vector4 nearWorld = nearPoint * invViewProj;
			HookMath::Vector4 farWorld = farPoint * invViewProj;
			nearWorld.x /= nearWorld.w;
			nearWorld.y /= nearWorld.w;
			nearWorld.z /= nearWorld.w;

			farWorld.x /= farWorld.w;
			farWorld.y /= farWorld.w;
			farWorld.z /= farWorld.w;

			origin->x = nearWorld.x;
			origin->y = nearWorld.y;
			origin->z = nearWorld.z;
			origin->w = 1.0f;

			HookMath::Vector3 rayDir = { farWorld.x - nearWorld.x, farWorld.y - nearWorld.y, farWorld.z - nearWorld.z };
			rayDir = HookMath::Normalize(rayDir);

			direction->x = rayDir.x;
			direction->y = rayDir.y;
			direction->z = rayDir.z;
			direction->w = 1.0f;
		}
	}

	bool IsInScreenSpace(HookMath::Vector4 pos)
	{
		CameraView* view = GetView();

		return Hook::CallCdeclMethod<bool, HookMath::Transform*, HookMath::Vector4*>(0x00638530, &view->m_ViewProjectionMatrix, &pos);
	}
}
