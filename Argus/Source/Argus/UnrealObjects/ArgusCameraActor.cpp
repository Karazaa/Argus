// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "ArgusCameraActor.h"
#include "ArgusIterators.h"
#include "ArgusLogging.h"
#include "ArgusMath.h"
#include "Camera/CameraComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "Misc/Optional.h"
#include "Systems/FogOfWarSystems.h"
#include "Systems/WorldCellSystems.h"

#if !UE_BUILD_SHIPPING
#include "ArgusCVars.h"
#include "ArgusDebugDrawHelpers.h"
#endif // !UE_BUILD_SHIPPING

uint8 AArgusCameraActor::s_numWidgetPanningBlockers = 0u;
FVector AArgusCameraActor::s_moveUpDir = FVector::UpVector;
FVector AArgusCameraActor::s_moveRightDir = FVector::RightVector;

void AArgusCameraActor::IncrementPanningBlockers()
{
	s_numWidgetPanningBlockers++;
}

void AArgusCameraActor::DecrementPanningBlockers()
{
	s_numWidgetPanningBlockers--;
}

AArgusCameraActor::AArgusCameraActor()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<UCameraComponent>(FName("CameraComponent")));

	s_numWidgetPanningBlockers = 0u;
	s_moveUpDir = FVector::UpVector;
	s_moveRightDir = FVector::RightVector;

	m_zoomRange = TRange<float>(m_minZoomDistanceToGround, m_maxZoomDistanceToGround);
	m_zeroToOne = TRange<float>(0.0f, 1.0f);
}

void AArgusCameraActor::ForceSetCameraLocationWithoutZoom(const FVector& location, bool resetZoomSmoothing)
{
	m_cameraLocationWithoutZoom = location;
	m_currentVerticalVelocity.ResetZero();
	m_currentHorizontalVelocity.ResetZero();
	if (resetZoomSmoothing)
	{
		m_currentZoomTranslationAmount.ResetZero();
	}
	
	SetActorLocation(location);
	TraceToGround(m_lastHitResult);
}

void AArgusCameraActor::FocusOnArgusEntity(ArgusEntity entity)
{
	if (!entity)
	{
		return;
	}

	const TransformComponent* transformComponent = entity.GetComponent<TransformComponent>();
	if (!transformComponent)
	{
		return;
	}

	FVector locationToJumpTo = transformComponent->m_location;
	locationToJumpTo.Z = m_cameraLocationWithoutZoom.Z;
	locationToJumpTo -= s_moveUpDir * m_currentOffsetRadius;

	ForceSetCameraLocationWithoutZoom(locationToJumpTo, false);
}

