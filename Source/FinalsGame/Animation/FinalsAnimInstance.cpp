// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/FinalsAnimInstance.h"

#include "GameFramework/Pawn.h"

void UFinalsAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);

	// Game thread: copy, do not compute.
	if (const APawn* Pawn = TryGetPawnOwner())
	{
		Velocity = Pawn->GetVelocity();
		ActorRotation = Pawn->GetActorRotation();
	}
}

void UFinalsAnimInstance::NativeThreadSafeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeThreadSafeUpdateAnimation(DeltaSeconds);

	const FVector Horizontal(Velocity.X, Velocity.Y, 0.0);
	GroundSpeed = Horizontal.Size();
	bIsMoving = GroundSpeed > MovingSpeedThreshold;

	if (bIsMoving)
	{
		// The velocity in the body's frame: X forward, Y right.
		const FVector Local = FRotator(0.0, ActorRotation.Yaw, 0.0).UnrotateVector(Horizontal);
		Direction = FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X));
	}
}
