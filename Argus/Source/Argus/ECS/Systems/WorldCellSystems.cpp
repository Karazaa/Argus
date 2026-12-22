// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "WorldCellSystems.h"
#include "ArgusIterators.h"
#include "ArgusLogging.h"
#include "ArgusMacros.h"
#include "ArgusMath.h"
#include "ArgusStaticData.h"
#include "Engine/LevelStreaming.h"
#include "RecordDefinitions/PersistentWorldTranslationRecord.h"
#include "RecordDefinitions/WorldCellIndexTranslationRecord.h"
#include "RecordDefinitions/WorldCellRecord.h"
#include "SystemArgumentDefinitions/WorldCellSystemsArgs.h"

#if WITH_EDITOR
#include "ArgusSettings.h"
#include "ArgusEditorDataLookups.h"
#include "DataComponentDefinitions/SpatialPartitioningComponentData.h"
#endif // WITH_EDITOR

void WorldCellSystems::RunSystems(float deltaTime)
{
	ARGUS_TRACE(WorldCellSystems::RunSystems);

	const SpatialPartitioningComponent* spatialPartitioningComponent = ArgusEntity::GetSingletonEntity().GetComponent<SpatialPartitioningComponent>();
	ARGUS_RETURN_ON_NULL(spatialPartitioningComponent, ArgusECSLog);

	ArgusIterators::IterateSystemsArgs<WorldCellSystemsArgs>([spatialPartitioningComponent](const WorldCellSystemsArgs& components)
	{
		UpdateWorldCellLocationPerEntity(components, spatialPartitioningComponent);
	});

	UpdateWorldCellSublevelLoadState();
}

const UWorldCellRecord* WorldCellSystems::GetWorldCellRecordForCellIndexKey(UWorld* world, const FCellIndexKey& cellIndexKey)
{
	return GetWorldCellRecordForIndicies(world, cellIndexKey.m_cellXIndex, cellIndexKey.m_cellYIndex);
}

const UWorldCellRecord* WorldCellSystems::GetWorldCellRecordForIndicies(UWorld* world, int32 worldCellX, int32 worldCellY)
{
	ARGUS_TRACE(WorldCellSystems::GetWorldCellRecordForIndicies);

	ARGUS_RETURN_ON_NULL_POINTER(world, ArgusECSLog);

	const UPersistentWorldTranslationRecord* persistentWorldTranslationRecord = ArgusStaticData::GetRecord<UPersistentWorldTranslationRecord>(ArgusECSConstants::k_persistentWorldTranslationRecordId);
	ARGUS_RETURN_ON_NULL_POINTER(persistentWorldTranslationRecord, ArgusECSLog);
	
	FSoftObjectPath softObjectPath = FSoftObjectPath(UWorld::StripPIEPrefixFromPackageName(world->GetPathName(), FString(TEXT("UEDPIE_0_"))));
	const uint32* worldCellIndexTranslationRecordId = persistentWorldTranslationRecord->m_persistentWorldToRecordId.Find(TSoftObjectPtr<UWorld>(softObjectPath));
	ARGUS_RETURN_ON_NULL_POINTER(worldCellIndexTranslationRecordId, ArgusECSLog);

	const UWorldCellIndexTranslationRecord* worldCellIndexTranslationRecord = ArgusStaticData::GetRecord<UWorldCellIndexTranslationRecord>(*worldCellIndexTranslationRecordId);
	ARGUS_RETURN_ON_NULL_POINTER(worldCellIndexTranslationRecord, ArgusECSLog);

	const FCellIndexKey cellIndexKey = FCellIndexKey(worldCellX, worldCellY);
	const uint32* worldCellRecordId = worldCellIndexTranslationRecord->m_cellIndexRecordMapping.Find(cellIndexKey);
	if (!worldCellRecordId)
	{
		return nullptr;
	}

	return ArgusStaticData::GetRecord<UWorldCellRecord>(*worldCellRecordId);
}

const UWorldCellRecord* WorldCellSystems::GetWorldCellRecordForEntity(const WorldCellComponent* worldCellComponent, const WorldReferenceComponent* worldReferenceComponent)
{
	ARGUS_TRACE(WorldCellSystems::GetWorldCellRecordForEntity);

	ARGUS_RETURN_ON_NULL_POINTER(worldCellComponent, ArgusECSLog);
	ARGUS_RETURN_ON_NULL_POINTER(worldReferenceComponent, ArgusECSLog);

	const UWorldCellRecord* worldCellRecord = GetWorldCellRecordForIndicies(worldReferenceComponent->m_worldPointer, worldCellComponent->m_cellXCoordinate, worldCellComponent->m_cellYCoordinate);
	ARGUS_RETURN_ON_NULL_POINTER(worldCellRecord, ArgusECSLog);

	return worldCellRecord;
}

