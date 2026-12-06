#include "GameplayCoordinatorComponent.h"

int GameplayCoordinatorComponent::HandleTrigger(int trigger, int a3)
{
	return Hook::CallClassMethod<int, GameplayCoordinatorComponent*, int, int>(0x00A014A0, this, trigger, a3);
}