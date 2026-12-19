// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Game/FinalsGameMode.h"

#include "Engine/NetConnection.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/PlayerState.h"

DEFINE_LOG_CATEGORY_STATIC(LogFinalsGameMode, Log, All);

namespace FinalsGameMode
{
	static FString DescribePlayer(const AController* Controller)
	{
		if (!Controller)
		{
			return TEXT("<none>");
		}
		const APlayerState* PlayerState = Controller->GetPlayerState<APlayerState>();
		const APlayerController* PlayerController = Cast<APlayerController>(Controller);
		UNetConnection* Connection = PlayerController ? PlayerController->GetNetConnection() : nullptr;
		const FString Address = Connection ? Connection->LowLevelGetRemoteAddress(true) : FString(TEXT("local"));
		return FString::Printf(TEXT("%s (id %d, controller %s, connection %s)"),
			PlayerState ? *PlayerState->GetPlayerName() : TEXT("?"),
			PlayerState ? PlayerState->GetPlayerId() : -1,
			*Controller->GetName(),
			*Address);
	}
}

AFinalsGameMode::AFinalsGameMode()
{
	// Players spawn as soon as they join. Match flow is Stage 4.
	bStartPlayersAsSpectators = false;
}

void AFinalsGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	UE_LOG(LogFinalsGameMode, Log, TEXT("Joined: %s. Players: %d"), *FinalsGameMode::DescribePlayer(NewPlayer), GetNumPlayers());
}

void AFinalsGameMode::Logout(AController* Exiting)
{
	UE_LOG(LogFinalsGameMode, Log, TEXT("Left: %s"), *FinalsGameMode::DescribePlayer(Exiting));
	Super::Logout(Exiting);
}

AActor* AFinalsGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
	// The engine picks a random free start. Taking them in a fixed order (by tag, then name) puts the first
	// two players on the starts the map lays out for them, facing each other.
	TArray<APlayerStart*> Starts;
	for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
	{
		Starts.Add(*It);
	}
	Starts.Sort([](const APlayerStart& A, const APlayerStart& B)
	{
		const int32 ByTag = A.PlayerStartTag.Compare(B.PlayerStartTag);
		return ByTag != 0 ? ByTag < 0 : A.GetName() < B.GetName();
	});

	for (APlayerStart* Start : Starts)
	{
		bool bTaken = false;
		for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
		{
			const APawn* Pawn = It->Get() ? It->Get()->GetPawn() : nullptr;
			if (It->Get() != Player && Pawn && FVector::Dist2D(Pawn->GetActorLocation(), Start->GetActorLocation()) < OccupiedStartRadius)
			{
				bTaken = true;
				break;
			}
		}
		if (!bTaken)
		{
			return Start;
		}
	}
	return Super::ChoosePlayerStart_Implementation(Player);
}

void AFinalsGameMode::RestartPlayerAtPlayerStart(AController* NewPlayer, AActor* StartSpot)
{
	Super::RestartPlayerAtPlayerStart(NewPlayer, StartSpot);

	const APawn* Pawn = NewPlayer ? NewPlayer->GetPawn() : nullptr;
	UE_LOG(LogFinalsGameMode, Log, TEXT("Possessed: %s -> %s at %s"),
		*FinalsGameMode::DescribePlayer(NewPlayer),
		Pawn ? *Pawn->GetName() : TEXT("<no pawn>"),
		StartSpot ? *StartSpot->GetName() : TEXT("<no start>"));
}
