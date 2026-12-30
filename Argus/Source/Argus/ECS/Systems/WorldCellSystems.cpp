// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "WorldCellSystems.h"
#include "ArgusIterators.h"
#include "ArgusLogging.h"
#include "ArgusMacros.h"
#include "ArgusMath.h"
#include "ArgusStaticData.h"
#include "Engine/LevelStreamingDynamic.h"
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

uint32 WorldCellSystems::GetWorldCellRecordId(UWorld* world, const FCellIndexKey& cellIndexKey)
{
	ARGUS_TRACE(WorldCellSystems::GetWorldCellRecordId);

	ARGUS_RETURN_ON_NULL_VALUE(world, ArgusECSLog, 0u);

	const UPersistentWorldTranslationRecord* persistentWorldTranslationRecord = ArgusStaticData::GetRecord<UPersistentWorldTranslationRecord>(ArgusECSConstants::k_persistentWorldTranslationRecordId);
	ARGUS_RETURN_ON_NULL_VALUE(persistentWorldTranslationRecord, ArgusECSLog, 0u);

	FSoftObjectPath softObjectPath = FSoftObjectPath(UWorld::StripPIEPrefixFromPackageName(world->GetPathName(), FString(TEXT("UEDPIE_0_"))));
	const uint32* worldCellIndexTranslationRecordId = persistentWorldTranslationRecord->m_persistentWorldToRecordId.Find(TSoftObjectPtr<UWorld>(softObjectPath));
	ARGUS_RETURN_ON_NULL_VALUE(worldCellIndexTranslationRecordId, ArgusECSLog, 0u);

	const UWorldCellIndexTranslationRecord* worldCellIndexTranslationRecord = ArgusStaticData::GetRecord<UWorldCellIndexTranslationRecord>(*worldCellIndexTranslationRecordId);
	ARGUS_RETURN_ON_NULL_VALUE(worldCellIndexTranslationRecord, ArgusECSLog, 0u);

	const uint32* worldCellRecordId = worldCellIndexTranslationRecord->m_cellIndexRecordMapping.Find(cellIndexKey);
	if (!worldCellRecordId)
	{
		return 0u;
	}

	return *worldCellRecordId;
}

uint32 WorldCellSystems::GetWorldCellRecordId(UWorld* world, int32 worldCellX, int32 worldCellY)
{
	const FCellIndexKey cellIndexKey = FCellIndexKey(worldCellX, worldCellY);
	return GetWorldCellRecordId(world, cellIndexKey);
}

void WorldCellSystems::AsyncPreloadWorldCellRecord(UWorld* world, const FCellIndexKey& cellIndexKey)
{
	ARGUS_TRACE(WorldCellSystems::AsyncPreloadWorldCellRecord);

	const uint32 worldCellRecordId = GetWorldCellRecordId(world, cellIndexKey);
	if (worldCellRecordId == 0u)
	{
		return;
	}

	ArgusStaticData::AsyncPreLoadRecord<UWorldCellRecord>(worldCellRecordId);
}

void WorldCellSystems::AsyncPreloadWorldCellRecord(UWorld* world, int32 worldCellX, int32 worldCellY)
{
	ARGUS_TRACE(WorldCellSystems::AsyncPreloadWorldCellRecord);

	const uint32 worldCellRecordId = GetWorldCellRecordId(world, worldCellX, worldCellY);
	if (worldCellRecordId == 0u)
	{
		return;
	}

	ArgusStaticData::AsyncPreLoadRecord<UWorldCellRecord>(worldCellRecordId);
}

const UWorldCellRecord* WorldCellSystems::GetWorldCellRecord(UWorld* world, const FCellIndexKey& cellIndexKey)
{
	ARGUS_TRACE(WorldCellSystems::GetWorldCellRecord);

	const uint32 worldCellRecordId = GetWorldCellRecordId(world, cellIndexKey);
	if (worldCellRecordId == 0u)
	{
		return nullptr;
	}

	return ArgusStaticData::GetRecord<UWorldCellRecord>(worldCellRecordId);
}

const UWorldCellRecord* WorldCellSystems::GetWorldCellRecord(UWorld* world, int32 worldCellX, int32 worldCellY)
{
	ARGUS_TRACE(WorldCellSystems::GetWorldCellRecord);

	const uint32 worldCellRecordId = GetWorldCellRecordId(world, worldCellX, worldCellY);
	if (worldCellRecordId == 0u)
	{
		return nullptr;
	}

	return ArgusStaticData::GetRecord<UWorldCellRecord>(worldCellRecordId);
}

