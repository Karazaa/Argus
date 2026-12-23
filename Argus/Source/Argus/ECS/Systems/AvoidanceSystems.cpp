// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "AvoidanceSystems.h"
#include "ArgusIterators.h"
#include "ArgusMath.h"
#include "ArgusSystemsManager.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Systems/CombatSystems.h"
#include "Systems/FlockingSystems.h"
#include "Systems/TargetingSystems.h"
#include "Systems/TransformSystems.h"
#include <limits>

#if !UE_BUILD_SHIPPING
#include "ArgusECSDebugger.h"
#include "DrawDebugHelpers.h"
#endif //!UE_BUILD_SHIPPING

void AvoidanceSystems::RunSystems(UWorld* worldPointer, float deltaTime)
{
	ARGUS_TRACE(AvoidanceSystems::RunSystems);

	ArgusIterators::IterateSystemsArgs<TransformSystemsArgs>([worldPointer, deltaTime](TransformSystemsArgs& components)
	{
		if (components.m_entity.IsKillable() && !components.m_entity.IsAlive())
		{
			return;
		}

		if (components.m_taskComponent->m_constructionState == EConstructionState::BeingConstructed)
		{
			return;
		}

		const NearbyEntitiesComponent* nearbyEntitiesComponent = components.m_entity.GetComponent<NearbyEntitiesComponent>();
		if (!nearbyEntitiesComponent)
		{
			return;
		}

		ProcessORCAvoidance(worldPointer, deltaTime, components, nearbyEntitiesComponent);
	});
}

#pragma region Optimal Reciprocal Collision Avoidance
void AvoidanceSystems::ProcessORCAvoidance(UWorld* worldPointer, float deltaTime, const TransformSystemsArgs& components, const NearbyEntitiesComponent* nearbyEntitiesComponent)
{
	ARGUS_MEMORY_TRACE(ArgusAvoidanceSystems);
	ARGUS_TRACE(AvoidanceSystems::ProcessORCAvoidance);

	if (!components.AreComponentsValidCheck(ARGUS_FUNCNAME))
	{
		return;
	}
	ARGUS_RETURN_ON_NULL(nearbyEntitiesComponent, ArgusECSLog);

	const ArgusEntity singletonEntity = ArgusEntity::GetSingletonEntity();
	if (!singletonEntity)
	{
		ARGUS_LOG(ArgusECSLog, Error, TEXT("[%s] Could not retrieve singleton %s."), ARGUS_FUNCNAME, ARGUS_NAMEOF(ArgusEntity))
		return;
	}

	SpatialPartitioningComponent* spatialPartitioningComponent = singletonEntity.GetComponent<SpatialPartitioningComponent>();
	ARGUS_RETURN_ON_NULL(spatialPartitioningComponent, ArgusECSLog);

	bool shouldShowAvoidanceDebug = false;

#if !UE_BUILD_SHIPPING
	shouldShowAvoidanceDebug = ArgusECSDebugger::ShouldShowAvoidanceDebugForEntity(components.m_entity.GetId());
	if (ArgusECSDebugger::ShouldShowGroupDebugForEntity(components.m_entity.GetId()))
	{
		const FVector debugLocation = components.m_transformComponent->m_location + ArgusECSConstants::k_debugDrawHeightAdjustment;
		DrawDebugCircle(worldPointer, debugLocation, GetAvoidanceRange(components.m_entity, AvoidanceRange::GroupEnter) + components.m_transformComponent->m_radius, 
						20,	FColor::Emerald, false, -1.0f, 0, ArgusECSConstants::k_debugDrawLineWidth, FVector::RightVector, FVector::ForwardVector, false);
		DrawDebugCircle(worldPointer, debugLocation, GetAvoidanceRange(components.m_entity, AvoidanceRange::GroupExit) + components.m_transformComponent->m_radius, 
						20, FColor::Blue, false, -1.0f, 0, ArgusECSConstants::k_debugDrawLineWidth, FVector::RightVector, FVector::ForwardVector, false);
		const uint16 groupLeaderId = GetAvoidanceGroupLeader(components.m_entity).GetId();
		DrawDebugString(worldPointer, debugLocation, FString::Printf(TEXT("%d"), groupLeaderId), nullptr, FColor::Emerald, 0.0f, true, 1.0f);
	}
#endif //!UE_BUILD_SHIPPING

	CreateEntityORCALinesParams params;
	params.m_sourceEntityLocation3D = components.m_transformComponent->m_location;
	params.m_sourceEntityLocation = ArgusMath::ToCartesianVector2(FVector2D(params.m_sourceEntityLocation3D));

	const NearbyObstaclesComponent* nearbyObstaclesComponent = components.m_entity.GetComponent<NearbyObstaclesComponent>();
	if (nearbyObstaclesComponent)
	{
		params.m_hasObstacles = nearbyObstaclesComponent->m_obstacleIndicies.AnyObstacleInidiciesInAvoidanceRange();
	}

	FVector2D desiredVelocity = GetDesiredVelocity(components, params.m_hasObstacles);

	params.m_sourceEntityVelocity = desiredVelocity.IsNearlyZero() ? ArgusMath::ToCartesianVector2(desiredVelocity) : ArgusMath::ToCartesianVector2(components.m_velocityComponent->m_currentVelocity);
	params.m_deltaTime = deltaTime;
	params.m_entityRadius = components.m_transformComponent->m_radius;

	const float entityPredictionTime = GetAvoidancePredictionTime(components.m_entity, AvoidanceRange::Entity);
	const float obstaclePredictionTime = GetAvoidancePredictionTime(components.m_entity, AvoidanceRange::Obstacle);
	params.m_inverseEntityPredictionTime = ArgusMath::SafeDivide(1.0f, entityPredictionTime);
	params.m_inverseObstaclePredictionTime = ArgusMath::SafeDivide(1.0f, obstaclePredictionTime);
	params.m_adjacentEntityRange = GetAvoidanceRange(components.m_entity, AvoidanceRange::Entity, entityPredictionTime);
	params.m_adjacentObstacleRange = GetAvoidanceRange(components.m_entity, AvoidanceRange::Obstacle, obstaclePredictionTime);

	params.m_spatialPartitioningComponent = spatialPartitioningComponent;

	// If no entities nearby, then nothing can effect our navigation, so we should just early out with a desired velocity.
	if (!shouldShowAvoidanceDebug && nearbyEntitiesComponent->GetNearbyEntities(components.m_taskComponent->m_flightState != EFlightState::Grounded).GetEntityIdsInAvoidanceRange().IsEmpty())
	{
		components.m_velocityComponent->m_proposedAvoidanceVelocity = ArgusMath::ToUnrealVector2(desiredVelocity);
		return;
	}

	// Generate ORCA lines for grounded entities.
	// TODO JAMES: Create a component cached calculatedORCALines array to reduce allocation?
	TArray<ORCALine> calculatedORCALines;
	if (params.m_hasObstacles)
	{
		CreateObstacleORCALines(worldPointer, params, components, nearbyObstaclesComponent, calculatedORCALines);
	}
	const int32 numStaticObstacles = calculatedORCALines.Num();

	// Iterate over the found entities and generate ORCA lines based on their current states.
	CreateEntityORCALines(params, components, nearbyEntitiesComponent, calculatedORCALines, desiredVelocity);

	int32 failureLine = -1;
	FVector2D resultingVelocity = FVector2D::ZeroVector;
	const float desiredSpeed = TransformSystems::GetDesiredSpeed(components.m_taskComponent, components.m_velocityComponent);
	if (!TwoDimensionalLinearProgram(calculatedORCALines, desiredSpeed, desiredVelocity, false, resultingVelocity, failureLine))
	{
		ThreeDimensionalLinearProgram(calculatedORCALines, desiredSpeed, failureLine, numStaticObstacles, resultingVelocity);
	}

	if (resultingVelocity.SquaredLength() > FMath::Square(desiredSpeed))
	{
		resultingVelocity = resultingVelocity.GetSafeNormal() * desiredSpeed;
	}

#if !UE_BUILD_SHIPPING
	if (worldPointer && shouldShowAvoidanceDebug)
	{
		params.m_sourceEntityLocation3D.Z += ArgusECSConstants::k_debugDrawHeightAdjustment;
		DrawDebugCircle(worldPointer, params.m_sourceEntityLocation3D, params.m_adjacentObstacleRange, 20, FColor::Orange, false, -1.0f, 0, ArgusECSConstants::k_debugDrawLineWidth, FVector::RightVector, FVector::ForwardVector, false);
		DrawDebugCircle(worldPointer, params.m_sourceEntityLocation3D, params.m_adjacentEntityRange + +components.m_transformComponent->m_radius, 20, FColor::Yellow, false, -1.0f, 0, ArgusECSConstants::k_debugDrawLineWidth, FVector::RightVector, FVector::ForwardVector, false);
		DrawORCADebugLines(worldPointer, params, calculatedORCALines, false, numStaticObstacles);
		DrawDebugLine(worldPointer, params.m_sourceEntityLocation3D, params.m_sourceEntityLocation3D + FVector(ArgusMath::ToUnrealVector2(resultingVelocity), 0.0f), FColor::Magenta, false, -1.0f, 0, ArgusECSConstants::k_debugDrawLineWidth);
		DrawDebugLine(worldPointer, params.m_sourceEntityLocation3D, params.m_sourceEntityLocation3D + FVector(ArgusMath::ToUnrealVector2(desiredVelocity), 0.0f), FColor::Turquoise, false, -1.0f, 0, ArgusECSConstants::k_debugDrawLineWidth);
	}
#endif //!UE_BUILD_SHIPPING

	components.m_velocityComponent->m_proposedAvoidanceVelocity = ArgusMath::ToUnrealVector2(resultingVelocity);
}