FVector WorldCellSystems::GetWorldCellCenter(const UWorldCellRecord* worldCellRecord, float worldCellExtent)
{
	ARGUS_RETURN_ON_NULL_VALUE(worldCellRecord, ArgusECSLog, FVector::ZeroVector);

	return FVector(static_cast<float>(worldCellRecord->m_cellYCoordinate) * worldCellExtent, static_cast<float>(worldCellRecord->m_cellXCoordinate) * worldCellExtent, 0.0f);
}

#if WITH_EDITOR
UWorldCellRecord* WorldCellSystems::GetWorldCellRecordForLocation(UWorld* world, const FVector& location)
{
	const UArgusSettings* argusSettings = GetDefault<UArgusSettings>();
	ARGUS_RETURN_ON_NULL_POINTER(argusSettings, ArgusECSLog);

	const UArgusEditorDataLookups* argusEditorDataLookup = argusSettings->m_argusEditorDataLookups.LoadSynchronous();
	ARGUS_RETURN_ON_NULL_POINTER(argusEditorDataLookup, ArgusECSLog);

	const USpatialPartitioningComponentData* spatialParitioningComponentData = argusEditorDataLookup->m_spatialPartitioningComponentData.LoadSynchronous();
	ARGUS_RETURN_ON_NULL_POINTER(spatialParitioningComponentData, ArgusECSLog);

	const float cellX = ArgusMath::SafeDivide(location.Y, spatialParitioningComponentData->m_worldCellExtent);
	const float cellY = ArgusMath::SafeDivide(location.X, spatialParitioningComponentData->m_worldCellExtent);

	const int32 cellXCoordinate = cellX < 0.0f ? FMath::CeilToInt32(cellX) : FMath::FloorToInt32(cellX);
	const int32 cellYCoordinate = cellY < 0.0f ? FMath::CeilToInt32(cellY) : FMath::FloorToInt32(cellY);
	
	return const_cast<UWorldCellRecord*>(GetWorldCellRecordForIndicies(world, cellXCoordinate, cellYCoordinate));
}
#endif // WITH_EDITOR

void WorldCellSystems::UpdateWorldCellLocationPerEntity(const WorldCellSystemsArgs& components, const SpatialPartitioningComponent* spatialPartitioningComponent)
{
	if (!components.AreComponentsValidCheck(ARGUS_FUNCNAME))
	{
		return;
	}
	ARGUS_RETURN_ON_NULL(spatialPartitioningComponent, ArgusECSLog);

	const float cellX = ArgusMath::SafeDivide(components.m_transformComponent->m_location.Y, spatialPartitioningComponent->m_worldCellExtent);
	const float cellY = ArgusMath::SafeDivide(components.m_transformComponent->m_location.X, spatialPartitioningComponent->m_worldCellExtent);
	
	components.m_worldCellComponent->m_cellXCoordinate = cellX < 0.0f ? FMath::CeilToInt32(cellX) : FMath::FloorToInt32(cellX);
	components.m_worldCellComponent->m_cellYCoordinate = cellY < 0.0f ? FMath::CeilToInt32(cellY) : FMath::FloorToInt32(cellY);
}

void WorldCellSystems::UpdateWorldCellSublevelLoadState()
{
	ARGUS_TRACE(WorldCellSystems::UpdateWorldCellSublevelLoadState);

	WorldReferenceComponent* worldReferenceComponent = ArgusEntity::GetSingletonEntity().GetComponent<WorldReferenceComponent>();
	ARGUS_RETURN_ON_NULL(worldReferenceComponent, ArgusUnrealObjectsLog);
	WorldCellManagementComponent* worldCellManagementComponent = ArgusEntity::GetSingletonEntity().GetComponent<WorldCellManagementComponent>();
	ARGUS_RETURN_ON_NULL(worldCellManagementComponent, ArgusUnrealObjectsLog);

	worldCellManagementComponent->CacheLastFramesLoadedCellSublevels();

	for (int32 i = 0; i < worldCellManagementComponent->m_cellsOverlappedByCameraFrustrum.Num(); ++i)
	{
		if (!worldCellManagementComponent->WasFrustrumEntryLoaded(i))
		{
			// TODO JAMES: Actually load sublevel and defer the marking of the level as loaded.
			LoadSublevelForCell(worldReferenceComponent->m_worldPointer, worldCellManagementComponent->m_cellsOverlappedByCameraFrustrum[i]);
		}

		worldCellManagementComponent->MarkFrustrumEntryLoaded(i);
	}

	for (const FCellIndexKey& cellSublevelToUnload : worldCellManagementComponent->m_tempLoadedCellSublevelCache)
	{
		// TODO JAMES: Actually unload sublevel
	}
}

void WorldCellSystems::LoadSublevelForCell(UWorld* world, const FCellIndexKey& cellIndexKey)
{
	const UWorldCellRecord* worldCellRecord = GetWorldCellRecordForCellIndexKey(world, cellIndexKey);
	if (!worldCellRecord)
	{
		return;
	}
}