void AArgusCameraActor::UpdateCamera(const UpdateCameraPanningParameters& cameraParameters, float deltaTime, ETeam playerTeam)
{
	ARGUS_TRACE(AArgusCameraActor::UpdateCamera);

	SpatialPartitioningComponent* spatialPartitioningComponent = ArgusEntity::GetSingletonEntity().GetComponent<SpatialPartitioningComponent>();
	ARGUS_RETURN_ON_NULL(spatialPartitioningComponent, ArgusUnrealObjectsLog);
	WorldCellManagementComponent* worldCellManagementComponent = ArgusEntity::GetSingletonEntity().GetComponent<WorldCellManagementComponent>();
	ARGUS_RETURN_ON_NULL(worldCellManagementComponent, ArgusUnrealObjectsLog);

	UpdateCameraOrbitInternal(deltaTime);
	UpdateCameraPanning(cameraParameters, deltaTime);
	UpdateCameraZoomInternal(deltaTime);

	CameraFrustrumEdges cameraFrustrumEdges;
	PopulateCameraFrustrumEdges(cameraFrustrumEdges);

	const FVector groundPlaneLocation = FVector::ZeroVector;
	const FVector flyingPlaneLocation = FVector(0.0f, 0.0f, spatialPartitioningComponent->m_flyingPlaneHeight);
	TArray<FVector, TInlineAllocator<4>> groundIntersectionPolygon;
	TArray<FVector, TInlineAllocator<4>> flyingIntersectionPolygon;

	IntersectCameraFrustrumEdgesWithPlane(groundPlaneLocation, FVector::UpVector, cameraFrustrumEdges, groundIntersectionPolygon);
	IntersectCameraFrustrumEdgesWithPlane(flyingPlaneLocation, FVector::UpVector, cameraFrustrumEdges, flyingIntersectionPolygon);

#if !UE_BUILD_SHIPPING
	if (ArgusCVars::CVarShowCameraFrustrumDebug.GetValueOnGameThread())
	{
		if (UWorld* worldPointer = GetWorld())
		{
			ArgusDebugDrawHelpers::DrawDebugPolygon(worldPointer, groundIntersectionPolygon, FColor::Orange);
			ArgusDebugDrawHelpers::DrawDebugPolygon(worldPointer, flyingIntersectionPolygon, FColor::Yellow);
		}
	}
#endif // !UE_BUILD_SHIPPING

	WorldCellSystems::GetWorldCellIndicesForPolygonAABB(groundIntersectionPolygon, worldCellManagementComponent->m_cellsOverlappedByCameraFrustrum);
	for (int32 i = 0; i < worldCellManagementComponent->m_cellsOverlappedByCameraFrustrum.Num(); ++i)
	{
		if (!worldCellManagementComponent->m_loadedCellSublevels.Contains(worldCellManagementComponent->m_cellsOverlappedByCameraFrustrum[i]))
		{
			WorldCellSystems::AsyncPreloadWorldCellRecord(GetWorld(), worldCellManagementComponent->m_cellsOverlappedByCameraFrustrum[i]);
		}
	}

	UpdateEntitiesInViewFrustrum(playerTeam, groundIntersectionPolygon, flyingIntersectionPolygon);
	AsyncTraceToGround();

	m_zoomInputThisFrame = 0.0f;
	m_orbitInputThisFrame = 0.0f;
}

void AArgusCameraActor::UpdateCameraOrbit(const float inputOrbitValue)
{
	m_orbitInputThisFrame += inputOrbitValue;
}

void AArgusCameraActor::UpdateCameraZoom(const float inputZoomValue)
{
	m_zoomInputThisFrame += inputZoomValue;
}

void AArgusCameraActor::BeginPlay()
{
	Super::BeginPlay();
	m_groundTraceDelegate.BindUObject(this, &AArgusCameraActor::OnTraceComplete);
	m_currentVerticalVelocity = ArgusMath::ExponentialDecaySmoother<float>(m_verticalVelocitySmoothingDecayConstant);
	m_currentHorizontalVelocity = ArgusMath::ExponentialDecaySmoother<float>(m_horizontalVelocitySmoothingDecayConstant);
	m_currentZoomTranslationAmount = ArgusMath::ExponentialDecaySmoother<float>(m_zoomLocationSmoothingDecayConstant);
	m_currentOrbitThetaAmount = ArgusMath::ExponentialDecaySmoother<float>(UE_PI, m_orbitThetaSmoothingDecayConstant, 1.0f);

	ForceSetCameraLocationWithoutZoom(GetActorLocation());

	if (m_lastHitResult)
	{
		const FVector2D hitLocation2D = FVector2D(m_lastHitResult.GetValue().Location);
		const FVector2D cameraLocation2D = FVector2D(m_cameraLocationWithoutZoom);
		const FVector2D unitCircleLocation = ArgusMath::ToCartesianVector2((cameraLocation2D - hitLocation2D).GetSafeNormal());
		const float arcsine = FMath::Asin(unitCircleLocation.Y);
		const float arccosine = FMath::Acos(unitCircleLocation.X);
		if (arcsine >= 0.0f)
		{
			m_currentOrbitThetaAmount.Reset(arccosine);
		}
		else if (arccosine < UE_HALF_PI)
		{
			m_currentOrbitThetaAmount.Reset(UE_TWO_PI + arcsine);
		}
		else
		{
			m_currentOrbitThetaAmount.Reset(UE_PI - arcsine);
		}
	}
	else
	{
		m_currentOrbitThetaAmount.Reset(UE_PI);
	}
	m_targetOrbitTheta = m_currentOrbitThetaAmount.GetValue();
}

