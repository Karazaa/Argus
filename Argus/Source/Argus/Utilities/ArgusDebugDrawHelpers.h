// Copyright Karazaa. This is a part of an RTS project called Argus.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING
#include "ArgusECSConstants.h"
#include "DrawDebugHelpers.h"

namespace ArgusDebugDrawHelpers
{
	template <typename World, typename Array>
	void DrawDebugPolygon(World* worldPointer, const Array& polygonPoints, const FColor& color)
	{
		if (!worldPointer)
		{
			return;
		}

		const FVector heightAdjustment = FVector(0.0f, 0.0f, ArgusECSConstants::k_debugDrawHeightAdjustment);
		for (int32 i = 1; i < polygonPoints.Num(); ++i)
		{
			DrawDebugLine(worldPointer, polygonPoints[i - 1] + heightAdjustment, polygonPoints[i] + heightAdjustment, color, false, -1.0f, 0, ArgusECSConstants::k_debugDrawLineWidth);
		}
		DrawDebugLine(worldPointer, polygonPoints.Last() + heightAdjustment, polygonPoints[0] + heightAdjustment, color, false, -1.0f, 0, ArgusECSConstants::k_debugDrawLineWidth);
	}
}
#endif // !UE_BUILD_SHIPPING