ArgusEntity AvoidanceSystems::GetAvoidanceGroupLeader(ArgusEntity entity)
{
	if (!entity)
	{
		return ArgusEntity::k_emptyEntity;
	}

	const AvoidanceGroupingComponent* avoidanceGroupingComponent = entity.GetComponent<AvoidanceGroupingComponent>();
	if (!avoidanceGroupingComponent)
	{
		return ArgusEntity::k_emptyEntity;
	}

	return ArgusEntity::RetrieveEntity(avoidanceGroupingComponent->m_groupId);
}

bool AvoidanceSystems::AreInSameAvoidanceGroup(ArgusEntity entity, ArgusEntity otherEntity)
{
	const AvoidanceGroupingComponent* avoidanceGroupingComponent = entity.GetComponent<AvoidanceGroupingComponent>();
	if (!avoidanceGroupingComponent)
	{
		return false;
	}

	const AvoidanceGroupingComponent* otherAvoidanceGroupingComponent = otherEntity.GetComponent<AvoidanceGroupingComponent>();
	if (!otherAvoidanceGroupingComponent)
	{
		return false;
	}

	return avoidanceGroupingComponent->m_groupId == otherAvoidanceGroupingComponent->m_groupId;
}

void AvoidanceSystems::DecrementIdleEntitiesInGroup(ArgusEntity entity)
{
	if (!entity)
	{
		return;
	}

	ArgusEntity groupLeader = GetAvoidanceGroupLeader(entity);
	if (!groupLeader)
	{
		return;
	}

	if (AvoidanceGroupingComponent* groupingComponent = groupLeader.GetComponent<AvoidanceGroupingComponent>())
	{
		if (entity.IsIdle())
		{
			groupingComponent->m_numberOfIdleEntities--;
		}
	}
}

TOptional<FVector> AvoidanceSystems::GetAvoidanceGroupDestinationLocation(const TransformSystemsArgs& components)
{
	if (!components.AreComponentsValidCheck(ARGUS_FUNCNAME))
	{
		return NullOpt;
	}

	const AvoidanceGroupingComponent* avoidanceGroupingComponent = components.m_entity.GetComponent<AvoidanceGroupingComponent>();
	if (!avoidanceGroupingComponent)
	{
		return NullOpt;
	}

	ArgusEntity groupLeaderEntity = ArgusEntity::RetrieveEntity(avoidanceGroupingComponent->m_groupId);
	if (!groupLeaderEntity)
	{
		return NullOpt;
	}

	TOptional<FVector> groupDestinationLocation = TargetingSystems::GetCurrentTargetLocationForEntity(components.m_entity);
	if (!groupDestinationLocation.IsSet())
	{
		return NullOpt;
	}

	return groupDestinationLocation;
}

TOptional<FVector> AvoidanceSystems::GetAvoidanceGroupSourceLocation(const TransformSystemsArgs& components)
{
	if (!components.AreComponentsValidCheck(ARGUS_FUNCNAME))
	{
		return NullOpt;
	}

	const AvoidanceGroupingComponent* avoidanceGroupingComponent = components.m_entity.GetComponent<AvoidanceGroupingComponent>();
	if (!avoidanceGroupingComponent)
	{
		return NullOpt;
	}

	ArgusEntity groupLeaderEntity = ArgusEntity::RetrieveEntity(avoidanceGroupingComponent->m_groupId);
	if (!groupLeaderEntity)
	{
		return NullOpt;
	}

	const AvoidanceGroupingComponent* groupLeaderAvoidanceGroupingComponent = groupLeaderEntity.GetComponent<AvoidanceGroupingComponent>();
	if (!groupLeaderAvoidanceGroupingComponent)
	{
		return NullOpt;
	}

	TOptional<FVector> output = TOptional<FVector>(groupLeaderAvoidanceGroupingComponent->m_groupAverageLocation);
	return output;
}

