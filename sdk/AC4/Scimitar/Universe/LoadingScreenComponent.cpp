#include "LoadingScreenComponent.h"

void LoadingScreenComponent::StartWorldLoading(HandleContainer** world, HandleContainer** portal, HandleContainer** profile, int numberOfFramesToDelay)
{
	return Hook::CallClassMethod<void, LoadingScreenComponent*, HandleContainer**, HandleContainer**, HandleContainer**, int>(0x6F2E60, this, world, portal, profile, numberOfFramesToDelay);
}