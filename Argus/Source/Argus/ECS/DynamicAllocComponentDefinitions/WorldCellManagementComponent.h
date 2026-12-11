// Copyright Karazaa. This is a part of an RTS project called Argus.

#pragma once

#include "ArgusContainerAllocator.h"
#include "ArgusMacros.h"
#include "ArgusSet.h"
#include "ArgusSetAllocator.h"
#include "RecordDependencies/CellIndexKey.h"

struct WorldCellManagementComponent
{
	ARGUS_DYNAMIC_COMPONENT_SHARED;

	ARGUS_COMP_NO_DATA ARGUS_COMP_TRANSIENT
	TArray<FCellIndexKey, ArgusContainerAllocator<9u>> m_cellsOverlappedByCameraFrustrum;

	ARGUS_COMP_NO_DATA ARGUS_COMP_TRANSIENT
	ArgusSet<FCellIndexKey, ArgusSetAllocator<36u>> m_loadedCells;
};