FVector2D AvoidanceSystems::GetFlockingVelocity(const TransformSystemsArgs& components)
{
	if (!components.AreComponentsValidCheck(ARGUS_FUNCNAME) || !components.m_targetingComponent->HasAnyTarget())
	{
		return FVector2D::ZeroVector;
	}

	const AvoidanceGroupingComponent* entityAvoidanceGroupComponent = components.m_entity.GetComponent<AvoidanceGroupingComponent>();
	const FlockingComponent* entityFlockingComponent = components.m_entity.GetComponent<FlockingComponent>();
	if (!entityAvoidanceGroupComponent || !entityFlockingComponent)
	{
		return FVector2D::ZeroVector;
	}

	if (entityFlockingComponent->m_flockingState == EFlockingState::Stable ||
		entityAvoidanceGroupComponent->m_groupId == ArgusECSConstants::k_maxEntities)
	{
		return FVector2D::ZeroVector;
	}

	return FVector2D(FlockingSystems::GetFlockingPoint(ArgusEntity::RetrieveEntity(entityAvoidanceGroupComponent->m_groupId)) - components.m_transformComponent->m_location);
}

float AvoidanceSystems::GetAvoidancePredictionTime(ArgusEntity entity, AvoidanceRange avoidanceRange)
{
	const GlobalSettingsComponent* settings = GlobalSettingsComponent::Get();
	const TransformComponent* transformComponent = entity.GetComponent<TransformComponent>();
	ARGUS_RETURN_ON_NULL_VALUE(settings, ArgusECSLog, 1.0f);
	ARGUS_RETURN_ON_NULL_VALUE(transformComponent, ArgusECSLog, 1.0f);

	float output = 0.0f;
	const float desiredSpeed = TransformSystems::GetDesiredSpeed(entity);
	if (!FMath::IsNearlyZero(desiredSpeed))
	{
		output = transformComponent->m_radius / desiredSpeed;
	}

	switch (avoidanceRange)
	{
		case AvoidanceRange::Entity:
			output += settings->m_avoidanceEntityDetectionPredictionTime;
			break;
		case AvoidanceRange::Obstacle:
			output += settings->m_avoidanceObstacleDetectionPredictionTime;
			break;
		case AvoidanceRange::GroupEnter:
			output += settings->m_avoidanceGroupEnterPredictionTime;
			break;
		case AvoidanceRange::GroupExit:
			output += settings->m_avoidanceGroupExitPredictionTime;
			break;
		default:
			break;
	}

	return output;
}

float AvoidanceSystems::GetAvoidanceRange(ArgusEntity entity, AvoidanceRange avoidanceRange, float predictionTime)
{
	const TransformComponent* transformComponent = entity.GetComponent<TransformComponent>();
	ARGUS_RETURN_ON_NULL_VALUE(transformComponent, ArgusECSLog, 0.0f);

	float output = transformComponent->m_radius;

	const float desiredSpeed = TransformSystems::GetDesiredSpeed(entity);
	if (!FMath::IsNearlyZero(desiredSpeed))
	{
		output = desiredSpeed * predictionTime;
	}

	return output;
}

float AvoidanceSystems::GetAvoidanceRange(ArgusEntity entity, AvoidanceRange avoidanceRange)
{
	return GetAvoidanceRange(entity, avoidanceRange, GetAvoidancePredictionTime(entity, avoidanceRange));
}

void AvoidanceSystems::CreateObstacleORCALines(UWorld* worldPointer, const CreateEntityORCALinesParams& params, const TransformSystemsArgs& components, const NearbyObstaclesComponent* nearbyObstaclesComponent,  TArray<ORCALine>& outORCALines)
{
	const GlobalSettingsComponent* settings = ArgusEntity::GetSingletonEntity().GetComponent<GlobalSettingsComponent>();
	ARGUS_RETURN_ON_NULL(settings, ArgusECSLog);
	if (!worldPointer || !params.m_spatialPartitioningComponent || !nearbyObstaclesComponent)
	{
		return;
	}

	const TArray<ObstacleIndicies, ArgusContainerAllocator<20u> >& obstacleIndicies = nearbyObstaclesComponent->m_obstacleIndicies.GetObstacleIndiciesInAvoidanceRange();
	for (int32 i = 0; i < obstacleIndicies.Num(); ++i)
	{
		const FObstaclePointArray& obstaclesArray = params.m_spatialPartitioningComponent->GetObstalcesContainer(obstacleIndicies[i].m_obstacleRecordId).m_obstacleArrays[obstacleIndicies[i].m_obstacleIndex];
		const int32 currentObstacleIndex = obstaclesArray.GetCurrentNonAliasIndex(obstacleIndicies[i].m_obstaclePointIndex);
		const int32 previousObstacleIndex = obstaclesArray.GetPreviousNonAliasIndex(currentObstacleIndex);
		const int32 nextObstacleIndex = obstaclesArray.GetNextNonAliasIndex(currentObstacleIndex);

		const FObstaclePoint& previous = obstaclesArray.m_obstaclePoints[previousObstacleIndex];
		const FObstaclePoint& current = obstaclesArray.m_obstaclePoints[currentObstacleIndex];
		const FObstaclePoint& next = obstaclesArray.m_obstaclePoints[nextObstacleIndex];

		if (FMath::Abs(current.m_height - params.m_sourceEntityLocation3D.Z) > settings->m_maxAvoidanceObstaclePointHeightDifference)
		{
			continue;
		}

		CalculateORCALineForObstacleSegment(params, current, next, previous.m_direction, outORCALines);

#if !UE_BUILD_SHIPPING
		if (ArgusECSDebugger::ShouldShowAvoidanceDebugForEntity(components.m_entity.GetId()))
		{
			previous.DrawDebugObstaclePoint(worldPointer, 0.1f, true, obstaclesArray.IsPointElevated(previousObstacleIndex));
			current.DrawDebugObstaclePoint(worldPointer, 0.1f, true, obstaclesArray.IsPointElevated(currentObstacleIndex));
			next.DrawDebugObstaclePoint(worldPointer, 0.1f, true, obstaclesArray.IsPointElevated(nextObstacleIndex));
		}
#endif //!UE_BUILD_SHIPPING
	}

#if !UE_BUILD_SHIPPING
	if (worldPointer && ArgusECSDebugger::ShouldShowAvoidanceDebugForEntity(components.m_entity.GetId()))
	{
		DrawORCADebugLines(worldPointer, params, outORCALines, true, 0);
	}
#endif //!UE_BUILD_SHIPPING
}

