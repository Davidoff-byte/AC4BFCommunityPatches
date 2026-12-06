// Bone modifiers that exist in other builds of the engine (PS3 Black Flag, Rogue, Mirage) but were stripped from the PC
// build, registered as custom game classes. Ported from AC4Tweaker's BoneModifiers.cpp.

#include "BoneModifiers.h"

CP_MODULE("BoneModifiers", "1.0.0", CP_CATEGORY_FIXES, "Registers the bone modifiers missing from the PC build (RotationPaste, Follow, Stretch, Pendulum, FX, RollBone, Compress, SpringBox, AnvilLookAtBoneModifier, SplineConstraint, RotationConstraint) so skeletons can use them.")

using namespace BoneModifiers;

bool ModuleLoad()
{
	RegisterBasicModifiers();
	RegisterPendulumModifier();
	RegisterPoseModifiers();
	RegisterDynamicModifiers();

	return true;
}
