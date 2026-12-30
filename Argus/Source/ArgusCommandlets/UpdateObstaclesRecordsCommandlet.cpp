// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "UpdateObstaclesRecordsCommandlet.h"
#include "ArgusECSCommandletInterface.h"
#include "ArgusEditorDataLookups.h"
#include "ArgusSettings.h"
#include "ArgusStaticData.h"
#include "DataComponentDefinitions/SpatialPartitioningComponentData.h"
#include "Engine/AssetManager.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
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

	UWorld* persistentWorld = nullptr;
	UNavigationSystemV1* unrealNavigationSystem = nullptr;
	ArgusStaticData::IterateAllRecordsOfType<UWorldCellRecord>([this, spatialParitioningComponentData, &unrealNavigationSystem, &persistentWorld]
	(UWorldCellRecord* worldCellRecord)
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

		if (worldCellRecord->IsRootCell())
		{
			const FString packageName = worldCellRecord->m_sublevelReference.GetLongPackageName();
			persistentWorld = LoadWorld(packageName, EWorldType::Type::Game);
			if (persistentWorld)
			{
				UE_LOG(LogTemp, Display, TEXT("===> Successfully loaded world: %s"), *persistentWorld->GetName());

				unrealNavigationSystem = UNavigationSystemV1::GetCurrent(persistentWorld);
				if (unrealNavigationSystem)
				{
					UE_LOG(LogTemp, Display, TEXT("=====> Retrieved navigation system"));

					unrealNavigationSystem->InitializeForWorld(*persistentWorld, FNavigationSystemRunMode::GameMode);
				}
			}
			else
			{
				UE_LOG(LogTemp, Display, TEXT("===> Failed to load world at path: %s"), *packageName);
			}
		}
		else if (persistentWorld)
		{
			// Trigger async load
			bool bSuccess = false;

			ULevelStreamingDynamic::FLoadLevelInstanceParams params(persistentWorld, worldCellRecord->m_sublevelReference.GetLongPackageName(), FTransform());
			params.bLoadAsTempPackage = true;
			params.bInitiallyVisible = true;

			ULevelStreamingDynamic* levelStreaming = ULevelStreamingDynamic::LoadLevelInstance(params, bSuccess);
			if (levelStreaming)
			{
				UE_LOG(LogTemp, Display, TEXT("===> Successfully streamed sublevel: %s"), *params.LongPackageName);

				levelStreaming->SetShouldBeLoaded(true);
				levelStreaming->SetShouldBeVisible(true);
				persistentWorld->FlushLevelStreaming();
				if (levelStreaming->IsLevelLoaded() && levelStreaming->IsLevelVisible())
				{
					UE_LOG(LogTemp, Display, TEXT("=====> Successfully added sublevel to world: %s"), *params.LongPackageName);

					if (ULevel* loadedLevel = levelStreaming->GetLoadedLevel())
					{
						for (AActor* actor : loadedLevel->Actors)
						{
							if (ANavMeshBoundsVolume* boundsVolume = Cast<ANavMeshBoundsVolume>(actor))
							{
								unrealNavigationSystem->OnNavigationBoundsUpdated(boundsVolume);
								UE_LOG(LogTemp, Display, TEXT("=====> Updated navigation bounds!"));
							}
						}
					}
				}
			}
		}

		if (persistentWorld)
		{
			persistentWorld->Tick(ELevelTick::LEVELTICK_All, 1.0f);
		}

		const FVector queryLocation = WorldCellSystems::GetWorldCellCenter(worldCellRecord, spatialParitioningComponentData->m_worldCellExtent);
		SpatialPartitioningSystems::GatherAvoidanceObstacles(persistentWorld, queryLocation, spatialParitioningComponentData->m_worldCellExtent, obstaclesRecord->m_obstaclesContainer);

		obstaclesRecord->Modify(true);
		obstaclesRecord->SaveRecord();
	});

	return 0;
}

void UUpdateObstaclesRecordsCommandlet::OnFinish()
{
	ArgusECSCommandletInterface::TeardownECSForCommandlet();
}