void AvoidanceSystems::CreateEntityORCALines(const CreateEntityORCALinesParams& params, const TransformSystemsArgs& components, const NearbyEntitiesComponent* nearbyEntitiesComponent, TArray<ORCALine>& outORCALines, FVector2D& outDesiredVelocity)
{
	if (!components.AreComponentsValidCheck(ARGUS_FUNCNAME))
	{
		return;
	}
	ARGUS_RETURN_ON_NULL(nearbyEntitiesComponent, ArgusECSLog);

	const GlobalSettingsComponent* settings = GlobalSettingsComponent::Get();
	const EffortCoefficientSettingsComponent* effortSettings = EffortCoefficientSettingsComponent::Get();
	ARGUS_RETURN_ON_NULL(settings, ArgusECSLog);
	ARGUS_RETURN_ON_NULL(effortSettings, ArgusECSLog);

	const AvoidanceGroupingComponent* sourceGroupingComponent = components.m_entity.GetComponent<AvoidanceGroupingComponent>();
	const bool isGrounded = components.m_taskComponent->m_flightState == EFlightState::Grounded;
	for (int32 i = 0; i < nearbyEntitiesComponent->GetNearbyEntities(!isGrounded).GetEntityIdsInAvoidanceRange().Num(); ++i)
	{
		ArgusEntity foundEntity = ArgusEntity::RetrieveEntity(nearbyEntitiesComponent->GetNearbyEntities(!isGrounded).GetEntityIdsInAvoidanceRange()[i]);
		if (!foundEntity)
		{
			continue;
		}

		if ((foundEntity.IsKillable() && !foundEntity.IsAlive()) || foundEntity.IsPassenger())
		{
			continue;
		}

		const TransformComponent* foundTransformComponent = foundEntity.GetComponent<TransformComponent>();
		if (!foundTransformComponent || foundTransformComponent->m_isAvoidanceExcluded)
		{
			continue;
		}

		CreateEntityORCALinesParamsPerEntity perEntityParams;
		const AvoidanceGroupingComponent* foundGroupingComponent = foundEntity.GetComponent<AvoidanceGroupingComponent>();
		if (sourceGroupingComponent && foundGroupingComponent && sourceGroupingComponent->m_groupId == foundGroupingComponent->m_groupId)
		{
			perEntityParams.m_inSameAvoidanceGroup = true;
		}

		const float effortCoefficient = GetEffortCoefficientForEntityPair(effortSettings, components, foundEntity, sourceGroupingComponent, foundGroupingComponent, params.m_hasObstacles, perEntityParams.m_inSameAvoidanceGroup);
		if (effortCoefficient == 0.0f)
		{
			continue;
		}

		perEntityParams.m_foundEntityLocation = ArgusMath::ToCartesianVector2(FVector2D(foundTransformComponent->m_location));
		perEntityParams.m_inverseEntityPredictionTime = params.m_inverseEntityPredictionTime;

		if (const VelocityComponent* foundVelocityComponent = foundEntity.GetComponent<VelocityComponent>())
		{
			perEntityParams.m_foundEntityVelocity = ArgusMath::ToCartesianVector2(foundVelocityComponent->m_currentVelocity);
		}
		else
		{
			perEntityParams.m_foundEntityVelocity = FVector2D::ZeroVector;
		}
		
		perEntityParams.m_entityRadius = foundTransformComponent->m_radius;

		FVector2D velocityToBoundaryOfVO = FVector2D::ZeroVector;
		ORCALine calculatedORCALine;

		if (!FindORCALineAndVelocityToBoundaryPerEntity(params, perEntityParams, velocityToBoundaryOfVO, calculatedORCALine))
		{
			continue;
		}
		
		calculatedORCALine.m_point = params.m_sourceEntityVelocity + (velocityToBoundaryOfVO * effortCoefficient);

#if !UE_BUILD_SHIPPING
		calculatedORCALine.m_instigatingEntityId = foundEntity.GetId();
#endif //!UE_BUILD_SHIPPING

		outORCALines.Add(calculatedORCALine);
	}
}

bool AvoidanceSystems::FindORCALineAndVelocityToBoundaryPerEntity(const CreateEntityORCALinesParams& params, const CreateEntityORCALinesParamsPerEntity& perEntityParams, FVector2D& velocityToBoundaryOfVO, ORCALine& calculatedORCALine)
{
	ARGUS_TRACE(AvoidanceSystems::FindORCALineAndVelocityToBoundaryPerEntity);

	const FVector2D relativeLocation = perEntityParams.m_foundEntityLocation - params.m_sourceEntityLocation;
	const FVector2D relativeVelocity = params.m_sourceEntityVelocity - perEntityParams.m_foundEntityVelocity;
	const float relativeLocationDistanceSquared = relativeLocation.SquaredLength();
	const float combinedRadius = params.m_entityRadius + perEntityParams.m_entityRadius;
	const float combinedRadiusSquared = FMath::Square(combinedRadius);

	if (relativeLocationDistanceSquared > combinedRadiusSquared)
	{
		// No collision yet.
		const FVector2D cutoffCenterToRelativeVelocity = relativeVelocity - (perEntityParams.m_inverseEntityPredictionTime * relativeLocation);
		const float cutoffCenterToRelativeVelocityLengthSqared = cutoffCenterToRelativeVelocity.SquaredLength();
		const float dotProduct = cutoffCenterToRelativeVelocity.Dot(relativeLocation);

		if ((dotProduct < 0.0f) && (cutoffCenterToRelativeVelocityLengthSqared > FMath::Square(ArgusECSConstants::k_avoidanceEpsilonValue)) && (FMath::Square(dotProduct) > (combinedRadiusSquared * cutoffCenterToRelativeVelocityLengthSqared)))
		{
			const float cutoffCenterToRelativeVelocityLength = FMath::Sqrt(cutoffCenterToRelativeVelocityLengthSqared);
			const FVector2D unitCutoffCenterToRelativeVelocity = cutoffCenterToRelativeVelocity / cutoffCenterToRelativeVelocityLength;
			calculatedORCALine.m_direction = FVector2D(unitCutoffCenterToRelativeVelocity.Y, -unitCutoffCenterToRelativeVelocity.X);
			velocityToBoundaryOfVO = ((combinedRadius * perEntityParams.m_inverseEntityPredictionTime) - cutoffCenterToRelativeVelocityLength) * unitCutoffCenterToRelativeVelocity;
		}
		else
		{
			const float leg = FMath::Sqrt(relativeLocationDistanceSquared - combinedRadiusSquared);
			const float legDeterminant = ArgusMath::Determinant(relativeLocation, cutoffCenterToRelativeVelocity);
			if (legDeterminant > ArgusECSConstants::k_avoidanceEpsilonValue)
			{
				calculatedORCALine.m_direction = FVector2D((relativeLocation.X * leg) - (relativeLocation.Y * combinedRadius),
					(relativeLocation.X * combinedRadius) + (relativeLocation.Y * leg));
			}
			else
			{
				calculatedORCALine.m_direction = -FVector2D((relativeLocation.X * leg) + (relativeLocation.Y * combinedRadius),
					(-relativeLocation.X * combinedRadius) + (relativeLocation.Y * leg));
			}
			calculatedORCALine.m_direction /= relativeLocationDistanceSquared;
			velocityToBoundaryOfVO = (relativeVelocity.Dot(calculatedORCALine.m_direction) * calculatedORCALine.m_direction) - relativeVelocity;
		}
	}
	else
	{
		// Collision occurred.
		const float inverseDeltaTime = 1.0f / params.m_deltaTime;

		const FVector2D cutoffCenterToRelativeVelocity = relativeVelocity - (inverseDeltaTime * relativeLocation);
		const float lengthCutoffCenterToRelativeVelocity = cutoffCenterToRelativeVelocity.Length();

		if (FMath::IsNearlyZero(lengthCutoffCenterToRelativeVelocity))
		{
			// In this case, we just gotta nudge the fella into a random direction by setting a random ORCA line.
			// TODO JAMES: Not entirely sold this is the best way to do the nudge.
			calculatedORCALine.m_direction = FVector2D(FMath::FRand(), FMath::FRand()).GetSafeNormal();
			velocityToBoundaryOfVO = FVector2D::ZeroVector;
		}
		else
		{
			const FVector2D normalizedCutoffCenterToRelativeVelocity = ArgusMath::SafeDivide(cutoffCenterToRelativeVelocity, lengthCutoffCenterToRelativeVelocity);
			calculatedORCALine.m_direction = FVector2D(normalizedCutoffCenterToRelativeVelocity.Y, -normalizedCutoffCenterToRelativeVelocity.X);
			velocityToBoundaryOfVO = ((combinedRadius * inverseDeltaTime) - lengthCutoffCenterToRelativeVelocity) * normalizedCutoffCenterToRelativeVelocity;
		}
	}

	return true;
}

