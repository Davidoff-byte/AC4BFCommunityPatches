#pragma once

#include "../Global.h"

class DataLayerBaseAnchorPoint : Object
{
public:
};

class DataLayer : ManagedObject
{
public:
	DataLayerBaseAnchorPoint* m_AnchorPoint;
	WORD m_LayerGroupIndex;
	WORD m_LayerIndex;
	bool m_SpatialSplit;
	bool m_ExclusiveGroupActivation;
};

class DataLayerGroup : ManagedObject
{
public:
	SmallArray<Reference> m_Layers;
	bool m_ExclusiveActivation;
};

class DataLayerStates
{
public:
	SmallArray<bool> m_LayersActivationStates;
	SmallArray<bool> m_PendingLayersActivationStates;
	bool m_IsCommitPending;
	int m_NumberOfInProgressCommits;
};