const UWorldCellRecord* WorldCellSystems::GetWorldCellRecord(const WorldCellComponent* worldCellComponent, const WorldReferenceComponent* worldReferenceComponent)
{
	ARGUS_TRACE(WorldCellSystems::GetWorldCellRecord);

	ARGUS_RETURN_ON_NULL_POINTER(worldCellComponent, ArgusECSLog);
	ARGUS_RETURN_ON_NULL_POINTER(worldReferenceComponent, ArgusECSLog);

	const UWorldCellRecord* worldCellRecord = GetWorldCellRecord(worldReferenceComponent->m_worldPointer, worldCellComponent->m_cellXCoordinate, worldCellComponent->m_cellYCoordinate);
	ARGUS_RETURN_ON_NULL_POINTER(worldCellRecord, ArgusECSLog);

	return worldCellRecord;
}

FVector WorldCellSystems::GetWorldCellCenter(const UWorldCellRecord* worldCellRecord, float worldCellExtent)
{
	ARGUS_RETURN_ON_NULL_VALUE(worldCellRecord, ArgusECSLog, FVector::ZeroVector);

	return FVector(static_cast<float>(worldCellRecord->m_cellYCoordinate) * worldCellExtent * 2.0f, 
				   static_cast<float>(worldCellRecord->m_cellXCoordinate) * worldCellExtent * 2.0f, 
				   0.0f);
}

#if WITH_EDITOR
UWorldCellRecord* WorldCellSystems::GetWorldCellRecord(UWorld* world, const FVector& location)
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
	
	return const_cast<UWorldCellRecord*>(GetWorldCellRecord(world, cellXCoordinate, cellYCoordinate));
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
	ARGUS_RETURN_ON_NULL(worldReferenceComponent, ArgusECSLog);
	WorldCellManagementComponent* worldCellManagementComponent = ArgusEntity::GetSingletonEntity().GetComponent<WorldCellManagementComponent>();
	ARGUS_RETURN_ON_NULL(worldCellManagementComponent, ArgusECSLog);

	worldCellManagementComponent->CacheLastFramesLoadedCellSublevels();

	for (int32 i = 0; i < worldCellManagementComponent->m_cellsOverlappedByCameraFrustrum.Num(); ++i)
	{
		if (!worldCellManagementComponent->WasFrustrumEntryLoaded(i))
		{
			LoadSublevelForCell(worldReferenceComponent->m_worldPointer, worldCellManagementComponent->m_cellsOverlappedByCameraFrustrum[i]);
		}

		worldCellManagementComponent->MarkFrustrumEntryLoaded(i);
	}

	for (const FCellIndexKey& cellSublevelToUnload : worldCellManagementComponent->m_tempLoadedCellSublevelCache)
	{
		UnloadSublevelForCell(cellSublevelToUnload);
	}
}

void WorldCellSystems::LoadSublevelForCell(UWorld* world, const FCellIndexKey& cellIndexKey)
{
	if (cellIndexKey.m_cellXIndex == 0 && cellIndexKey.m_cellYIndex == 0)
	{
		return;
	}

	const UWorldCellRecord* worldCellRecord = GetWorldCellRecord(world, cellIndexKey);
	if (!worldCellRecord)
	{
		return;
	}

	// Trigger async load
	bool bSuccess = false;

	ULevelStreamingDynamic::FLoadLevelInstanceParams params(world, worldCellRecord->m_sublevelReference.GetLongPackageName(), FTransform());
	params.bLoadAsTempPackage = true;
	params.bInitiallyVisible = true;

	ULevelStreamingDynamic* levelStreaming = ULevelStreamingDynamic::LoadLevelInstance(params, bSuccess);

	ARGUS_RETURN_ON_NULL(levelStreaming, ArgusECSLog);

	if (bSuccess)
	{
		levelStreaming->SetShouldBeLoaded(true);
		levelStreaming->SetShouldBeVisible(true);

		WorldCellManagementComponent* worldCellManagementComponent = ArgusEntity::GetSingletonEntity().GetComponent<WorldCellManagementComponent>();
		ARGUS_RETURN_ON_NULL(worldCellManagementComponent, ArgusECSLog);

		worldCellManagementComponent->m_levelStreamingInstances.Add(cellIndexKey, levelStreaming);
	}
}

void WorldCellSystems::UnloadSublevelForCell(const FCellIndexKey& cellIndexKey)
{
	if (cellIndexKey.m_cellXIndex == 0 && cellIndexKey.m_cellYIndex == 0)
	{
		return;
	}

	WorldCellManagementComponent* worldCellManagementComponent = ArgusEntity::GetSingletonEntity().GetComponent<WorldCellManagementComponent>();
	ARGUS_RETURN_ON_NULL(worldCellManagementComponent, ArgusECSLog);

	void** retrievedLevelInstance = worldCellManagementComponent->m_levelStreamingInstances.Find(cellIndexKey);
	if (!retrievedLevelInstance)
	{
		return;
	}

	ARGUS_RETURN_ON_NULL(*retrievedLevelInstance, ArgusECSLog);

	ULevelStreamingDynamic* levelStreaming = static_cast<ULevelStreamingDynamic*>(*retrievedLevelInstance);
	levelStreaming->SetIsRequestingUnloadAndRemoval(true);

	worldCellManagementComponent->m_levelStreamingInstances.Remove(cellIndexKey);
}
