// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "FinalsCharacterMovementComponent.generated.h"

class AFinalsCharacter;

/**
 * Movement with precision aiming, predicted by the owner and repeated by the server.
 *
 * Whether the player holds the aim button is an input of each move, like the acceleration. The owner stores
 * it in the saved move and sends it in a flag bit the engine's move packet already has. The server sets it
 * from that bit before it repeats the move, and the owner from the saved move before it replays one after a
 * correction, so every run of a move uses the aim that move was made with. That is the engine's own pattern
 * for crouching (bWantsToCrouch / bIsCrouched).
 *
 * The client sends the wish only. Whether the character can aim and how fast it may then go, each side works
 * out for itself.
 */
UCLASS()
class UFinalsCharacterMovementComponent : public UCharacterMovementComponent
{
	GENERATED_BODY()

public:
	/** The owning player's wish. Takes effect with the next move, if the character can aim. */
	void SetWantsToAim(bool bWants) { bWantsToAim = bWants; }
	bool WantsToAim() const { return bWantsToAim; }

	virtual float GetMaxSpeed() const override;
	virtual void ApplyVelocityBraking(float DeltaTime, float Friction, float BrakingDeceleration) override;
	virtual void UpdateCharacterStateBeforeMovement(float DeltaSeconds) override;
	virtual FNetworkPredictionData_Client* GetPredictionData_Client() const override;

protected:
	virtual void UpdateFromCompressedFlags(uint8 Flags) override;
	virtual bool ClientUpdatePositionAfterServerUpdate() override;

	/** Highest ground speed (cm/s) while aiming, in every direction. */
	UPROPERTY(EditDefaultsOnly, Category = "Aiming", meta = (ClampMin = "0", ForceUnits = "cm/s"))
	float MaxWalkSpeedAiming = 300.f;

	/**
	 * How fast (cm/s^2) a character that starts to aim while running slows to MaxWalkSpeedAiming. The
	 * engine's braking, meant for stopping, would take about 0.03 s from 600 to 300 cm/s.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Aiming", meta = (ClampMin = "1", ForceUnits = "cm/s^2"))
	float AimingDeceleration = 2000.f;

private:
	bool bWantsToAim = false;
};
