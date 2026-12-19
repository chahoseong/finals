// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Character/FinalsCharacter.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"

const FName AFinalsCharacter::WeaponAttachSocket(TEXT("weapon_r"));

AFinalsCharacter::AFinalsCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// The capsule and mesh offset fit the UE5 Mannequin, whose origin is between its feet.
	GetCapsuleComponent()->InitCapsuleSize(40.f, 90.f);
	GetMesh()->SetRelativeLocationAndRotation(FVector(0.0, 0.0, -90.0), FRotator(0.0, -90.0, 0.0));

	// The body faces where the camera looks, also when standing still and while strafing or walking
	// backwards. ACharacter::FaceRotation copies the control rotation's yaw every frame. The server gets the
	// same rotation with each move from the owner, and other clients receive the resulting actor rotation.
	bUseControllerRotationYaw = true;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	UCharacterMovementComponent* Movement = GetCharacterMovement();
	Movement->bOrientRotationToMovement = false;
	Movement->bUseControllerDesiredRotation = false;
	// Matches the root motion speed of Lyra's rifle jog clips (about 600 cm/s), so feet do not slide at full
	// speed. A first value; Stage 2 tunes it.
	Movement->MaxWalkSpeed = 600.f;

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(GetRootComponent());
	// Pivot at about shoulder height, camera moved right so the character stays left of the screen centre.
	CameraBoom->SetRelativeLocation(FVector(0.0, 0.0, 60.0));
	CameraBoom->TargetArmLength = 250.f;
	CameraBoom->SocketOffset = FVector(0.0, 60.0, 10.0);
	CameraBoom->bUsePawnControlRotation = true;

	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	FollowCamera->bUsePawnControlRotation = false;

	// Lyra's rifle on Lyra's Manny: attached to weapon_r and turned -90 degrees in yaw, the muzzle points
	// forward and the hands meet the grip and the handguard (checked in Stage 2-1).
	WeaponMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("WeaponMesh"));
	WeaponMesh->SetupAttachment(GetMesh(), WeaponAttachSocket);
	WeaponMesh->SetRelativeRotation(FRotator(0.0, -90.0, 0.0));
	WeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WeaponMesh->SetGenerateOverlapEvents(false);
}
