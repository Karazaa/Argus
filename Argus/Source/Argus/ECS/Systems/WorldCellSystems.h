// Copyright Karazaa. This is a part of an RTS project called Argus.

#pragma once

#include "ArgusEntity.h"
#include "ArgusLogging.h"
#include "ArgusMath.h"
#include "Engine/World.h"

class UWorldCellRecord;
struct SpatialPartitioningComponent;
struct WorldCellComponent;
struct WorldCellSystemsArgs;
struct WorldReferenceComponent;

class WorldCellSystems
{
public:
	static void RunSystems(float deltaTime);

	static FIntVector2 GetWorldCellIndiciesForUECoordinate(const FVector2D& location)
	{
		const SpatialPartitioningComponent* spatialPartitioningComponent = ArgusEntity::GetSingletonEntity().GetComponent<SpatialPartitioningComponent>();
		ARGUS_RETURN_ON_NULL_VALUE(spatialPartitioningComponent, ArgusECSLog, FIntVector2());

		const float cellX = ArgusMath::SafeDivide(location.Y, spatialPartitioningComponent->m_worldCellExtent);
		const float cellY = ArgusMath::SafeDivide(location.X, spatialPartitioningComponent->m_worldCellExtent);

		FIntVector2 cellCoordinates;
		cellCoordinates.X = cellX < 0.0f ? FMath::CeilToInt32(cellX) : FMath::FloorToInt32(cellX);
		cellCoordinates.Y = cellY < 0.0f ? FMath::CeilToInt32(cellY) : FMath::FloorToInt32(cellY);

		return cellCoordinates;
	}

	static const UWorldCellRecord* GetWorldCellRecordForIndicies(UWorld* world, int32 worldCellX, int32 worldCellY);
	static const UWorldCellRecord* GetWorldCellRecordPerEntity(const WorldCellComponent* worldCellComponent, const WorldReferenceComponent* worldReferenceComponent);

#if WITH_EDITOR
	static UWorldCellRecord* GetWorldCellRecordForLocation(UWorld* world, const FVector& location);
#endif // WITH_EDITOR

	template<typename Array>
	static void GetWorldCellIndicesForPolygonAABB(UWorld* world, Array polygonPoints, TArray<FIntVector2>& outWorldCellIndices)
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

		const FIntVector2 minIndex = WorldCellSystems::GetWorldCellIndiciesForUECoordinate(min);
		const FIntVector2 maxIndex = WorldCellSystems::GetWorldCellIndiciesForUECoordinate(max);

		outWorldCellIndices.Reserve((maxIndex.X - minIndex.X) * (maxIndex.Y - minIndex.Y));
		for (int32 i = minIndex.X; i <= maxIndex.X; ++i)
		{
			for (int32 j = minIndex.Y; j <= maxIndex.Y; ++j)
			{
				FIntVector2& index = outWorldCellIndices.AddDefaulted_GetRef();
				index.X = i;
				index.Y = j;
			}
		}
	}

private:
	static void UpdateWorldCellLocationPerEntity(const WorldCellSystemsArgs& components, const SpatialPartitioningComponent* spatialPartitioningComponent);
};
