// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "FinalsPhysicalMaterial.generated.h"

/**
 * A physical material that carries gameplay tags, for example Gameplay.Zone.WeakSpot on the
 * mannequin's head. Config/DefaultEngine.ini redirects Lyra's tagged physical material here.
 */
UCLASS()
class UFinalsPhysicalMaterial : public UPhysicalMaterial
{
	GENERATED_BODY()

public:
	/** Tags game code can use to reason about what was hit. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = PhysicalProperties)
	FGameplayTagContainer Tags;
};