void AArgusCameraActor::UpdateCameraOrbitInternal(const float deltaTime)
{
	ARGUS_TRACE(AArgusCameraActor::UpdateCameraOrbitInternal);

	if (!m_lastHitResult)
	{
		return;
	}

	// Set camera location without zoom
	const FVector2D hitResultLocation = FVector2D(m_lastHitResult.GetValue().Location);
	m_currentOffsetRadius = FVector2D::Distance(hitResultLocation, FVector2D(m_cameraLocationWithoutZoom));
	float thetaChangeThisFrame = m_orbitInputThisFrame * m_desiredOrbitVelocity * deltaTime;
	if (m_shouldInvertOrbitDirection)
	{
		thetaChangeThisFrame = -thetaChangeThisFrame;
	}
	m_targetOrbitTheta += thetaChangeThisFrame;
	m_currentOrbitThetaAmount.SmoothChase(m_targetOrbitTheta, deltaTime);

	FVector2D updatedLocation = FVector2D();
	const float currentOrbitTheta = m_currentOrbitThetaAmount.GetValue();
	updatedLocation.X = FMath::Cos(currentOrbitTheta);
	updatedLocation.Y = FMath::Sin(currentOrbitTheta);
	updatedLocation = ArgusMath::ToUnrealVector2(updatedLocation);

	s_moveUpDir = FVector(-updatedLocation, 0.0f);

	updatedLocation *= m_currentOffsetRadius;
	m_cameraLocationWithoutZoom.X = hitResultLocation.X + updatedLocation.X;
	m_cameraLocationWithoutZoom.Y = hitResultLocation.Y + updatedLocation.Y;

	// Counter rotate camera actor.
	const FVector forwardVector = m_lastHitResult.GetValue().Location - m_cameraLocationWithoutZoom;
	const FVector rightVector = -forwardVector.Cross(FVector::UpVector);
	SetActorRotation(FRotationMatrix::MakeFromXY(forwardVector, rightVector).ToQuat());

	s_moveRightDir = rightVector.GetSafeNormal();
}

