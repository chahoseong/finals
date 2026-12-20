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
 * Everything comes from state every copy of the character has: velocity, rotation, the aim state and the
 * pitch of the view. Other clients have no input and no acceleration for a remote character, but all four
 * are replicated, so a remote character animates from the same values as a local one. The camera's own
 * transition is not among them: it exists for the local player only.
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
	float GetAimAlpha() const { return AimAlpha; }
	float GetRelaxedAlpha() const { return RelaxedAlpha; }
	float GetAimPitch() const { return AimPitch; }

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

	/** From the hip pose (0) to the shouldered one (1), eased. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Aiming")
	float AimAlpha = 0.f;

	/**
	 * From the hip pose's aim offset for standing (0) to the one for running (1). The first points the rifle
	 * where the player looks. It only fits a rifle held forward; while running, with the rifle carried low,
	 * the second turns the head and leaves the arms to the run.
	 */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Aiming")
	float RelaxedAlpha = 0.f;

	/** Pitch of the view in degrees, up positive, within AimPitchLimit. Drives every aim offset. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Aiming")
	float AimPitch = 0.f;

	/** Seconds for the whole way between the hip and the shouldered pose. Same as the camera's AimViewTime. */
	UPROPERTY(EditDefaultsOnly, Category = "Aiming", meta = (ClampMin = "0", ForceUnits = "s"))
	float AimPoseTime = 0.2f;

	/** How fast RelaxedAlpha follows starting and stopping (FInterpTo). Lyra's value. */
	UPROPERTY(EditDefaultsOnly, Category = "Aiming", meta = (ClampMin = "0"))
	float RelaxedInterpSpeed = 10.f;

	/** The pose looks up and down no further than this, whatever the camera does. */
	UPROPERTY(EditDefaultsOnly, Category = "Aiming", meta = (ClampMin = "0", ClampMax = "90", ForceUnits = "deg"))
	float AimPitchLimit = 90.f;

	/**
	 * How fast AimPitch follows on other clients (FInterpTo), where it arrives in steps with the network
	 * updates. The local player's own pose is never smoothed: that would lag behind the mouse.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Aiming", meta = (ClampMin = "0"))
	float RemotePitchInterpSpeed = 15.f;

private:
	// Game-thread copies, read on the worker thread.
	FVector Velocity = FVector::ZeroVector;
	FRotator ActorRotation = FRotator::ZeroRotator;
	float ViewPitch = 0.f;
	bool bIsAiming = false;
	bool bSmoothPitch = false;

	/** Position in the pose transition, 0 to 1, linear in time. Reversing goes back from where it is. */
	float AimProgress = 0.f;

	/** The first update takes over the current state instead of blending to it. */
	bool bFirstUpdate = true;
};
