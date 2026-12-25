// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "FinalsPlayerController.generated.h"

class AFinalsCharacter;
class UInputAction;
class UInputMappingContext;
class UUserWidget;
struct FInputActionValue;

/**
 * Turns the local player's input into movement and view rotation for the possessed character.
 *
 * Input exists only where the controller is local: on the owning client (and on a listen server's host).
 * The server never sees keys; it receives the movement the client's CharacterMovementComponent sends,
 * together with the control rotation, and repeats the move with them.
 */
UCLASS()
class FINALSGAME_API AFinalsPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	/** Asked for every picture of this player's view: leaves out their own character when it would fill it. */
	virtual void UpdateHiddenComponents(const FVector& ViewLocation, TSet<FPrimitiveComponentId>& HiddenComponents) override;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif

protected:
	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual void PostProcessInput(const float DeltaTime, const bool bGamePaused) override;

	void Move(const FInputActionValue& Value);
	void Look(const FInputActionValue& Value);

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputMappingContext> DefaultMappingContext;

	/** 2D axis. X: right (+) / left (-), Y: forward (+) / back (-). */
	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> MoveAction;

	/** 2D axis. X: turn right (+), Y: look up (+). */
	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> LookAction;

	/** Button, held to aim. */
	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> AimAction;

	/**
	 * The root of the local player's UI, shown for as long as the controller exists, whichever character they have.
	 * What the UI consists of is up to this widget.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "UI")
	TSubclassOf<UUserWidget> HUDWidgetClass;

	/**
	 * The player's own character and weapon disappear from their view when an obstacle pushes the camera closer
	 * to the middle of the body than this (cm). Nobody else notices.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Camera")
	float HideCharacterDistance = 50.f;

	/** They come back at this distance. Larger than the other, so that they do not flicker in between. */
	UPROPERTY(EditDefaultsOnly, Category = "Camera")
	float ShowCharacterDistance = 60.f;

private:
	UPROPERTY(Transient)
	TObjectPtr<UUserWidget> HUDWidget;

	/** Without a HUD the game goes on, and the log says why there is none. */
	void CreateHUD();

	bool bCharacterHidden = false;
};
