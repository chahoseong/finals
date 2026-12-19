// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "FinalsAnimInstance.generated.h"

/**
 * Feeds the character's movement to the animation Blueprint.
 *
 * NativeUpdateAnimation runs on the game thread and only copies what it needs from the character.
 * NativeThreadSafeUpdateAnimation and the anim graph then run on a worker thread and read only those
 * copies, never the character or its components.
 *
 * Everything comes from state every copy of the character has: the velocity and rotation. Other clients
 * have no input and no acceleration for a remote character, but the movement component replicates its
 * velocity and rotation, so a remote character animates from the same values as a local one.
 */
UCLASS()
class UFinalsAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	virtual void NativeThreadSafeUpdateAnimation(float DeltaSeconds) override;

	// For game-thread readers such as debug traces, outside the animation update.
	float GetGroundSpeed() const { return GroundSpeed; }
	float GetDirection() const { return Direction; }
	bool IsMoving() const { return bIsMoving; }

protected:
	/** Horizontal speed in cm/s. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Locomotion")
	float GroundSpeed = 0.f;

	/**
	 * Angle in degrees from where the body faces to where it moves: 0 forward, 90 right, -90 left, +-180
	 * back. Keeps its last value while the character stands still.
	 */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Locomotion")
	float Direction = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Locomotion")
	bool bIsMoving = false;

	/** Below this horizontal speed (cm/s) the character counts as standing still. */
	UPROPERTY(EditDefaultsOnly, Category = "Locomotion")
	float MovingSpeedThreshold = 10.f;

private:
	// Game-thread copies, read on the worker thread.
	FVector Velocity = FVector::ZeroVector;
	FRotator ActorRotation = FRotator::ZeroRotator;
};
