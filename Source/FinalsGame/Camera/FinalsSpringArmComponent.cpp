// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Camera/FinalsSpringArmComponent.h"

#include "Camera/CameraComponent.h"
#include "Character/FinalsCharacter.h"
#include "CollisionQueryParams.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

void UFinalsSpringArmComponent::BeginPlay()
{
	Super::BeginPlay();
	NormalArmLength = TargetArmLength;
	if (const UCameraComponent* Camera = GetCamera())
	{
		NormalFieldOfView = Camera->FieldOfView;
	}
}

void UFinalsSpringArmComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	// Before the engine's part, which places the camera. The character has made this frame's move by now.
	const APlayerController* Viewer = GetViewer();
	if (LastViewer != Viewer)
	{
		LastViewer = Viewer;
		ResetView();
	}
	if (Viewer)
	{
		UpdateAimView(DeltaTime);
	}
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
}

void UFinalsSpringArmComponent::ResetView()
{
	AimViewProgress = 0.f;
	ApplyAimView();
	ShoulderReach = {};
	BackReach = {};
	bHasLastView = false;
}

void UFinalsSpringArmComponent::UpdateAimView(float DeltaTime)
{
	const AFinalsCharacter* Character = Cast<AFinalsCharacter>(GetOwner());
	const float Target = Character && Character->IsAiming() ? 1.f : 0.f;
	AimViewProgress = AimViewTime > 0.f ? FMath::FInterpConstantTo(AimViewProgress, Target, DeltaTime, 1.f / AimViewTime) : Target;
	ApplyAimView();
}

void UFinalsSpringArmComponent::ApplyAimView()
{
	const float Alpha = GetAimViewAlpha();
	TargetArmLength = FMath::Lerp(NormalArmLength, AimArmLength, Alpha);
	if (UCameraComponent* Camera = GetCamera())
	{
		Camera->SetFieldOfView(FMath::Lerp(NormalFieldOfView, AimFieldOfView, Alpha));
	}
}

float UFinalsSpringArmComponent::GetAimViewAlpha() const
{
	return FMath::SmoothStep(0.f, 1.f, AimViewProgress);
}

void UFinalsSpringArmComponent::UpdateDesiredArmLocation(bool bDoTrace, bool bDoLocationLag, bool bDoRotationLag, float DeltaTime)
{
	// The engine works out where the arm starts, where it points and where the camera goes without obstacles.
	Super::UpdateDesiredArmLocation(false, bDoLocationLag, bDoRotationLag, DeltaTime);
	if (!bDoTrace || !GetViewer())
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
	UpdateReach(ShoulderReach, ToShoulder.Size(), SweepDistance(Pivot, Pivot + ToShoulder, Radius + 1.f), {}, DeltaTime);
	const FVector Shoulder = Pivot + ShoulderDirection * ShoulderReach.Length;

	UpdateReach(BackReach, TargetArmLength, SweepDistance(Shoulder, Shoulder + Back * TargetArmLength, Radius),
		LookAhead(Pivot, PreviousDesiredRot, Radius, DeltaTime), DeltaTime);

	bIsCameraFixed = ShoulderReach.bCutShort || BackReach.bCutShort;
	if (bIsCameraFixed)
	{
		const FVector Location = Shoulder + Back * BackReach.Length;
		RelativeSocketLocation = GetComponentTransform().InverseTransformPosition(Location);
		UpdateChildTransforms();
	}
}

void UFinalsSpringArmComponent::UpdateReach(FReach& Reach, double Wanted, double Free, const FLookAhead& Ahead, double DeltaTime) const
{
	const double Limit = FMath::Min(Wanted, Free);
	double Goal = Limit;
	for (const FFreeSoon& Soon : Ahead)
	{
		Goal = FMath::Min(Goal, Soon.Length);
	}

	if (!Reach.bCutShort)
	{
		Reach.Length = Wanted;
	}

	if (Reach.Length >= Goal)
	{
		Reach.ClearTime = 0.0;
		Reach.Speed = 0.0;
		// Spreads the way evenly over the frames that are left, this one included.
		double Step = 0.0;
		for (const FFreeSoon& Soon : Ahead)
		{
			Step = FMath::Max(Step, (Reach.Length - Soon.Length) * DeltaTime / (Soon.Time + DeltaTime));
		}
		Reach.Length = FMath::Min(Limit, Reach.Length - Step);
	}
	else
	{
		const double TimeBefore = FMath::Max(Reach.ClearTime - ReturnDelay, 0.0);
		Reach.ClearTime += DeltaTime;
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

UFinalsSpringArmComponent::FLookAhead UFinalsSpringArmComponent::LookAhead(const FVector& Pivot, const FRotator& Rotation, float Radius, float DeltaTime)
{
	const FVector Movement = Pivot - LastPivot;
	const FRotator Turn = (Rotation - LastRotation).GetNormalized();
	const bool bKnown = bHasLastView && DeltaTime > 0.f;
	LastPivot = Pivot;
	LastRotation = Rotation;
	bHasLastView = true;

	FLookAhead Ahead;
	if (!bKnown || LookAheadTime <= 0.f || (Movement.IsNearlyZero() && Turn.IsNearlyZero()))
	{
		return Ahead;
	}

	// The whole way and not only its end: a quick turn can already be past an obstacle there.
	for (int32 Index = 1; Index <= LookAheadSteps; ++Index)
	{
		const double Time = LookAheadTime * Index / LookAheadSteps;
		const FVector SoonPivot = Pivot + Movement * (Time / DeltaTime);
		const FQuat SoonRotation = (Rotation + Turn * (Time / DeltaTime)).Quaternion();
		const FVector SoonShoulder = SoonPivot + SoonRotation.RotateVector(SocketOffset.GetSafeNormal() * ShoulderReach.Length);

		// A place the character cannot get to tells nothing.
		if (SweepDistance(Pivot, SoonShoulder, Radius) >= FVector::Dist(Pivot, SoonShoulder))
		{
			Ahead.Add({ Time, SweepDistance(SoonShoulder, SoonShoulder - SoonRotation.GetForwardVector() * TargetArmLength, Radius) });
		}
	}
	return Ahead;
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
	const UCameraComponent* Camera = GetCamera();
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

UCameraComponent* UFinalsSpringArmComponent::GetCamera() const
{
	for (USceneComponent* Child : GetAttachChildren())
	{
		if (UCameraComponent* Camera = Cast<UCameraComponent>(Child))
		{
			return Camera;
		}
	}
	return nullptr;
}

const APlayerController* UFinalsSpringArmComponent::GetViewer() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* Player = Pawn ? Pawn->GetController<APlayerController>() : nullptr;
	return Player && Player->IsLocalController() ? Player : nullptr;
}
