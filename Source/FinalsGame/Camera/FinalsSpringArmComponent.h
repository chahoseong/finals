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
	 * judging by how the view moves now. The camera starts to come closer before it has to, and only as fast as
	 * it needs to be there in time. 0 turns this off.
	 */
	UPROPERTY(EditAnywhere, Category = CameraCollision, meta = (ClampMin = "0.0"))
	float LookAheadTime = 0.15f;

private:
	/** A distance that obstacles in the way cut short at once and that grows back smoothly. */
	struct FReach
	{
		double Length = 0.0;
		double Speed = 0.0;
		double ClearTime = 0.0;
		bool bCutShort = false;
	};

	/** The distance that is going to be free a moment from now. */
	struct FFreeSoon
	{
		double Time = 0.0;
		double Length = 0.0;
	};

	/**
	 * How many moments of the look-ahead are checked. Enough that a quick turn does not skip a pillar between two
	 * of them: they are 1/60 s apart, so at 480 degrees per second the view turns by 8 degrees from one to the next.
	 */
	static constexpr int32 LookAheadSteps = 9;
	using FLookAhead = TArray<FFreeSoon, TInlineAllocator<LookAheadSteps>>;

	/**
	 * @param Wanted the distance without obstacles.
	 * @param Free the part of it that is free right now. The distance never exceeds it.
	 * @param Ahead the parts that are going to be free. The distance gets there in time, in even steps.
	 */
	void UpdateReach(FReach& Reach, double Wanted, double Free, const FLookAhead& Ahead, double DeltaTime) const;

	/** Moves towards Goal like a critically damped spring: gently, without passing it, alike at any frame rate. */
	static void Ease(FReach& Reach, double Goal, double EaseSpeed, double Time);

	/** The free distances behind the shoulder on the way ahead, if the view goes on moving as it does. */
	FLookAhead LookAhead(const FVector& Pivot, const FRotator& Rotation, float Radius, float DeltaTime);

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