bool AvoidanceSystems::OneDimensionalLinearProgram(const TArray<ORCALine>& orcaLines, const float radius, const FVector2D& preferredVelocity, bool shouldOptimizeDirection, const int32 lineIndex, FVector2D& resultingVelocity)
{
	ARGUS_TRACE(AvoidanceSystems::OneDimensionalLinearProgram);

	const float dotProduct = orcaLines[lineIndex].m_point.Dot(orcaLines[lineIndex].m_direction);
	const float discriminant = FMath::Square(dotProduct) + FMath::Square(radius) - orcaLines[lineIndex].m_point.SquaredLength();

	if (discriminant < 0.0f)
	{
		return false;
	}

	const float sqrtDiscriminant = FMath::Sqrt(discriminant);
	float tLeft = -dotProduct - sqrtDiscriminant;
	float tRight = -dotProduct + sqrtDiscriminant;

	for (int32 i = 0; i < lineIndex; ++i)
	{
		const float denominator = ArgusMath::Determinant(orcaLines[lineIndex].m_direction, orcaLines[i].m_direction);
		const float numerator = ArgusMath::Determinant(orcaLines[i].m_direction, orcaLines[lineIndex].m_point - orcaLines[i].m_point);

		if (FMath::IsNearlyZero(denominator, ArgusECSConstants::k_avoidanceEpsilonValue))
		{
			if (numerator < 0.0f)
			{
				return false;
			}

			continue;
		}

		const float t = numerator / denominator;

		if (denominator >= 0.0f)
		{
			tRight = FMath::Min(tRight, t);
		}
		else
		{
			tLeft = FMath::Max(tLeft, t);
		}

		if (tLeft > tRight)
		{
			return false;
		}
	}

	if (shouldOptimizeDirection)
	{
		if (preferredVelocity.Dot(orcaLines[lineIndex].m_direction) > 0.0f)
		{
			resultingVelocity = orcaLines[lineIndex].m_point + (tRight * orcaLines[lineIndex].m_direction);
		}
		else
		{
			resultingVelocity = orcaLines[lineIndex].m_point + (tLeft * orcaLines[lineIndex].m_direction);
		}
	}
	else
	{
		const float t = orcaLines[lineIndex].m_direction.Dot((preferredVelocity - orcaLines[lineIndex].m_point));
		if (t < tLeft)
		{
			resultingVelocity = orcaLines[lineIndex].m_point + (tLeft * orcaLines[lineIndex].m_direction);
		}
		else if (t > tRight)
		{
			resultingVelocity = orcaLines[lineIndex].m_point + (tRight * orcaLines[lineIndex].m_direction);
		}
		else
		{
			resultingVelocity = orcaLines[lineIndex].m_point + (t * orcaLines[lineIndex].m_direction);
		}
	}

	return true;
}

bool AvoidanceSystems::TwoDimensionalLinearProgram(const TArray<ORCALine>& orcaLines, const float radius, const FVector2D& preferredVelocity, bool shouldOptimizeDirection, FVector2D& resultingVelocity, int32& failureLine)
{
	ARGUS_TRACE(AvoidanceSystems::TwoDimensionalLinearProgram);

	if (shouldOptimizeDirection)
	{
		resultingVelocity = preferredVelocity * radius;
	}
	else if (preferredVelocity.SquaredLength() > FMath::Square(radius))
	{
		resultingVelocity = preferredVelocity.GetSafeNormal() * radius;
	}
	else
	{
		resultingVelocity = preferredVelocity;
	}

	for (int32 i = 0; i < orcaLines.Num(); ++i)
	{
		if (ArgusMath::Determinant(orcaLines[i].m_direction, orcaLines[i].m_point - resultingVelocity) > 0.0f)
		{
			const FVector2D cachedResultingVelocity = resultingVelocity;
			if (!OneDimensionalLinearProgram(orcaLines, radius, preferredVelocity, shouldOptimizeDirection, i, resultingVelocity))
			{
				resultingVelocity = cachedResultingVelocity;
				failureLine = i;
				return false;
			}
		}
	}

	failureLine = -1;
	return true;
}

void AvoidanceSystems::ThreeDimensionalLinearProgram(const TArray<ORCALine>& orcaLines, const float radius, const int32 lineIndex, const int numStaticObstacleORCALines, FVector2D& resultingVelocity)
{
	ARGUS_MEMORY_TRACE(ArgusAvoidanceSystems);

	float distance = 0.0f;

	for (int32 i = lineIndex; i < orcaLines.Num(); ++i)
	{
		if (ArgusMath::Determinant(orcaLines[i].m_direction, (orcaLines[i].m_point - resultingVelocity)) <= distance)
		{
			continue;
		}

		TArray<ORCALine> projectedLines;
		projectedLines.Append(&orcaLines[0], numStaticObstacleORCALines);

		for (int32 j = numStaticObstacleORCALines; j < i; ++j)
		{
			ORCALine orcaLine;
			const float determinant = ArgusMath::Determinant(orcaLines[i].m_direction, orcaLines[j].m_direction);
			if (FMath::IsNearlyZero(determinant, ArgusECSConstants::k_avoidanceEpsilonValue))
			{
				if (orcaLines[i].m_direction.Dot(orcaLines[j].m_direction) > 0.0f)
				{
					continue;
				}

				orcaLine.m_point = 0.5f * (orcaLines[i].m_point + orcaLines[j].m_point);
			}
			else
			{
				orcaLine.m_point = orcaLines[i].m_point + ((ArgusMath::Determinant(orcaLines[j].m_direction, orcaLines[i].m_point - orcaLines[j].m_point) / determinant) * orcaLines[i].m_direction);
			}

			orcaLine.m_direction = (orcaLines[j].m_direction - orcaLines[i].m_direction).GetSafeNormal();
			projectedLines.Add(orcaLine);
		}

		const FVector2D cachedResultingVelocity = resultingVelocity;
		int32 failureLine = -1;
		if (!TwoDimensionalLinearProgram(projectedLines, radius, FVector2D(-orcaLines[i].m_direction.Y, orcaLines[i].m_direction.X), true, resultingVelocity, failureLine))
		{
			resultingVelocity = cachedResultingVelocity;
		}

		distance = ArgusMath::Determinant(orcaLines[i].m_direction, orcaLines[i].m_point - resultingVelocity);
	}
}

