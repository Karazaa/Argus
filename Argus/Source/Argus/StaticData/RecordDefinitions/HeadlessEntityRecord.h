// Copyright Karazaa. This is a part of an RTS project called Argus.

#pragma once

#include "ArgusStaticRecord.h"
#include "SoftPtrLoadStore.h"
#include "HeadlessEntityRecord.generated.h"

#if WITH_EDITOR
class UWorld;
#endif // WITH_EDITOR

UCLASS(BlueprintType)
class ARGUS_API UHeadlessEntityRecord : public UArgusStaticRecord
{
	GENERATED_BODY()

public:
	static FString GetPackagePath(const FString& assetName);

	UPROPERTY(VisibleAnywhere)
	FVector m_initialLocation = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere)
	float m_initialFacing = 0.0f;

	UPROPERTY(VisibleAnywhere)
	FSoftObjectLoadStore_UArgusEntityTemplate m_entityTemplate;

	void OnAsyncLoaded() const override;
	void ResetSoftPtrLoadStores() override;

#if WITH_EDITOR
private:
	bool UpdateRecord(UWorld* world, const FVector& initialLocation, float initialFacing, const FSoftObjectLoadStore_UArgusEntityTemplate& entityTemplate);
	bool UnregisterSelfFromWorldCell(UWorld* world) const;
	friend class UHeadlessEntityComponent;
#endif // WITH_EDITOR
};
