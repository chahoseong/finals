// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Engine/EngineTypes.h"
#include "GameplayTagContainer.h"
#include "AnimNotify_FinalsContextEffect.generated.h"

/*
 * Receives the context-effect notifies baked into the Lyra animations (footsteps, landings).
 * Config/DefaultEngine.ini redirects Lyra's notify class and settings structs here, so property
 * names must keep matching the serialized data. A property removed here is dropped from an
 * animation the next time it is saved.
 *
 * Only the data is kept for now. Effects are spawned once the game has a surface/effect system.
 */

USTRUCT(BlueprintType)
struct FFinalsContextEffectVFXSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = FX)
	FVector Scale = FVector::OneVector;
};

USTRUCT(BlueprintType)
struct FFinalsContextEffectAudioSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Sound)
	float VolumeMultiplier = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Sound)
	float PitchMultiplier = 1.f;
};

USTRUCT(BlueprintType)
struct FFinalsContextEffectTraceSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Trace)
	TEnumAsByte<ECollisionChannel> TraceChannel = ECC_Visibility;

	/** Added to the effect location to get the end of the trace. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Trace)
	FVector EndTraceLocationOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Trace)
	bool bIgnoreActor = true;
};

UCLASS(const, hidecategories = Object, CollapseCategories, meta = (DisplayName = "Finals Context Effect"))
class UAnimNotify_FinalsContextEffect : public UAnimNotify
{
	GENERATED_BODY()

public:
	UAnimNotify_FinalsContextEffect();

	virtual FString GetNotifyName_Implementation() const override;

	/** Which effect to play, for example AnimEffect.Footstep.Walk. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AnimNotify")
	FGameplayTag Effect;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AnimNotify")
	FVector LocationOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AnimNotify")
	FRotator RotationOffset = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AnimNotify")
	FFinalsContextEffectVFXSettings VFXProperties;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AnimNotify")
	FFinalsContextEffectAudioSettings AudioProperties;

	// Bitfields and names follow the serialized Lyra data rather than the coding standard.

	/** Attach the effect to SocketName instead of spawning it in place. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AttachmentProperties")
	uint32 bAttached : 1;

	/** The bone or socket the effect is placed at. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AttachmentProperties")
	FName SocketName;

	/** Trace for the surface under the effect, so the effect can depend on what was hit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AnimNotify")
	uint32 bPerformTrace : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "AnimNotify", meta = (EditCondition = "bPerformTrace"))
	FFinalsContextEffectTraceSettings TraceProperties;
};
