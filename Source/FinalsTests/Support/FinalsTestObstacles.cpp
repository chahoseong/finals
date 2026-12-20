// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Support/FinalsTestObstacles.h"

#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

AActor* FinalsTests::AddBox(UWorld& World, const FVector& Center, const FVector& Size, const FRotator& Rotation)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
	Box->SetMobility(EComponentMobility::Static);
	Box->SetBoxExtent(Size * 0.5, false);
	Box->SetCollisionProfileName(TEXT("BlockAll"));
	Box->SetWorldLocationAndRotation(Center, Rotation);
	Actor->SetRootComponent(Box);
	Box->RegisterComponent();
	return Actor;
}
