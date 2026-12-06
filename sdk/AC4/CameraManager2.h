#pragma once

#include "Global.h"

class CameraManager2
{
public:
	inline static CameraManager2* GetInstance()
	{
		return (CameraManager2*)*(int*)0x02ABE588;
	}

	void __thiscall SetCurrentActiveCamera(int* camera);
};
