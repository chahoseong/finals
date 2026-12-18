// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNotify_FinalsContextEffect.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNotify_FinalsContextEffect)

// Every default here and in the structs must match Lyra's. Only values that differ from the class
// defaults are saved, so a different default would change the loaded value without any warning.
UAnimNotify_FinalsContextEffect::UAnimNotify_FinalsContextEffect()
	: bAttached(false)
	, bPerformTrace(false)
{
}

FString UAnimNotify_FinalsContextEffect::GetNotifyName_Implementation() const
{
	// Show the effect on the notify track, as Lyra does, so footsteps and landings can be told apart.
	return Effect.IsValid() ? Effect.ToString() : Super::GetNotifyName_Implementation();
}
