// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "UpdateObstaclesRecordsCommandlet.h"
#include "ArgusECSCommandletInterface.h"
#include "ArgusEditorDataLookups.h"
#include "ArgusSettings.h"
#include "ArgusStaticData.h"
#include "DataComponentDefinitions/SpatialPartitioningComponentData.h"
#include "Engine/AssetManager.h"
#include "Engine/World.h"
#include "NavigationSystem.h"
#include "RecordDefinitions/WorldCellRecord.h"
#include "RecordDefinitions/ObstaclesRecord.h"
#include "Systems/SpatialPartitioningSystems.h"
#include "Systems/WorldCellSystems.h"

void UUpdateObstaclesRecordsCommandlet::OnStart()
{
	TSharedPtr<FStreamableHandle> loadDatabaseHandle = UAssetManager::Get().LoadPrimaryAssetsWithType(FPrimaryAssetType(UArgusStaticDatabase::StaticClass()->GetFName()));
	if (loadDatabaseHandle.IsValid())
	{
		loadDatabaseHandle->WaitUntilComplete();
	}

	ArgusECSCommandletInterface::InitializeECSForCommandlet();
}

int32 UUpdateObstaclesRecordsCommandlet::DoWork()
{
	const UArgusSettings* argusSettings = GetDefault<UArgusSettings>();
	if (!argusSettings)
	{
		return -1;
	}

	const UArgusEditorDataLookups* argusEditorDataLookup = argusSettings->m_argusEditorDataLookups.LoadSynchronous();
	if (!argusEditorDataLookup)
	{
		return -1;
	}

	const USpatialPartitioningComponentData* spatialParitioningComponentData = argusEditorDataLookup->m_spatialPartitioningComponentData.LoadSynchronous();
	if (!spatialParitioningComponentData)
	{
		return -1;
	}

	ArgusStaticData::IterateAllRecordsOfType<UWorldCellRecord>([this, spatialParitioningComponentData](UWorldCellRecord* worldCellRecord)
	{
		if (!worldCellRecord || worldCellRecord->m_sublevelReference.IsNull())
		{
			return;
		}

		UObstaclesRecord* obstaclesRecord = const_cast<UObstaclesRecord*>(ArgusStaticData::GetRecord<UObstaclesRecord>(worldCellRecord->m_obstaclesRecord.GetId()));
		if (!obstaclesRecord)
		{
			return;
		}
		obstaclesRecord->m_obstaclesContainer.m_obstacleArrays.Reset();

		const FString packageName = worldCellRecord->m_sublevelReference.GetLongPackageName();
		if (UWorld* loadedWorld = LoadWorld(packageName))
		{
			UE_LOG(LogTemp, Display, TEXT("===> Successfully loaded world: %s"), *loadedWorld->GetName());

			if (UNavigationSystemV1* unrealNavigationSystem = UNavigationSystemV1::GetCurrent(loadedWorld))
			{
				UE_LOG(LogTemp, Display, TEXT("=====> Retrieved navigation system"));

				unrealNavigationSystem->InitializeForWorld(*loadedWorld, FNavigationSystemRunMode::EditorMode);
				const FVector queryLocation = WorldCellSystems::GetWorldCellCenter(worldCellRecord, spatialParitioningComponentData->m_worldCellExtent);
				// const FVector queryLocation = FVector::ZeroVector;
				SpatialPartitioningSystems::GatherAvoidanceObstacles(loadedWorld, queryLocation, spatialParitioningComponentData->m_worldCellExtent, obstaclesRecord->m_obstaclesContainer);
			}
		}
		else
		{
			UE_LOG(LogTemp, Display, TEXT("===> Failed to load world at path: %s"), *packageName);
		}

		obstaclesRecord->Modify(true);
		obstaclesRecord->SaveRecord();
	});

	return 0;
}

void UUpdateObstaclesRecordsCommandlet::OnFinish()
{
	ArgusECSCommandletInterface::TeardownECSForCommandlet();
}