// Copyright Karazaa. This is a part of an RTS project called Argus.

#include "ArgusHeadlessActorManager.h"
#include "ArgusHeadlessActor.h"
#include "Editor.h"
#include "Engine.h"
#include "GameFramework/Actor.h"

void ArgusHeadlessActorManager::Initialize()
{
	if (!GEngine || !GEditor)
	{
		return;
	}

	GEngine->OnLevelActorAdded().AddRaw(this, &ArgusHeadlessActorManager::OnLevelActorAdded);
	GEditor->OnActorsMoved().AddRaw(this, &ArgusHeadlessActorManager::OnActorsMoved);
	FEditorDelegates::OnDuplicateActorsBegin.AddRaw(this, &ArgusHeadlessActorManager::OnDuplicateActorsBegin);
	FEditorDelegates::OnDuplicateActorsEnd.AddRaw(this, &ArgusHeadlessActorManager::OnDuplicateActorsEnd);
}

void ArgusHeadlessActorManager::Teardown()
{
	FEditorDelegates::OnDuplicateActorsBegin.RemoveAll(this);
	FEditorDelegates::OnDuplicateActorsEnd.RemoveAll(this);

	if (GEngine)
	{
		GEngine->OnLevelActorAdded().RemoveAll(this);
	}
	if (GEditor)
	{
		GEditor->OnActorsMoved().RemoveAll(this);
	}
}

void ArgusHeadlessActorManager::OnLevelActorAdded(AActor* actor)
{
	AArgusHeadlessActor* argusHeadlessActor = Cast<AArgusHeadlessActor>(actor);
	if (!argusHeadlessActor || argusHeadlessActor->HasAnyFlags(RF_Transient | RF_WasLoaded))
	{
		return;
	}

	if (m_isDuplicatingActors)
	{
		m_queuedDuplicatedActors.Add(TWeakObjectPtr<AArgusHeadlessActor>(argusHeadlessActor));
		return;
	}

	argusHeadlessActor->OnHeadlessActorUpdated(true);
}

void ArgusHeadlessActorManager::OnDuplicateActorsBegin()
{
	m_isDuplicatingActors = true;
}

void ArgusHeadlessActorManager::OnDuplicateActorsEnd()
{
	m_isDuplicatingActors = false;

	for (int32 i = 0; i < m_queuedDuplicatedActors.Num(); ++i)
	{
		if (!m_queuedDuplicatedActors[i].IsValid())
		{
			continue;
		}

		m_queuedDuplicatedActors[i]->OnHeadlessActorUpdated(true);
	}

	m_queuedDuplicatedActors.Reset();
}

void ArgusHeadlessActorManager::OnActorsMoved(TArray<AActor*>& actors) const
{
	for (int32 i = 0; i < actors.Num(); ++i)
	{
		if (AArgusHeadlessActor* argusHeadlessActor = Cast<AArgusHeadlessActor>(actors[i]))
		{
			argusHeadlessActor->OnHeadlessActorUpdated(false);
		}
	}
}