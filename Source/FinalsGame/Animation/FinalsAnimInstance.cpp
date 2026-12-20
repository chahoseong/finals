// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/FinalsAnimInstance.h"

#include "Character/FinalsCharacter.h"
#include "GameFramework/Controller.h"

void UFinalsAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);

	// Game thread: copy, do not compute.
	if (const APawn* Pawn = TryGetPawnOwner())
	{
		Velocity = Pawn->GetVelocity();
		ActorRotation = Pawn->GetActorRotation();

		// The control rotation where there is a controller (GetBaseAimRotation would give a player's camera of
		// the frame before), else the replicated pitch. That one is decoded to 0..360: bring it back around
		// zero, or smoothing it past the horizon would go the long way round.
		const AController* Controller = Pawn->GetController();
		ViewPitch = FRotator::NormalizeAxis(Controller ? Controller->GetControlRotation().Pitch : Pawn->GetBaseAimRotation().Pitch);
		bSmoothPitch = Pawn->GetLocalRole() == ROLE_SimulatedProxy;
	}
	if (const AFinalsCharacter* Character = Cast<AFinalsCharacter>(TryGetPawnOwner()))
	{
		bIsAiming = Character->IsAiming();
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

	const float AimTarget = bIsAiming ? 1.f : 0.f;
	const float RelaxedTarget = bIsMoving ? 1.f : 0.f;
	const float PitchTarget = FMath::Clamp(ViewPitch, -AimPitchLimit, AimPitchLimit);

	// FInterpTo goes straight to the target with a speed of 0.
	AimProgress = bFirstUpdate || AimPoseTime <= 0.f ? AimTarget : FMath::FInterpConstantTo(AimProgress, AimTarget, DeltaSeconds, 1.f / AimPoseTime);
	AimAlpha = FMath::SmoothStep(0.f, 1.f, AimProgress);
	RelaxedAlpha = FMath::FInterpTo(RelaxedAlpha, RelaxedTarget, DeltaSeconds, bFirstUpdate ? 0.f : RelaxedInterpSpeed);
	AimPitch = FMath::FInterpTo(AimPitch, PitchTarget, DeltaSeconds, bFirstUpdate || !bSmoothPitch ? 0.f : RemotePitchInterpSpeed);
	bFirstUpdate = false;
}
