// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Player/FinalsPlayerController.h"

#include "Blueprint/UserWidget.h"
#include "Character/FinalsCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/Pawn.h"
#include "InputActionValue.h"
#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "FinalsPlayerController"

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
	CreateHUD();
}

void AFinalsPlayerController::CreateHUD()
{
	if (!HUDWidgetClass)
	{
		UE_LOG(LogFinalsPlayerController, Error, TEXT("%s has no HUDWidgetClass; the player has no UI."), *GetClass()->GetName());
		return;
	}
	HUDWidget = CreateWidget<UUserWidget>(this, HUDWidgetClass);
	if (!HUDWidget)
	{
		UE_LOG(LogFinalsPlayerController, Error, TEXT("%s could not create its HUD from %s; the player has no UI."), *GetClass()->GetName(), *HUDWidgetClass->GetName());
		return;
	}
	// Not what AddToPlayerScreen returns: that is true even when the viewport did not take the widget.
	HUDWidget->AddToPlayerScreen();
	if (!HUDWidget->IsInViewport())
	{
		UE_LOG(LogFinalsPlayerController, Error, TEXT("%s could not add its HUD %s to the screen; the player has no UI."), *GetClass()->GetName(), *HUDWidgetClass->GetName());
		HUDWidget = nullptr;
	}
}

#if WITH_EDITOR
EDataValidationResult AFinalsPlayerController::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult Result = Super::IsDataValid(Context);
	if (!HUDWidgetClass)
	{
		Context.AddError(LOCTEXT("NoHUDWidgetClass", "HUDWidgetClass is not set; the player would have no UI."));
		return EDataValidationResult::Invalid;
	}
	if (HUDWidgetClass->HasAnyClassFlags(CLASS_Abstract))
	{
		Context.AddError(FText::Format(LOCTEXT("AbstractHUDWidgetClass", "HUDWidgetClass {0} is abstract and cannot be created; the player would have no UI."), FText::FromString(HUDWidgetClass->GetName())));
		return EDataValidationResult::Invalid;
	}
	return Result;
}
#endif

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
		if (AimAction)
		{
			Input->BindActionValue(AimAction);
		}
	}
}

void AFinalsPlayerController::PostProcessInput(const float DeltaTime, const bool bGamePaused)
{
	Super::PostProcessInput(DeltaTime, bGamePaused);

	// Aiming lasts as long as the button is down, so this copies the button's state every frame instead of
	// reacting to presses and releases. There is no release to miss when the window loses the focus (the
	// engine then clears all keys) or the player gets another character while holding the button.
	const UEnhancedInputComponent* Input = Cast<UEnhancedInputComponent>(InputComponent);
	if (AFinalsCharacter* FinalsCharacter = GetPawn<AFinalsCharacter>(); Input && AimAction && FinalsCharacter)
	{
		FinalsCharacter->SetWantsToAim(Input->GetBoundActionValue(AimAction).Get<bool>());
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

void AFinalsPlayerController::UpdateHiddenComponents(const FVector& ViewLocation, TSet<FPrimitiveComponentId>& HiddenComponents)
{
	const AFinalsCharacter* FinalsCharacter = GetPawn<AFinalsCharacter>();
	if (!FinalsCharacter || GetViewTarget() != FinalsCharacter)
	{
		bCharacterHidden = false;
		return;
	}

	const FVector Middle = FinalsCharacter->GetActorLocation();
	const FVector HalfHeight(0.0, 0.0, FinalsCharacter->GetCapsuleComponent()->GetScaledCapsuleHalfHeight_WithoutHemisphere());
	const double Distance = FMath::PointDistToSegment(ViewLocation, Middle - HalfHeight, Middle + HalfHeight);
	bCharacterHidden = Distance < (bCharacterHidden ? ShowCharacterDistance : HideCharacterDistance);
	if (bCharacterHidden)
	{
		HiddenComponents.Add(FinalsCharacter->GetMesh()->GetPrimitiveSceneId());
		HiddenComponents.Add(FinalsCharacter->GetWeaponMesh()->GetPrimitiveSceneId());
	}
}

#undef LOCTEXT_NAMESPACE
