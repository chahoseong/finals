// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SpringArmComponent.h"
#include "FinalsSpringArmComponent.generated.h"

/**
 * Keeps the local player's camera out of obstacles.
 *
 * The engine's arm checks one diagonal line from the character to the camera, so anything behind the player
 * also takes away the shoulder offset and moves the line of sight. This one checks two: from the character to
 * the shoulder, then from there straight back. Something behind only brings the camera closer along the line
 * of sight, and the shoulder offset shrinks only when there is no room at the shoulder itself.
 *
 * An obstacle shortens either distance at once and lets it grow back smoothly. TargetArmLength and SocketOffset
 * stay what the character's view asks for, so the camera always returns to the view of the moment.
 *
 * Only the player who controls the character has a view through it. All other copies skip the collision.
 */
UCLASS(ClassGroup = Camera, meta = (BlueprintSpawnableComponent))
class FINALSGAME_API UFinalsSpringArmComponent : public USpringArmComponent
{
	GENERATED_BODY()

protected:
	virtual void UpdateDesiredArmLocation(bool bDoTrace, bool bDoLocationLag, bool bDoRotationLag, float DeltaTime) override;

	/**
	 * How long the way has to stay clear before the camera moves back (s). Longer than one sway of an unsteady
	 * hand, so that aiming along the edge of an obstacle does not shake the camera.
	 */
	UPROPERTY(EditAnywhere, Category = CameraCollision, meta = (ClampMin = "0.0"))
	float ReturnDelay = 0.2f;

	/** How quickly the camera then moves back (1/s). At 10 it has covered 90 % of the way after 0.4 s. */
	UPROPERTY(EditAnywhere, Category = CameraCollision, meta = (ClampMin = "0.1"))
	float ReturnSpeed = 10.f;

	/**
	 * How far ahead to look for an obstacle that is about to come between the character and the camera (s),
	 * judging by how the view moves now. The camera starts to come closer before it has to. 0 turns this off.
	 */
	UPROPERTY(EditAnywhere, Category = CameraCollision, meta = (ClampMin = "0.0"))
	float LookAheadTime = 0.15f;

	/** How quickly the camera comes closer ahead of an obstacle (1/s). */
	UPROPERTY(EditAnywhere, Category = CameraCollision, meta = (ClampMin = "0.1"))
	float LookAheadSpeed = 25.f;

private:
	/** A distance that obstacles in the way cut short at once and that grows back smoothly. */
	struct FReach
	{
		double Length = 0.0;
		double Speed = 0.0;
		double ClearTime = 0.0;
		bool bCutShort = false;
	};

	/**
	 * @param Wanted the distance without obstacles.
	 * @param Free the part of it that is free right now. The distance never exceeds it.
	 * @param FreeSoon the part that is going to be free. The distance gets there smoothly.
	 */
	void UpdateReach(FReach& Reach, double Wanted, double Free, double FreeSoon, double DeltaTime) const;

	/** Moves towards Goal like a critically damped spring: gently, without passing it, alike at any frame rate. */
	static void Ease(FReach& Reach, double Goal, double EaseSpeed, double Time);

	/** The free distance behind the shoulder a moment from now, if the view goes on moving as it does. */
	double GetFreeSoon(const FVector& Pivot, const FRotator& Rotation, float Radius, float DeltaTime);

	/** How far a sphere gets from Start towards End, in cm. */
	double SweepDistance(const FVector& Start, const FVector& End, float Radius) const;

	/**
	 * The sphere around the camera that contains its near clip plane. While nothing solid is inside it, the
	 * view cannot cut into an obstacle. Depends on the field of view and the shape of the player's screen.
	 */
	float GetProbeRadius() const;

	bool IsLocalPlayersView() const;

	FReach ShoulderReach;
	FReach BackReach;

	FVector LastPivot = FVector::ZeroVector;
	FRotator LastRotation = FRotator::ZeroRotator;
	bool bHasLastView = false;
};
