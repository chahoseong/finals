// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SpringArmComponent.h"
#include "UObject/ObjectKey.h"
#include "FinalsSpringArmComponent.generated.h"

class APlayerController;
class UCameraComponent;

/**
 * Decides the local player's view: moves it closer while their character aims, and keeps it out of obstacles.
 *
 * It reads the character's state and never changes it. Each frame it first works out the view that state asks for,
 * then what obstacles leave of it, because the room the camera needs depends on the field of view.
 *
 * The engine's arm checks one diagonal line from the character to the camera, so anything behind the player
 * also takes away the shoulder offset and moves the line of sight. This one checks two: from the character to
 * the shoulder, then from there straight back. Something behind only brings the camera closer along the line
 * of sight, and the shoulder offset shrinks only when there is no room at the shoulder itself.
 *
 * An obstacle shortens either distance at once and lets it grow back smoothly. TargetArmLength and SocketOffset
 * stay what the character's view asks for, so the camera always returns to the view of the moment.
 *
 * Only the player who controls the character has a view through it. All other copies skip both. What the arm
 * remembers of a view belongs to the player who had it: whoever gets the character next, or gets it back, starts
 * with the normal view and the obstacles of that moment.
 */
UCLASS(ClassGroup = Camera, meta = (BlueprintSpawnableComponent))
class FINALSGAME_API UFinalsSpringArmComponent : public USpringArmComponent
{
	GENERATED_BODY()

public:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** How far the local view has gone from the normal (0) to the aiming one (1), eased. 0 while no local player has the character. */
	float GetAimViewAlpha() const;

protected:
	virtual void BeginPlay() override;
	virtual void UpdateDesiredArmLocation(bool bDoTrace, bool bDoLocationLag, bool bDoRotationLag, float DeltaTime) override;

	/**
	 * Camera distance while aiming. The normal distance is the TargetArmLength the arm starts with. SocketOffset is
	 * the same for both: so the camera only slides along the line of sight, and whatever was under the crosshair
	 * stays there at every distance.
	 */
	UPROPERTY(EditAnywhere, Category = CameraAiming, meta = (ClampMin = "0", ForceUnits = "cm"))
	float AimArmLength = 150.f;

	/** Horizontal field of view while aiming. The normal one is the one the camera starts with. */
	UPROPERTY(EditAnywhere, Category = CameraAiming, meta = (ClampMin = "5", ClampMax = "170", ForceUnits = "deg"))
	float AimFieldOfView = 70.f;

	/** Seconds for the whole way between the two views, either way. */
	UPROPERTY(EditAnywhere, Category = CameraAiming, meta = (ClampMin = "0", ForceUnits = "s"))
	float AimViewTime = 0.2f;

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

	/** The local player who controls the character and so has the view, or null. */
	const APlayerController* GetViewer() const;

	/** Back to the normal view, with nothing remembered of the last one. */
	void ResetView();

	/** The camera at the end of the arm, or null. */
	UCameraComponent* GetCamera() const;

	/** Moves the view towards the one for the character's current state. */
	void UpdateAimView(float DeltaTime);

	/** Sets the distance and the field of view that belong to AimViewProgress. */
	void ApplyAimView();

	/** Who had the view last frame. A key, so that a player who is gone still differs from none. */
	TObjectKey<APlayerController> LastViewer;

	/** Position in the view transition, 0 to 1, linear in time. Reversing goes back from where it is. */
	float AimViewProgress = 0.f;

	float NormalArmLength = 0.f;
	float NormalFieldOfView = 0.f;

	FReach ShoulderReach;
	FReach BackReach;

	FVector LastPivot = FVector::ZeroVector;
	FRotator LastRotation = FRotator::ZeroRotator;
	bool bHasLastView = false;
};
