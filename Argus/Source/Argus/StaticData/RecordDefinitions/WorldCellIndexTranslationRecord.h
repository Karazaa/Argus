// Copyright Karazaa. This is a part of an RTS project called Argus.

#pragma once

#include "ArgusStaticRecord.h"
#include "RecordDependencies/CellIndexKey.h"
#include "WorldCellIndexTranslationRecord.generated.h"

class UWorld;

UCLASS(BlueprintType)
class ARGUS_API UWorldCellIndexTranslationRecord : public UArgusStaticRecord
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere)
	TSoftObjectPtr<UWorld> m_worldReference = nullptr;

	UPROPERTY(VisibleAnywhere)
	TMap<FCellIndexKey, uint32> m_cellIndexRecordMapping;
};