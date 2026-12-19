// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Player/FinalsPlayerController.h"

#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/Pawn.h"
#include "InputActionValue.h"

DEFINE_LOG_CATEGORY_STATIC(LogFinalsPlayerController, Log, All);

void AFinalsPlayerController::BeginPlay()
{
	Super::BeginPlay();

	// The server also has a controller for every remote player, but no local player and no input.
	if (!IsLocalPlayerController())
	{
		return;
	}
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetLocalPlayer()))
	{
		if (DefaultMappingContext)
		{
			Subsystem->AddMappingContext(DefaultMappingContext, 0);
		}
		else
		{
			UE_LOG(LogFinalsPlayerController, Error, TEXT("%s has no DefaultMappingContext; the player cannot move."), *GetClass()->GetName());
		}
	}
}

void AFinalsPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	if (UEnhancedInputComponent* Input = Cast<UEnhancedInputComponent>(InputComponent))
	{
		if (MoveAction)
		{
			Input->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ThisClass::Move);
		}
		if (LookAction)
		{
			Input->BindAction(LookAction, ETriggerEvent::Triggered, this, &ThisClass::Look);
		}
	}
}

void AFinalsPlayerController::Move(const FInputActionValue& Value)
{
	APawn* ControlledPawn = GetPawn();
	if (!ControlledPawn)
	{
		return;
	}

	// Only the yaw of the view decides the ground direction. With the pitch included, looking down would
	// tilt "forward" into the floor and the character would walk slower.
	const FRotator YawOnly(0.0, GetControlRotation().Yaw, 0.0);
	const FRotationMatrix Basis(YawOnly);
	const FVector2D Axis = Value.Get<FVector2D>();

	// The movement component normalizes the summed input, so diagonals are not faster than straight lines.
	ControlledPawn->AddMovementInput(Basis.GetUnitAxis(EAxis::X), Axis.Y);
	ControlledPawn->AddMovementInput(Basis.GetUnitAxis(EAxis::Y), Axis.X);
}

void AFinalsPlayerController::Look(const FInputActionValue& Value)
{
	const FVector2D Axis = Value.Get<FVector2D>();
	AddYawInput(Axis.X);
	// The project keeps the legacy input scales (DefaultInput.ini), whose pitch scale is negative.
	// Negating here makes moving the mouse up look up.
	AddPitchInput(-Axis.Y);
}