FVector2D AvoidanceSystems::GetDesiredVelocity(const TransformSystemsArgs& components, bool isInRangeOfObstacles)
{
	if (!components.AreComponentsValidCheck(ARGUS_FUNCNAME))
	{
		return FVector2D::ZeroVector;
	}

	const FVector2D flockingVelocity = GetFlockingVelocity(components);
	const float desiredSpeed = TransformSystems::GetDesiredSpeed(components.m_taskComponent, components.m_velocityComponent);

	// If we are not executing a move task, we would like to early out with zero velocity as our desired velocity (this may change as we define more functionality for AvoidanceGroups)
	if (!components.m_taskComponent->IsExecutingMoveTask())
	{
		return flockingVelocity.IsNearlyZero() ? FVector2D::ZeroVector : ArgusMath::ToCartesianVector2(flockingVelocity.GetSafeNormal() * desiredSpeed);
	}

	const GlobalSettingsComponent* settings = GlobalSettingsComponent::Get();
	ARGUS_RETURN_ON_NULL_VALUE(settings, ArgusECSLog, FVector2D::ZeroVector);

	FVector desiredDirection = GetDesiredDirection(components, isInRangeOfObstacles, settings);
	if (desiredDirection.IsNearlyZero())
	{
		return FVector2D::ZeroVector;
	}

	FVector2D desiredDirection2D;
	if (isInRangeOfObstacles)
	{
		desiredDirection2D = FVector2D(desiredDirection);
	}
	else
	{
		desiredDirection2D = (FVector2D(desiredDirection).GetSafeNormal() * (1.0f - settings->m_flockingVelocityInfluence)) + (flockingVelocity.GetSafeNormal() * settings->m_flockingVelocityInfluence);
	}
	desiredDirection2D.Normalize();

	return ArgusMath::ToCartesianVector2(desiredDirection2D * desiredSpeed);
}

FVector AvoidanceSystems::GetDesiredDirection(const TransformSystemsArgs& components, bool isInRangeOfObstacles, const GlobalSettingsComponent* settings)
{
	ARGUS_RETURN_ON_NULL_VALUE(settings, ArgusECSLog, FVector::ZeroVector);
	if (!components.AreComponentsValidCheck(ARGUS_FUNCNAME))
	{
		return FVector::ZeroVector;
	}

	ArgusEntity groupLeaderEntity = GetAvoidanceGroupLeader(components.m_entity);
	if (!groupLeaderEntity)
	{
		if (components.m_navigationComponent->m_navigationPoints.Num() == 0u || !components.m_navigationComponent->HasValidNextIndex())
		{
			return FVector::ZeroVector;
		}

		return components.m_navigationComponent->m_navigationPoints[components.m_navigationComponent->m_lastPointIndex + 1] - components.m_transformComponent->m_location;
	}

	const AvoidanceGroupingComponent* groupLeaderGroupingComponent = groupLeaderEntity.GetComponent<AvoidanceGroupingComponent>();
	const NavigationComponent* groupLeaderNavigationComponent = groupLeaderEntity.GetComponent<NavigationComponent>();
	ARGUS_RETURN_ON_NULL_VALUE(groupLeaderGroupingComponent, ArgusECSLog, FVector::ZeroVector);
	ARGUS_RETURN_ON_NULL_VALUE(groupLeaderNavigationComponent, ArgusECSLog, FVector::ZeroVector);

	const int32 lastPointIndex = components.m_navigationComponent->m_lastPointIndex;
	if (groupLeaderNavigationComponent->m_navigationPoints.Num() == 0u || !groupLeaderNavigationComponent->HasValidNextGroupIndex())
	{
		return FVector::ZeroVector;
	}

	if (groupLeaderGroupingComponent->m_numberOfIdleEntities > 0)
	{
		if (!groupLeaderNavigationComponent->m_navigationPoints.IsValidIndex(lastPointIndex + 1))
		{
			return FVector::ZeroVector;
		}
		return groupLeaderNavigationComponent->m_navigationPoints[lastPointIndex + 1] - components.m_transformComponent->m_location;
	}

	if (isInRangeOfObstacles)
	{
		if (!groupLeaderNavigationComponent->m_navigationPoints.IsValidIndex(lastPointIndex + 1))
		{
			return FVector::ZeroVector;
		}

		// In this case, the desired velocity of the entity should be the closes point on the line from last waypoint to next waypoint.
		const FVector originalDirection = (groupLeaderNavigationComponent->m_navigationPoints[groupLeaderNavigationComponent->m_groupLastPointIndex + 1] - groupLeaderGroupingComponent->m_groupAverageLocation).GetSafeNormal();
		const FVector toTarget = (groupLeaderNavigationComponent->m_navigationPoints[lastPointIndex + 1] - components.m_transformComponent->m_location).GetSafeNormal();

		return (originalDirection * settings->m_avoidanceObstacleOriginalDirectionInfluence) + (toTarget * settings->m_avoidanceObstacleIndividualWaypointInfluence);
	}

	return groupLeaderNavigationComponent->m_navigationPoints[groupLeaderNavigationComponent->m_groupLastPointIndex + 1] - groupLeaderGroupingComponent->m_groupAverageLocation;
}

float AvoidanceSystems::FindAreaOfObstacleCartesian(const TArray<FObstaclePoint>& obstaclePoints)
{
	float area = 0.0f;

	for (int32 i = 0; i < obstaclePoints.Num(); ++i)
	{
		FVector2D point0 = obstaclePoints[i].m_point;
		FVector2D point1 = obstaclePoints[(i + 1) % obstaclePoints.Num()].m_point;

		float width = point1.X - point0.X;
		float height = (point1.Y + point0.Y) / 2.0f;

		area += width * height;
	}

	return area;
}

