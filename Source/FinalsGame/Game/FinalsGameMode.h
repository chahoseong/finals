// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "FinalsGameMode.generated.h"

/**
 * Spawns one character per player and records who controls which character.
 *
 * Exists only on the server. The pawn and controller classes are set in the Blueprint subclass, so that
 * this class does not reference any content.
 */
UCLASS()
class AFinalsGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AFinalsGameMode();

	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;
	virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;
	virtual void RestartPlayerAtPlayerStart(AController* NewPlayer, AActor* StartSpot) override;

protected:
	/**
	 * A player start counts as taken while another player's pawn stands within this distance (cm), so two
	 * characters never spawn on top of each other.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Spawn")
	float OccupiedStartRadius = 200.f;
};
