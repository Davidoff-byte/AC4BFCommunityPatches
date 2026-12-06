#include "CameraManager2.h"

void __thiscall CameraManager2::SetCurrentActiveCamera(int* camera)
{
	return Hook::CallClassMethod<void, CameraManager2*, int*>(0x004FB590, this, camera);
}