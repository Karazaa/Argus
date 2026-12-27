// Copyright Karazaa. This is a part of an RTS project called Argus.

#pragma once

#include "ArgusContainerAllocator.h"
#include "ArgusMacros.h"
#include "ArgusMap.h"
#include "ArgusSet.h"
#include "ArgusSetAllocator.h"
#include "RecordDependencies/CellIndexKey.h"

struct WorldCellManagementComponent
{
	ARGUS_DYNAMIC_COMPONENT_SHARED;

	ARGUS_COMP_NO_DATA ARGUS_COMP_TRANSIENT
	TArray<FCellIndexKey, ArgusContainerAllocator<36u>> m_cellsOverlappedByCameraFrustrum;

	ARGUS_COMP_NO_DATA ARGUS_COMP_TRANSIENT
	ArgusSet<FCellIndexKey, ArgusSetAllocator<36u>> m_loadedCellSublevels;

	ARGUS_COMP_NO_DATA ARGUS_COMP_TRANSIENT
	ArgusSet<FCellIndexKey, ArgusSetAllocator<36u>> m_tempLoadedCellSublevelCache;

	ARGUS_COMP_NO_DATA ARGUS_COMP_TRANSIENT
	ArgusMap<FCellIndexKey, void*> m_levelStreamingInstances;

	bool WasFrustrumEntryLoaded(int32 overlappedByCameraFrustrumIndex) const
	{
		if (!m_cellsOverlappedByCameraFrustrum.IsValidIndex(overlappedByCameraFrustrumIndex))
		{
			return false;
		}

		return m_tempLoadedCellSublevelCache.Contains(m_cellsOverlappedByCameraFrustrum[overlappedByCameraFrustrumIndex]);
	}

	void MarkFrustrumEntryLoaded(int32 overlappedByCameraFrustrumIndex)
	{
		if (!m_cellsOverlappedByCameraFrustrum.IsValidIndex(overlappedByCameraFrustrumIndex))
		{
			return;
		}

		m_loadedCellSublevels.Add(m_cellsOverlappedByCameraFrustrum[overlappedByCameraFrustrumIndex]);
		m_tempLoadedCellSublevelCache.Remove(m_cellsOverlappedByCameraFrustrum[overlappedByCameraFrustrumIndex]);
	}

	void CacheLastFramesLoadedCellSublevels()
	{
		Swap(m_loadedCellSublevels, m_tempLoadedCellSublevelCache);
		m_loadedCellSublevels.Reset();
	}
};