void AArgusCameraActor::UpdateCameraPanning(const UpdateCameraPanningParameters& cameraParameters, const float deltaTime)
{
	ARGUS_TRACE(AArgusCameraActor::UpdateCameraPanning);

	if (!cameraParameters.m_screenSpaceMouseLocation || !cameraParameters.m_screenSpaceXYBounds)
	{
		return;
	}

	const float paddingAmountX = cameraParameters.m_screenSpaceXYBounds->X * m_horizontalScreenMovePaddingProportion;
	const float paddingAmountY = cameraParameters.m_screenSpaceXYBounds->Y * m_verticalScreenMovePaddingProportion;
	float desiredVerticalVelocity = 0.0f;
	float desiredHorizontalVelocity = 0.0f;

	FVector translation = FVector::ZeroVector;
	const float scaledDesiredVerticalVelocity = FMath::Lerp(m_minimumDesiredVerticalVelocity, m_maximumDesiredVerticalVelocity, m_zoomLevelInterpolant);
	const float scaledDesiredHorizontalVelocity = FMath::Lerp(m_minimumDesiredHorizontalVelocity, m_maximumDesiredHorizontalVelocity, m_zoomLevelInterpolant);
	const float minVerticalVelocityBondaryModifier = 1.0f - m_verticalVelocityBoundaryModifier;
	const float maxVerticalVelocityBondaryModifier = 1.0f + m_verticalVelocityBoundaryModifier;
	const float minHorizontalVelocityBondaryModifier = 1.0f - m_horizontalVelocityBoundaryModifier;
	const float maxHorizontalVelocityBondaryModifier = 1.0f + m_horizontalVelocityBoundaryModifier;

	float verticalModification = 1.0f;
	if (!IsPanningBlocked())
	{
		// UP
		if (cameraParameters.m_screenSpaceMouseLocation->Y < paddingAmountY)
		{
			desiredVerticalVelocity = scaledDesiredVerticalVelocity;
			const float interpolator = 1.0f - ArgusMath::SafeDivide(cameraParameters.m_screenSpaceMouseLocation->Y, paddingAmountY);
			verticalModification = FMath::Lerp(minVerticalVelocityBondaryModifier, maxVerticalVelocityBondaryModifier, interpolator);
		}
		// DOWN
		else if (cameraParameters.m_screenSpaceMouseLocation->Y > (cameraParameters.m_screenSpaceXYBounds->Y - paddingAmountY))
		{
			desiredVerticalVelocity = -scaledDesiredVerticalVelocity;
			const float interpolator = ArgusMath::SafeDivide(cameraParameters.m_screenSpaceMouseLocation->Y - (cameraParameters.m_screenSpaceXYBounds->Y - paddingAmountY), paddingAmountY);
			verticalModification = FMath::Lerp(minVerticalVelocityBondaryModifier, maxVerticalVelocityBondaryModifier, interpolator);
		}
	}
	desiredVerticalVelocity *= verticalModification;
	m_currentVerticalVelocity.SmoothChase(desiredVerticalVelocity, deltaTime);
	translation += s_moveUpDir * (m_currentVerticalVelocity.GetValue() * deltaTime);

	float horizontalModification = 1.0f;
	if (!IsPanningBlocked())
	{
		// LEFT
		if (cameraParameters.m_screenSpaceMouseLocation->X < paddingAmountX)
		{
			desiredHorizontalVelocity = -scaledDesiredHorizontalVelocity;
			const float interpolator = 1.0f - ArgusMath::SafeDivide(cameraParameters.m_screenSpaceMouseLocation->X, paddingAmountX);
			horizontalModification = FMath::Lerp(minHorizontalVelocityBondaryModifier, maxHorizontalVelocityBondaryModifier, interpolator);
		}
		// RIGHT
		else if (cameraParameters.m_screenSpaceMouseLocation->X > (cameraParameters.m_screenSpaceXYBounds->X - paddingAmountX))
		{
			desiredHorizontalVelocity = scaledDesiredHorizontalVelocity;
			const float interpolator = ArgusMath::SafeDivide(cameraParameters.m_screenSpaceMouseLocation->X - (cameraParameters.m_screenSpaceXYBounds->X - paddingAmountX), paddingAmountX);
			horizontalModification = FMath::Lerp(minHorizontalVelocityBondaryModifier, maxHorizontalVelocityBondaryModifier, interpolator);
		}
	}
	desiredHorizontalVelocity *= horizontalModification;
	m_currentHorizontalVelocity.SmoothChase(desiredHorizontalVelocity, deltaTime);
	translation += s_moveRightDir * (m_currentHorizontalVelocity.GetValue() * deltaTime);

	m_cameraLocationWithoutZoom += translation;
}

