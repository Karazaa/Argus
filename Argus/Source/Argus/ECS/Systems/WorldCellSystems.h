// Copyright Karazaa. This is a part of an RTS project called Argus.

#pragma once

#include "ArgusEntity.h"
#include "ArgusLogging.h"
#include "ArgusMath.h"
#include "Engine/World.h"
#include "RecordDependencies/CellIndexKey.h"

class UWorldCellRecord;
struct SpatialPartitioningComponent;
struct WorldCellComponent;
struct WorldCellSystemsArgs;
struct WorldReferenceComponent;

class WorldCellSystems
{
public:
	static void RunSystems(float deltaTime);

	static FCellIndexKey GetWorldCellIndiciesForUECoordinate(const FVector2D& location)
	{
		const SpatialPartitioningComponent* spatialPartitioningComponent = ArgusEntity::GetSingletonEntity().GetComponent<SpatialPartitioningComponent>();
		ARGUS_RETURN_ON_NULL_VALUE(spatialPartitioningComponent, ArgusECSLog, FCellIndexKey());

		const float cellX = ArgusMath::SafeDivide(location.Y, spatialPartitioningComponent->m_worldCellExtent);
		const float cellY = ArgusMath::SafeDivide(location.X, spatialPartitioningComponent->m_worldCellExtent);

		FCellIndexKey cellCoordinates = FCellIndexKey(cellX < 0.0f ? FMath::CeilToInt32(cellX) : FMath::FloorToInt32(cellX),
													  cellY < 0.0f ? FMath::CeilToInt32(cellY) : FMath::FloorToInt32(cellY));

		return cellCoordinates;
	}

	static uint32 GetWorldCellRecordId(UWorld* world, const FCellIndexKey& cellIndexKey);
	static uint32 GetWorldCellRecordId(UWorld* world, int32 worldCellX, int32 worldCellY);

	static void AsyncPreloadWorldCellRecord(UWorld* world, const FCellIndexKey& cellIndexKey);
	static void AsyncPreloadWorldCellRecord(UWorld* world, int32 worldCellX, int32 worldCellY);

	static const UWorldCellRecord* GetWorldCellRecord(UWorld* world, const FCellIndexKey& cellIndexKey);
	static const UWorldCellRecord* GetWorldCellRecord(UWorld* world, int32 worldCellX, int32 worldCellY);
	static const UWorldCellRecord* GetWorldCellRecord(const WorldCellComponent* worldCellComponent, const WorldReferenceComponent* worldReferenceComponent);
	ARGUS_API static FVector GetWorldCellCenter(const UWorldCellRecord* worldCellRecord, float worldCellExtent);

#if WITH_EDITOR
	static UWorldCellRecord* GetWorldCellRecord(UWorld* world, const FVector& location);
#endif // WITH_EDITOR

	template<typename PointArray, typename CellArray>
	static void GetWorldCellIndicesForPolygonAABB(const PointArray& polygonPoints, CellArray& outWorldCellIndices)
	{
		ARGUS_TRACE(WorldCellSystems::GetWorldCellIndicesForPolygonAABB);

		outWorldCellIndices.Reset();

		FVector2D min = FVector2D(MAX_flt, MAX_flt);
		FVector2D max = FVector2D(MIN_flt, MIN_flt);

		for (int32 i = 0; i < polygonPoints.Num(); ++i)
		{
			if (polygonPoints[i].X < min.X)
			{
				min.X = polygonPoints[i].X;
			}
			if (polygonPoints[i].Y < min.Y)
			{
				min.Y = polygonPoints[i].Y;
			}
			if (polygonPoints[i].X > max.X)
			{
				max.X = polygonPoints[i].X;
			}
			if (polygonPoints[i].Y > max.Y)
			{
				max.Y = polygonPoints[i].Y;
			}
		}

		const FCellIndexKey minIndex = WorldCellSystems::GetWorldCellIndiciesForUECoordinate(min);
		const FCellIndexKey maxIndex = WorldCellSystems::GetWorldCellIndiciesForUECoordinate(max);

		outWorldCellIndices.Reserve((maxIndex.m_cellXIndex - minIndex.m_cellXIndex) * (maxIndex.m_cellYIndex - minIndex.m_cellYIndex));
		for (int32 i = minIndex.m_cellXIndex; i <= maxIndex.m_cellXIndex; ++i)
		{
			for (int32 j = minIndex.m_cellYIndex; j <= maxIndex.m_cellYIndex; ++j)
			{
				FCellIndexKey& index = outWorldCellIndices.AddDefaulted_GetRef();
				index.m_cellXIndex = i;
				index.m_cellYIndex = j;
			}
		}
	}

private:
	static void UpdateWorldCellLocationPerEntity(const WorldCellSystemsArgs& components, const SpatialPartitioningComponent* spatialPartitioningComponent);
	static void UpdateWorldCellSublevelLoadState();

	static void LoadSublevelForCell(UWorld* world, const FCellIndexKey& cellIndexKey);
	static void UnloadSublevelForCell(const FCellIndexKey& cellIndexKey);
};
