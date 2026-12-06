#include "SkeletonComponent.h"

BoneHandle* SkeletonComponent::GetBoneByID(unsigned int BoneID)
{
	BoneHandle* out = new(BoneHandle);

	if (!out)
	{
		return NULL;
	}

	Hook::CallClassMethod<BoneHandle*, SkeletonComponent*, BoneHandle*, unsigned int>(0x004234A0, this, out, BoneID);

	return out;
}

unsigned int SkeletonComponent::GetBoneID(int boneIndex)
{
	return Hook::CallClassMethod<unsigned int, SkeletonComponent*, int>(0x0042B810, this, boneIndex);
}

int SkeletonComponent::GetBoneCount()
{
	return Hook::CallClassMethod<int, SkeletonComponent*>(0x00426310, this);
}

bool SkeletonComponent::GetBonePosition(unsigned int BoneID, bool isGlobal, HookMath::Vector4* output)
{
	if (isGlobal)
	{
		this->ResolveBoneHierarchy(false, false);
	}

	return Hook::CallClassMethod<char, SkeletonComponent*, unsigned int, HookMath::Vector4*>(0x00450450, this, BoneID, output);
}

bool SkeletonComponent::GetBoneRotation(unsigned int BoneID, bool isGlobal, HookMath::Quaternion* output)
{
	if (isGlobal)
	{
		this->ResolveBoneHierarchy(false, false);
	}

	return Hook::CallClassMethod<char, SkeletonComponent*, unsigned int, HookMath::Quaternion*>(0x00450490, this, BoneID, output);
}

void SkeletonComponent::ResolveBoneHierarchy(bool resolveBoneChildEntities, bool isRecursive)
{
	return Hook::CallClassMethod<void, SkeletonComponent*, bool, bool>(0x0043ACE0, this, resolveBoneChildEntities, isRecursive);
}

void SkeletonComponent::LookAtSomething(HookMath::Vector4* lookAtPoint, LookAtRoot root)
{
	return this->m_LookAtSolver->LookAtSomething(lookAtPoint, root);
}

void LookAtSolver::LookAtSomething(HookMath::Vector4* lookAtPoint, LookAtRoot root)
{
	return Hook::CallClassMethod<void, LookAtSolver*, HookMath::Vector4*, LookAtRoot>(0x0068E250, this, lookAtPoint, root);
}