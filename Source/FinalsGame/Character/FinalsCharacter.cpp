// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Character/FinalsCharacter.h"

#include "Camera/CameraComponent.h"
#include "Camera/FinalsSpringArmComponent.h"
#include "Character/FinalsCharacterMovementComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Net/UnrealNetwork.h"

const FName AFinalsCharacter::WeaponAttachSocket(TEXT("weapon_r"));

AFinalsCharacter::AFinalsCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UFinalsCharacterMovementComponent>(ACharacter::CharacterMovementComponentName))
{
	// The capsule and mesh offset fit the UE5 Mannequin, whose origin is between its feet.
	GetCapsuleComponent()->InitCapsuleSize(40.f, 90.f);
	GetMesh()->SetRelativeLocationAndRotation(FVector(0.0, 0.0, -90.0), FRotator(0.0, -90.0, 0.0));

	// Characters walking behind a player do not push that player's camera.
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	GetMesh()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);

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

	CameraBoom = CreateDefaultSubobject<UFinalsSpringArmComponent>(TEXT("CameraBoom"));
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

void AFinalsCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(AFinalsCharacter, bIsAiming, COND_SimulatedOnly);
}

UFinalsCharacterMovementComponent* AFinalsCharacter::GetFinalsMovement() const
{
	return Cast<UFinalsCharacterMovementComponent>(GetCharacterMovement());
}

void AFinalsCharacter::SetWantsToAim(bool bWants)
{
	if (UFinalsCharacterMovementComponent* Movement = GetFinalsMovement())
	{
		Movement->SetWantsToAim(bWants);
	}
}

void AFinalsCharacter::NotifyControllerChanged()
{
	Super::NotifyControllerChanged();

	// Nobody's aim carries over to the next controller, or stays on a character left without one, which makes
	// no more moves that would end it.
	SetWantsToAim(false);
	if (GetLocalRole() != ROLE_SimulatedProxy)
	{
		bIsAiming = false;
	}
}

void AFinalsCharacter::BeginPlay()
{
	Super::BeginPlay();
	NormalArmLength = CameraBoom->TargetArmLength;
	NormalFieldOfView = FollowCamera->FieldOfView;
}

void AFinalsCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (IsLocallyControlled())
	{
		UpdateAimView(DeltaSeconds);
	}
}

void AFinalsCharacter::UpdateAimView(float DeltaSeconds)
{
	const float Target = bIsAiming ? 1.f : 0.f;
	AimViewProgress = AimViewTime > 0.f ? FMath::FInterpConstantTo(AimViewProgress, Target, DeltaSeconds, 1.f / AimViewTime) : Target;

	const float Alpha = GetAimViewAlpha();
	CameraBoom->TargetArmLength = FMath::Lerp(NormalArmLength, AimArmLength, Alpha);
	FollowCamera->SetFieldOfView(FMath::Lerp(NormalFieldOfView, AimFieldOfView, Alpha));
}

float AFinalsCharacter::GetAimViewAlpha() const
{
	return FMath::SmoothStep(0.f, 1.f, AimViewProgress);
}
