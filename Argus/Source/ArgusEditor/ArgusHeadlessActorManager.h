// Copyright Karazaa. This is a part of an RTS project called Argus.

#pragma once

#include "CoreMinimal.h"

class AActor;
class AArgusHeadlessActor;

class ArgusHeadlessActorManager
{
public:
	void Initialize();
	void Teardown();
private:
	void OnLevelActorAdded(AActor* actor);
	void OnDuplicateActorsBegin();
	void OnDuplicateActorsEnd();
	void OnActorsMoved(TArray<AActor*>&) const;

	TArray<TWeakObjectPtr<AArgusHeadlessActor>> m_queuedDuplicatedActors;
	bool m_isDuplicatingActors = false;
};