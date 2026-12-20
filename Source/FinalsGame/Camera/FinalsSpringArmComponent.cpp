// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Camera/FinalsSpringArmComponent.h"

#include "Camera/CameraComponent.h"
#include "CollisionQueryParams.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

void UFinalsSpringArmComponent::UpdateDesiredArmLocation(bool bDoTrace, bool bDoLocationLag, bool bDoRotationLag, float DeltaTime)
{
	// The engine works out where the arm starts, where it points and where the camera goes without obstacles.
	Super::UpdateDesiredArmLocation(false, bDoLocationLag, bDoRotationLag, DeltaTime);
	if (!bDoTrace || !IsLocalPlayersView())
	{
		return;
	}

	const FVector Pivot = PreviousDesiredLoc;
	const FQuat Rotation = PreviousDesiredRot.Quaternion();
	const FVector ToShoulder = Rotation.RotateVector(SocketOffset);
	const FVector ShoulderDirection = ToShoulder.GetSafeNormal();
	const FVector Back = -Rotation.GetForwardVector();

	// A little wider at the shoulder, so that the way back does not start out touching a wall beside it.
	const float Radius = GetProbeRadius();
	UpdateReach(ShoulderReach, ToShoulder.Size(), SweepDistance(Pivot, Pivot + ToShoulder, Radius + 1.f), ToShoulder.Size(), DeltaTime);
	const FVector Shoulder = Pivot + ShoulderDirection * ShoulderReach.Length;

	UpdateReach(BackReach, TargetArmLength, SweepDistance(Shoulder, Shoulder + Back * TargetArmLength, Radius),
		GetFreeSoon(Pivot, PreviousDesiredRot, Radius, DeltaTime), DeltaTime);

	bIsCameraFixed = ShoulderReach.bCutShort || BackReach.bCutShort;
	if (bIsCameraFixed)
	{
		const FVector Location = Shoulder + Back * BackReach.Length;
		RelativeSocketLocation = GetComponentTransform().InverseTransformPosition(Location);
		UpdateChildTransforms();
	}
}

void UFinalsSpringArmComponent::UpdateReach(FReach& Reach, double Wanted, double Free, double FreeSoon, double DeltaTime) const
{
	const double Limit = FMath::Min(Wanted, Free);
	const double Goal = FMath::Min(Limit, FreeSoon);

	if (!Reach.bCutShort || Reach.Length > Limit)
	{
		Reach.Length = Limit;
		Reach.Speed = FMath::Min(Reach.Speed, 0.0);
	}

	if (Reach.Length >= Goal)
	{
		Reach.ClearTime = 0.0;
		Reach.Speed = FMath::Min(Reach.Speed, 0.0);
		Ease(Reach, Goal, LookAheadSpeed, DeltaTime);
	}
	else
	{
		const double TimeBefore = FMath::Max(Reach.ClearTime - ReturnDelay, 0.0);
		Reach.ClearTime += DeltaTime;
		Reach.Speed = FMath::Max(Reach.Speed, 0.0);
		Ease(Reach, Goal, ReturnSpeed, FMath::Max(Reach.ClearTime - ReturnDelay, 0.0) - TimeBefore);
	}

	Reach.bCutShort = Limit < Wanted || Wanted - Reach.Length > 0.1;
	if (!Reach.bCutShort)
	{
		Reach = { .Length = Wanted };
	}
}

void UFinalsSpringArmComponent::Ease(FReach& Reach, double Goal, double EaseSpeed, double Time)
{
	const double Offset = Reach.Length - Goal;
	const double Change = Reach.Speed + EaseSpeed * Offset;
	const double Decay = FMath::Exp(-EaseSpeed * Time);
	const double NewOffset = (Offset + Change * Time) * Decay;
	Reach.Length = Goal + (Offset > 0.0 ? FMath::Max(NewOffset, 0.0) : FMath::Min(NewOffset, 0.0));
	Reach.Speed = (Reach.Speed - EaseSpeed * Change * Time) * Decay;
}

double UFinalsSpringArmComponent::GetFreeSoon(const FVector& Pivot, const FRotator& Rotation, float Radius, float DeltaTime)
{
	const FVector Movement = Pivot - LastPivot;
	const FRotator Turn = (Rotation - LastRotation).GetNormalized();
	const bool bKnown = bHasLastView && DeltaTime > 0.f;
	LastPivot = Pivot;
	LastRotation = Rotation;
	bHasLastView = true;

	if (!bKnown || LookAheadTime <= 0.f)
	{
		return TargetArmLength;
	}

	const double Ahead = LookAheadTime / DeltaTime;
	const FVector SoonPivot = Pivot + Movement * Ahead;
	const FQuat SoonRotation = (Rotation + Turn * Ahead).Quaternion();
	const FVector SoonShoulder = SoonPivot + SoonRotation.RotateVector(SocketOffset.GetSafeNormal() * ShoulderReach.Length);

	// A place the character cannot get to tells nothing.
	if (SweepDistance(Pivot, SoonShoulder, Radius) < FVector::Dist(Pivot, SoonShoulder))
	{
		return TargetArmLength;
	}
	return SweepDistance(SoonShoulder, SoonShoulder - SoonRotation.GetForwardVector() * TargetArmLength, Radius);
}

double UFinalsSpringArmComponent::SweepDistance(const FVector& Start, const FVector& End, float Radius) const
{
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(FinalsSpringArm), false, GetOwner());
	FHitResult Hit;
	GetWorld()->SweepSingleByChannel(Hit, Start, End, FQuat::Identity, ProbeChannel, FCollisionShape::MakeSphere(Radius), Params);
	return Hit.bBlockingHit ? Hit.Distance : FVector::Dist(Start, End);
}

float UFinalsSpringArmComponent::GetProbeRadius() const
{
	const UCameraComponent* Camera = nullptr;
	for (const USceneComponent* Child : GetAttachChildren())
	{
		Camera = Camera ? Camera : Cast<UCameraComponent>(Child);
	}
	if (!Camera)
	{
		return ProbeSize;
	}

	// The field of view is horizontal and holds for the camera's own aspect ratio. Wider screens keep the
	// height and show more at the sides (AspectRatioAxisConstraint=MaintainYFOV).
	double ScreenAspect = Camera->AspectRatio;
	int32 Width = 0;
	int32 Height = 0;
	CastChecked<APawn>(GetOwner())->GetController<APlayerController>()->GetViewportSize(Width, Height);
	if (Width > 0 && Height > 0)
	{
		ScreenAspect = double(Width) / Height;
	}
	const double HalfHeight = FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView * 0.5)) / Camera->AspectRatio;
	return GNearClippingPlane * FVector(1.0, HalfHeight * ScreenAspect, HalfHeight).Size();
}

bool UFinalsSpringArmComponent::IsLocalPlayersView() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Player = Pawn ? Pawn->GetController<APlayerController>() : nullptr;
	return Player && Player->IsLocalController();
}