void AArgusCameraActor::UpdateCameraZoomInternal(const float deltaTime)
{
	ARGUS_TRACE(AArgusCameraActor::UpdateCameraZoomInternal);

	UWorld* world = GetWorld();
	ARGUS_RETURN_ON_NULL(world, ArgusUnrealObjectsLog);

	float proposedZoomUpdateThisFrame = 0.0f;
	const FVector forwardVector = GetActorForwardVector();
	FVector proposedLocation = m_cameraLocationWithoutZoom + (m_targetZoomTranslationAmount * forwardVector);
	if (!FMath::IsNearlyZero(FMath::Sign(m_zoomInputThisFrame)))
	{
		proposedZoomUpdateThisFrame = m_zoomInputThisFrame * m_desiredZoomVelocity * deltaTime;
	}

	if (m_lastHitResult)
	{
		const float distanceUpdateThisFrame = -proposedZoomUpdateThisFrame;
		m_zoomLevelInterpolant = FMath::GetMappedRangeValueClamped(m_zoomRange, m_zeroToOne, m_lastHitResult.GetValue().Distance);

		// Camera is too close to terrain
		if ((distanceUpdateThisFrame + m_lastHitResult.GetValue().Distance) < m_minZoomDistanceToGround)
		{
			proposedLocation = m_lastHitResult.GetValue().Location + (-forwardVector * m_minZoomDistanceToGround);
			m_targetZoomTranslationAmount = FVector::Dist(proposedLocation, m_cameraLocationWithoutZoom);
		}
		// Camera is too far from terrain
		else if ((distanceUpdateThisFrame + m_lastHitResult.GetValue().Distance) > m_maxZoomDistanceToGround)
		{
			proposedLocation = m_lastHitResult.GetValue().Location + (-forwardVector * m_maxZoomDistanceToGround);
			m_targetZoomTranslationAmount = -FVector::Dist(proposedLocation, m_cameraLocationWithoutZoom);
		}
		// Camera is neither too far nor too close to terrain
		else
		{
			m_targetZoomTranslationAmount += proposedZoomUpdateThisFrame;
			proposedLocation = m_cameraLocationWithoutZoom + (m_targetZoomTranslationAmount * forwardVector);
		}
	}
	// Camera can't find any terrain
	else
	{
		m_targetZoomTranslationAmount += proposedZoomUpdateThisFrame;
		proposedLocation = m_cameraLocationWithoutZoom + (m_targetZoomTranslationAmount * forwardVector);
	}

	m_currentZoomTranslationAmount.SmoothChase(m_targetZoomTranslationAmount, deltaTime);
	SetActorLocation(m_cameraLocationWithoutZoom + (m_currentZoomTranslationAmount.GetValue() * forwardVector));
}

void AArgusCameraActor::UpdateEntitiesInViewFrustrum(ETeam playerTeam,  const TArray<FVector, TInlineAllocator<4>>& groundIntersectionPolygon, const TArray<FVector, TInlineAllocator<4>>& flyingIntersectionPolygon)
{
	ARGUS_TRACE(AArgusCameraActor::UpdateEntitiesInViewFrustrum);

	SpatialPartitioningComponent* spatialPartitioningComponent = ArgusEntity::GetSingletonEntity().GetComponent<SpatialPartitioningComponent>();
	ARGUS_RETURN_ON_NULL(spatialPartitioningComponent, ArgusUnrealObjectsLog);

	ArgusIterators::IterateEntities([](ArgusEntity entity)
	{
		LODComponent* lodComponent = entity.GetComponent<LODComponent>();
		if (!lodComponent)
		{
			return;
		}

		lodComponent->PreInViewFrustrumUpdate();
		if (const ArgusDecalComponent* decalComponent = entity.GetComponent<ArgusDecalComponent>())
		{
			lodComponent->m_bIsInViewFrustrum = true;
		}
	});

	QueryEntitiesInFrustrum(groundIntersectionPolygon, spatialPartitioningComponent->m_argusEntityKDTree, playerTeam);
	QueryEntitiesInFrustrum(flyingIntersectionPolygon, spatialPartitioningComponent->m_flyingArgusEntityKDTree, playerTeam);
}

