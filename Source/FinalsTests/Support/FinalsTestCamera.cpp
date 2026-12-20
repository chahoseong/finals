// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Support/FinalsTestCamera.h"

#include "Camera/CameraComponent.h"
#include "Character/FinalsCharacter.h"
#include "CollisionQueryParams.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/SpringArmComponent.h"

namespace
{
	FCollisionQueryParams Ignore(const AFinalsCharacter& Character)
	{
		return FCollisionQueryParams(NAME_None, false, &Character);
	}

	bool IsClear(const AFinalsCharacter& Character, const FVector& Start, const FVector& End)
	{
		return !Character.GetWorld()->LineTraceTestByChannel(Start, End, ECC_Camera, Ignore(Character));
	}
}

FVector FinalsTests::CameraFromShoulder(const AFinalsCharacter& Character)
{
	const USpringArmComponent* Boom = Character.GetCameraBoom();
	const FRotator View = Character.GetFollowCamera()->GetComponentRotation();
	const FVector Shoulder = Boom->GetComponentLocation() + View.RotateVector(Boom->SocketOffset);
	return View.UnrotateVector(Character.GetFollowCamera()->GetComponentLocation() - Shoulder);
}

double FinalsTests::CameraDistance(const AFinalsCharacter& Character)
{
	return -CameraFromShoulder(Character).X;
}

double FinalsTests::SightError(const AFinalsCharacter& Character)
{
	const FVector FromShoulder = CameraFromShoulder(Character);
	return FVector2D(FromShoulder.Y, FromShoulder.Z).Size();
}

bool FinalsTests::CameraCutsIntoObstacle(const AFinalsCharacter& Character)
{
	const UCameraComponent* Camera = Character.GetFollowCamera();
	const double Near = GNearClippingPlane;
	const double HalfWidth = Near * FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView * 0.5));
	const FVector HalfSize(Near * 0.5, HalfWidth, HalfWidth * 9.0 / 16.0);
	const FVector Center = Camera->GetComponentLocation() + Camera->GetForwardVector() * Near * 0.5;
	return Character.GetWorld()->OverlapBlockingTestByChannel(Center, Camera->GetComponentQuat(), ECC_Camera,
		FCollisionShape::MakeBox(HalfSize), Ignore(Character));
}

bool FinalsTests::IsCameraBehindObstacle(const AFinalsCharacter& Character)
{
	const UCameraComponent* Camera = Character.GetFollowCamera();
	const FVector Pivot = Character.GetCameraBoom()->GetComponentLocation();
	const FVector Location = Camera->GetComponentLocation();
	const FVector Corner = Location + Camera->GetForwardVector() * CameraDistance(Character);
	return !IsClear(Character, Pivot, Location) && (!IsClear(Character, Pivot, Corner) || !IsClear(Character, Corner, Location));
}