void AvoidanceSystems::CalculateORCALineForObstacleSegment(const CreateEntityORCALinesParams& params, FObstaclePoint obstaclePoint0, FObstaclePoint obstaclePoint1, const FVector2D& previousObstaclePointDir, TArray<ORCALine>& outORCALines)
{
	const FVector2D relativeLocation0 = obstaclePoint0.m_point - params.m_sourceEntityLocation;
	const FVector2D relativeLocation1 = obstaclePoint1.m_point - params.m_sourceEntityLocation;

	// Check if the velocity obstacle of the obstacle is already covered by existing ORCA lines.
	for (int32 i = 0; i < outORCALines.Num(); ++i)
	{
		const float determinant0 = ArgusMath::Determinant((params.m_inverseObstaclePredictionTime * relativeLocation0) - outORCALines[i].m_point, outORCALines[i].m_direction);
		const float determinant1 = ArgusMath::Determinant((params.m_inverseObstaclePredictionTime * relativeLocation1) - outORCALines[i].m_point, outORCALines[i].m_direction);
		const float scaledRadius = params.m_inverseObstaclePredictionTime * params.m_entityRadius;
		const bool point0Check = (determinant0 - scaledRadius) >= -ArgusECSConstants::k_avoidanceEpsilonValue;
		const bool point1Check = (determinant1 - scaledRadius) >= -ArgusECSConstants::k_avoidanceEpsilonValue;

		if (point0Check && point1Check)
		{
			return;
		}
	}

	const float squaredDistance0 = relativeLocation0.SquaredLength();
	const float squaredDistance1 = relativeLocation1.SquaredLength();
	const float radiusSquared = FMath::Square(params.m_entityRadius);
	const FVector2D obstacleVector = obstaclePoint1.m_point - obstaclePoint0.m_point;
	const float sValue = obstacleVector.Dot(-relativeLocation0) / obstacleVector.SquaredLength();
	const float squaredDistanceLine = (-relativeLocation0 - (sValue * obstacleVector)).SquaredLength();

	ORCALine line;

	// Collision with left vertex, Ignore if non convex.
	if (sValue < 0.0f && squaredDistance0 <= radiusSquared)
	{
		if (obstaclePoint0.m_isConvex)
		{
			line.m_point = FVector2D::ZeroVector;
			line.m_direction = FVector2D((-relativeLocation0).Y, relativeLocation0.X).GetSafeNormal();
			outORCALines.Add(line);
			return;
		}
	}

	// Collision with right vertex, Ignore if non convex or if it will be taken care of by neighboring obstacle
	if (sValue > 1.0f && squaredDistance1 <= radiusSquared)
	{
		if (obstaclePoint1.m_isConvex && ArgusMath::Determinant(relativeLocation1, obstaclePoint1.m_direction) >= 0.0f)
		{
			line.m_point = FVector2D::ZeroVector;
			line.m_direction = FVector2D((-relativeLocation1).Y, relativeLocation1.X).GetSafeNormal();
			outORCALines.Add(line);
			return;
		}
	}

	// Collision with obstacle segment
	if (sValue >= 0.0f && sValue <= 1.0f && squaredDistanceLine <= radiusSquared)
	{
		line.m_point = FVector2D::ZeroVector;
		line.m_direction = -obstaclePoint0.m_direction;
		outORCALines.Add(line);
		return;
	}

	// No collision. Compute legs. When obliquely viewed, both legs can come
	// from a single vertex. Legs extend cut-off line when nonconvex vertex.
	FVector2D leftLegDirection;
	FVector2D rightLegDirection;

	if (sValue < 0.0f && squaredDistanceLine <= radiusSquared)
	{
		if (!obstaclePoint0.m_isConvex)
		{
			return;
		}

		obstaclePoint1 = obstaclePoint0;

		const float leg0 = FMath::Sqrt(squaredDistance0 - radiusSquared);
		leftLegDirection = FVector2D
		(
			(relativeLocation0.X * leg0) - (relativeLocation0.Y * params.m_entityRadius),
			(relativeLocation0.X * params.m_entityRadius) + (relativeLocation0.Y * leg0)
		) / squaredDistance0;
		rightLegDirection = FVector2D
		(
			(relativeLocation0.X * leg0) + (relativeLocation0.Y * params.m_entityRadius),
			(-relativeLocation0.X * params.m_entityRadius) + (relativeLocation0.Y * leg0)
		) / squaredDistance0;
	}
	else if (sValue > 1.0f && squaredDistanceLine <= radiusSquared)
	{
		if (!obstaclePoint1.m_isConvex)
		{
			return;
		}

		obstaclePoint0 = obstaclePoint1;

		const float leg1 = FMath::Sqrt(squaredDistance1 - radiusSquared);
		leftLegDirection = FVector2D
		(
			(relativeLocation1.X * leg1) - (relativeLocation1.Y * params.m_entityRadius),
			(relativeLocation1.X * params.m_entityRadius) + (relativeLocation1.Y * leg1)
		) / squaredDistance1;
		rightLegDirection = FVector2D
		(
			(relativeLocation1.X * leg1) + (relativeLocation1.Y * params.m_entityRadius),
			(-relativeLocation1.X * params.m_entityRadius) + (relativeLocation1.Y * leg1)
		) / squaredDistance1;
	}
	else
	{
		if (obstaclePoint0.m_isConvex)
		{
			const float leg0 = FMath::Sqrt(squaredDistance0 - radiusSquared);
			leftLegDirection = FVector2D
			(
				(relativeLocation0.X * leg0) - (relativeLocation0.Y * params.m_entityRadius),
				(relativeLocation0.X * params.m_entityRadius) + (relativeLocation0.Y * leg0)
			) / squaredDistance0;
		}
		else
		{
			// Left vertex non-convex; left leg extends cut-off line.
			leftLegDirection = -obstaclePoint0.m_direction;
		}

		if (obstaclePoint1.m_isConvex)
		{
			const float leg1 = FMath::Sqrt(squaredDistance1 - radiusSquared);
			rightLegDirection = FVector2D
			(
				(relativeLocation1.X * leg1) + (relativeLocation1.Y * params.m_entityRadius),
				(-relativeLocation1.X * params.m_entityRadius) + (relativeLocation1.Y * leg1)
			) / squaredDistance1;
		}
		else
		{
			// Right vertex non-convex; right leg extends cut-off line.
			rightLegDirection = obstaclePoint0.m_direction;
		}
	}

	bool isLeftLegForeign = false;
	bool isRightLegForeign = false;

	if (obstaclePoint0.m_isConvex && ArgusMath::Determinant(leftLegDirection, -previousObstaclePointDir) >= 0.0f)
	{
		// Left leg points into obstacle
		leftLegDirection = -previousObstaclePointDir;
		isLeftLegForeign = true;
	}

	if (obstaclePoint1.m_isConvex && ArgusMath::Determinant(rightLegDirection, obstaclePoint1.m_direction) <= 0.0f)
	{
		// Right leg points into obstacle
		rightLegDirection = obstaclePoint1.m_direction;
		isRightLegForeign = true;
	}

	// Compute cutoff centers
	const FVector2D leftCutoff = params.m_inverseObstaclePredictionTime * (obstaclePoint0.m_point - params.m_sourceEntityLocation);
	const FVector2D rightCutoff = params.m_inverseObstaclePredictionTime * (obstaclePoint1.m_point - params.m_sourceEntityLocation);
	const FVector2D cutoffVector = rightCutoff - leftCutoff;

	// Project current velocity onto velocity obstacle
	
	// Check if current velocity is projected on cutoff circles
	const bool areObstaclesEqual =	ArgusMath::IsNearlyEqual(obstaclePoint0.m_point, obstaclePoint1.m_point) &&
									ArgusMath::IsNearlyEqual(obstaclePoint0.m_direction, obstaclePoint1.m_direction) &&
									obstaclePoint0.m_isConvex == obstaclePoint1.m_isConvex;
	const float tValue = areObstaclesEqual ? 0.5f : (params.m_sourceEntityVelocity - leftCutoff).Dot(cutoffVector) / cutoffVector.SquaredLength();
	const float tLeft = (params.m_sourceEntityVelocity - leftCutoff).Dot(leftLegDirection);
	const float tRight = (params.m_sourceEntityVelocity - rightCutoff).Dot(rightLegDirection);

	if ((tValue < 0.0f && tLeft < 0.0f) || (areObstaclesEqual && tLeft < 0.0f && tRight < 0.0f))
	{
		// Project onto left cutoff circle
		const FVector2D unitW = (params.m_sourceEntityVelocity - leftCutoff).GetSafeNormal();
		line.m_direction = FVector2D(unitW.Y, -unitW.X);
		line.m_point = leftCutoff + (params.m_entityRadius * params.m_inverseObstaclePredictionTime * unitW);
		outORCALines.Add(line);
		return;
	}

	if (tValue > 1.0f && tRight < 0.0f)
	{
		// Project onto right cutoff circle
		const FVector2D unitW = (params.m_sourceEntityVelocity - rightCutoff).GetSafeNormal();
		line.m_direction = FVector2D(unitW.Y, -unitW.X);
		line.m_point = rightCutoff + (params.m_entityRadius * params.m_inverseObstaclePredictionTime * unitW);
		outORCALines.Add(line);
		return;
	}

	// Project on left leg, right leg, or cut - off line, whichever is closest to velocity
	const float squaredDistanceCutoff = (tValue < 0.0f || tValue > 1.0f || areObstaclesEqual) ? 
		std::numeric_limits<float>::infinity() : (params.m_sourceEntityVelocity - (leftCutoff + (tValue * cutoffVector))).SquaredLength() * ArgusECSConstants::k_avoidanceObstacleCutoffBias;

	const float squaredDistanceLeft = tLeft < 0.0f ?
		std::numeric_limits<float>::infinity() : (params.m_sourceEntityVelocity - (leftCutoff + (tLeft * leftLegDirection))).SquaredLength();

	const float squaredDistanceRight= tRight < 0.0f ?
		std::numeric_limits<float>::infinity() : (params.m_sourceEntityVelocity - (rightCutoff + (tRight * rightLegDirection))).SquaredLength();

	if (squaredDistanceCutoff <= squaredDistanceLeft && squaredDistanceCutoff <= squaredDistanceRight)
	{
		// Project on cutoff line
		line.m_direction = -obstaclePoint0.m_direction;
		line.m_point = leftCutoff + (params.m_entityRadius * params.m_inverseObstaclePredictionTime * FVector2D(-line.m_direction.Y, line.m_direction.X));
		outORCALines.Add(line);
		return;
	}

	if (squaredDistanceLeft <= squaredDistanceRight)
	{
		if (isLeftLegForeign)
		{
			return;
		}

		line.m_direction = leftLegDirection;
		line.m_point = leftCutoff + (params.m_entityRadius * params.m_inverseObstaclePredictionTime * FVector2D(-line.m_direction.Y, line.m_direction.X));
		outORCALines.Add(line);
		return;
	}

	if (isRightLegForeign)
	{
		return;
	}

	line.m_direction = -rightLegDirection;
	line.m_point = rightCutoff + (params.m_entityRadius * params.m_inverseObstaclePredictionTime * FVector2D(-line.m_direction.Y, line.m_direction.X));
	outORCALines.Add(line);
}