void AArgusCameraActor::PopulateCameraFrustrumEdges(CameraFrustrumEdges& frustrumEdgesToPopulate) const
{
	ARGUS_TRACE(AArgusCameraActor::PopulateCameraFrustrumEdges);

	UCameraComponent* cameraComponent = GetComponentByClass<UCameraComponent>();
	ARGUS_RETURN_ON_NULL(cameraComponent, ArgusUnrealObjectsLog);

	FMinimalViewInfo viewInfo;
	cameraComponent->GetCameraView(0.0f, viewInfo);

	const float nearClipPlaneDistance = GNearClippingPlane;
	const float farClipPlaneDistance = AArgusCameraActor::k_cameraTraceLength;
	const float fieldOfView = FMath::DegreesToRadians(viewInfo.FOV);
	const float aspectRatio = viewInfo.AspectRatio;
	const FVector cameraPosition = ArgusMath::ToCartesianVector(GetActorLocation());
	const FVector cameraViewDirection = ArgusMath::ToCartesianVector(GetActorForwardVector());
	const FVector cameraUpDirection = ArgusMath::ToCartesianVector(GetActorUpVector());
	const FVector cameraRightDirection = ArgusMath::ToCartesianVector(GetActorRightVector());

	const float tangentFOV = 2.0f * FMath::Tan(fieldOfView * 0.5f);
	const float nearPlaneHeight = tangentFOV * nearClipPlaneDistance;
	const float nearPlaneWidth = nearPlaneHeight * aspectRatio;
	const float farPlaneHeight = tangentFOV * farClipPlaneDistance;
	const float farPlaneWidth = farPlaneHeight * aspectRatio;

	const FVector centerOfNearPlane = cameraPosition + (cameraViewDirection * nearClipPlaneDistance);
	const FVector centerOfFarPlane = cameraPosition + (cameraViewDirection * farClipPlaneDistance);

	const FVector nearUpOffset = cameraUpDirection * (nearPlaneHeight * 0.5f);
	const FVector nearRightOffset = cameraRightDirection * (nearPlaneWidth * 0.5f);
	const FVector farUpOffset = cameraUpDirection * (farPlaneHeight * 0.5f);
	const FVector farRightOffset = cameraRightDirection * (farPlaneWidth * 0.5f);

	frustrumEdgesToPopulate.m_topLeftLocation = ArgusMath::ToUnrealVector(centerOfNearPlane + nearUpOffset - nearRightOffset);
	frustrumEdgesToPopulate.m_topRightLocation = ArgusMath::ToUnrealVector(centerOfNearPlane + nearUpOffset + nearRightOffset);
	frustrumEdgesToPopulate.m_bottomLeftLocation = ArgusMath::ToUnrealVector(centerOfNearPlane - nearUpOffset - nearRightOffset);
	frustrumEdgesToPopulate.m_bottomRightLocation = ArgusMath::ToUnrealVector(centerOfNearPlane - nearUpOffset + nearRightOffset);
	frustrumEdgesToPopulate.m_topLeftDirection = (ArgusMath::ToUnrealVector(centerOfFarPlane + farUpOffset - farRightOffset) - frustrumEdgesToPopulate.m_topLeftLocation).GetSafeNormal();
	frustrumEdgesToPopulate.m_topRightDirection = (ArgusMath::ToUnrealVector(centerOfFarPlane + farUpOffset + farRightOffset) - frustrumEdgesToPopulate.m_topRightLocation).GetSafeNormal();
	frustrumEdgesToPopulate.m_bottomLeftDirection = (ArgusMath::ToUnrealVector(centerOfFarPlane - farUpOffset - farRightOffset) - frustrumEdgesToPopulate.m_bottomLeftLocation).GetSafeNormal();
	frustrumEdgesToPopulate.m_bottomRightDirection = (ArgusMath::ToUnrealVector(centerOfFarPlane - farUpOffset + farRightOffset) - frustrumEdgesToPopulate.m_bottomRightLocation).GetSafeNormal();
}

bool AArgusCameraActor::IntersectCameraFrustrumEdgesWithPlane(const FVector& planeLocation, const FVector& planeNormal, const CameraFrustrumEdges& cameraFrustrumEdges, TArray<FVector, TInlineAllocator<4>>& outIntersectionPolygon) const
{
	outIntersectionPolygon.SetNum(4);

	if (!ArgusMath::GetRayToPlaneIntersection(cameraFrustrumEdges.m_topLeftLocation, cameraFrustrumEdges.m_topLeftDirection, planeLocation, planeNormal, outIntersectionPolygon[0]) ||
		!ArgusMath::GetRayToPlaneIntersection(cameraFrustrumEdges.m_topRightLocation, cameraFrustrumEdges.m_topRightDirection, planeLocation, planeNormal, outIntersectionPolygon[1]) ||
		!ArgusMath::GetRayToPlaneIntersection(cameraFrustrumEdges.m_bottomRightLocation, cameraFrustrumEdges.m_bottomRightDirection, planeLocation, planeNormal, outIntersectionPolygon[2]) ||
		!ArgusMath::GetRayToPlaneIntersection(cameraFrustrumEdges.m_bottomLeftLocation, cameraFrustrumEdges.m_bottomLeftDirection, planeLocation, planeNormal, outIntersectionPolygon[3]))
	{
		return false;
	}

	return true;
}