#if !UE_BUILD_SHIPPING
void AvoidanceSystems::DrawORCADebugLines(UWorld* worldPointer, const CreateEntityORCALinesParams& params, const TArray<ORCALine>& orcaLines, bool areObstacleLines, int32 startingLine)
{
	if (!worldPointer)
	{
		return;
	}

	const FVector relativeVelocityBasisTranslation = FVector(ArgusMath::ToUnrealVector2(params.m_sourceEntityLocation), 0.0f);
	const FQuat relativeVelocityBasisRotation = FRotationMatrix::MakeFromXZ(FVector::ForwardVector, FVector::UpVector).ToQuat();
	const FTransform basisTransform = FTransform(relativeVelocityBasisRotation, relativeVelocityBasisTranslation);

	const FColor debugColor = areObstacleLines ? FColor::Purple : FColor::Cyan;

	for (int32 i = startingLine; i < orcaLines.Num(); ++i)
	{
		const FVector worldspacePoint = basisTransform.TransformPosition(FVector(ArgusMath::ToUnrealVector2(orcaLines[i].m_point), 0.0f));
		const FVector worldspaceDirection = basisTransform.TransformVector(FVector(ArgusMath::ToUnrealVector2(orcaLines[i].m_direction), 0.0f));
		const FVector worldspaceOrthogonalDirectionScaled = worldspaceDirection.Cross(FVector::UpVector) * 1000.0f;

		DrawDebugSphere(worldPointer, worldspacePoint, 10.0f, 10u, debugColor, false, -1.0f, 0u, ArgusECSConstants::k_debugDrawLineWidth);
		DrawDebugLine(worldPointer, worldspacePoint, worldspacePoint + (worldspaceDirection * 100.0f), FColor::Red, false, -1.0f, 0u, ArgusECSConstants::k_debugDrawLineWidth);
		DrawDebugLine(worldPointer, worldspacePoint, worldspacePoint + (worldspaceDirection * -100.0f), FColor::Green, false, -1.0f, 0u, ArgusECSConstants::k_debugDrawLineWidth);
		DrawDebugLine(worldPointer, worldspacePoint - worldspaceOrthogonalDirectionScaled, worldspacePoint + worldspaceOrthogonalDirectionScaled, debugColor, false, -1.0f, 0u, ArgusECSConstants::k_debugDrawLineWidth);
	
		if (orcaLines[i].m_instigatingEntityId != ArgusECSConstants::k_maxEntities)
		{
			DrawDebugString(worldPointer, worldspacePoint, FString::Printf(TEXT("%d"), orcaLines[i].m_instigatingEntityId), nullptr, debugColor, 0.0f, true, 1.0f);
		}
	}
}
#endif //!UE_BUILD_SHIPPING

#pragma endregion