void AArgusCameraActor::QueryEntitiesInFrustrum(const TArray<FVector, TInlineAllocator<4>>& intersectionPolygon, ArgusEntityKDTree& entityKDTree, ETeam playerTeam) const
{
	ARGUS_TRACE(AArgusCameraActor::QueryEntitiesInFrustrum);

	TArray<uint16> entityIdsWithinBounds;
	entityKDTree.FindArgusEntityIdsWithinConvexPoly(entityIdsWithinBounds, intersectionPolygon);

	for (int32 i = 0; i < entityIdsWithinBounds.Num(); ++i)
	{
		ArgusEntity entityInFrustrum = ArgusEntity::RetrieveEntity(entityIdsWithinBounds[i]);
		if (!entityInFrustrum)
		{
			continue;
		}

		LODComponent* lodComponent = entityInFrustrum.GetComponent<LODComponent>();
		if (!lodComponent)
		{
			continue;
		}

		if (const IdentityComponent* identityComponent = entityInFrustrum.GetComponent<IdentityComponent>())
		{
			if (!identityComponent->IsSeenBy(playerTeam) && 
				(!(!entityInFrustrum.IsMoveable() && entityInFrustrum.IsAlive() && identityComponent->WasEverSeenBy(playerTeam))) && 
				FogOfWarSystems::IsFogOfWarVisible())
			{
				continue;
			}
		}

		lodComponent->m_bIsInViewFrustrum = true;
	}
}

void AArgusCameraActor::PopulateTraceStartAndEnd(FVector& outTraceStart, FVector& outTraceEnd) const
{
	const FVector forwardVector = GetActorForwardVector();
	outTraceStart = m_cameraLocationWithoutZoom + (m_currentZoomTranslationAmount.GetValue() * forwardVector);
	outTraceEnd = outTraceStart + (forwardVector * AArgusCameraActor::k_cameraTraceLength);
}

void AArgusCameraActor::TraceToGround(TOptional<FHitResult>& hitResult)
{
	ARGUS_TRACE(AArgusCameraActor::TraceToGround);
	UWorld* worldPointer = GetWorld();
	ARGUS_RETURN_ON_NULL(worldPointer, ArgusUnrealObjectsLog);

	FVector traceStart, traceEnd;
	PopulateTraceStartAndEnd(traceStart, traceEnd);

	FHitResult underlyingHitResult;
	if (worldPointer->LineTraceSingleByChannel(underlyingHitResult, traceStart, traceEnd, ECC_WorldStatic))
	{
		hitResult = underlyingHitResult;
	}
	else
	{
		hitResult = NullOpt;
	}
}

void AArgusCameraActor::AsyncTraceToGround()
{
	ARGUS_TRACE(AArgusCameraActor::AsyncTraceToGround);
	UWorld* worldPointer = GetWorld();
	ARGUS_RETURN_ON_NULL(worldPointer, ArgusUnrealObjectsLog);

	FVector traceStart, traceEnd;
	PopulateTraceStartAndEnd(traceStart, traceEnd);

	worldPointer->AsyncLineTraceByChannel(EAsyncTraceType::Single, traceStart, traceEnd, ECC_WorldStatic, FCollisionQueryParams::DefaultQueryParam, FCollisionResponseParams::DefaultResponseParam, &m_groundTraceDelegate);
}

void AArgusCameraActor::OnTraceComplete(const FTraceHandle& traceHandle, FTraceDatum& traceData)
{
	for (const FHitResult& hitResult : traceData.OutHits)
	{
		if (hitResult.bBlockingHit)
		{
			m_lastHitResult = hitResult;
			return;
		}
	}
}
