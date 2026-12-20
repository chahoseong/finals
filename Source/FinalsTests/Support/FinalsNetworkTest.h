// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CQTest.h"
#include "Components/PIENetworkComponent.h"

#if ENABLE_PIE_NETWORK_TEST

#include "Character/FinalsCharacter.h"
#include "EngineUtils.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "Support/FinalsTestObstacles.h"

/**
 * The start of every multiplayer test: a dedicated server and two clients, A (0) and B (1), in the editor's
 * process, on an empty floor. Each has its own world. A stands at the origin and B 5 m to the right of A, both
 * looking along +X.
 *
 * Steps run in the order in which a test adds them to Network, not while the test method itself runs.
 */
template <typename Derived, typename AsserterType>
struct TFinalsNetworkTest : public TTest<Derived, AsserterType>
{
	using FState = FBasePIENetworkComponentState;

	FPIENetworkComponent<FState> Network{ this->TestRunner, this->TestCommandBuilder, this->bInitializing };
	double Until = 0.0;

	static constexpr const TCHAR* MoveAction = TEXT("/Game/Finals/Input/IA_Move.IA_Move");
	static constexpr const TCHAR* AimAction = TEXT("/Game/Finals/Input/IA_Aim.IA_Aim");

	BEFORE_EACH()
	{
		// The engine's network tests play an unsaved, empty map, and the floor is not replicated. Both are known.
		this->TestRunner->AddExpectedMessagePlain(TEXT("NOT Supported"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		this->TestRunner->AddExpectedMessagePlain(TEXT("RegisterNetGUID_Client: Guid with pathname"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

		FNetworkComponentBuilder<FState>()
			.WithClients(2)
			.AsDedicatedServer()
			.WithGameInstanceClass(UGameInstance::StaticClass())
			.WithGameMode(LoadClass<AGameModeBase>(nullptr, TEXT("/Game/Finals/Game/B_FinalsGameMode.B_FinalsGameMode_C")))
			.Build(Network);

		Network
			.ThenServer(TEXT("Add the floor"), [this](FState& Server) { AddFloor(Server); })
			.ThenClients(TEXT("Add the floor"), [this](FState& Client) { AddFloor(Client); })
			.UntilClients(TEXT("Both characters exist"), [this](FState& Client) { return OwnCharacter(Client) && OtherCharacter(Client); })
			.ThenServer(TEXT("Place the players"), [this](FState& Server)
			{
				Place(Server, 0, FVector(0.0, 0.0, 100.0), 0.0);
				Place(Server, 1, FVector(0.0, 500.0, 100.0), 0.0);
			});
		Wait(1.0);
	}

	static void AddFloor(FState& State)
	{
		FinalsTests::AddBox(*State.World, FVector(0.0, 0.0, -50.0), FVector(20000.0, 20000.0, 100.0));
	}

	static APlayerController* Controller(FState& Client) { return Client.World->GetFirstPlayerController(); }

	static AFinalsCharacter* OwnCharacter(FState& Client)
	{
		APlayerController* PlayerController = Controller(Client);
		return PlayerController ? PlayerController->GetPawn<AFinalsCharacter>() : nullptr;
	}

	static AFinalsCharacter* OtherCharacter(FState& Client)
	{
		for (TActorIterator<AFinalsCharacter> It(Client.World); It; ++It)
		{
			if (*It != OwnCharacter(Client))
			{
				return *It;
			}
		}
		return nullptr;
	}

	static AFinalsCharacter* ServerCharacter(FState& Server, int32 ClientIndex)
	{
		return Server.ClientConnections[ClientIndex]->PlayerController->GetPawn<AFinalsCharacter>();
	}

	/** Teleports a player on the server. Their client follows through the normal position correction. */
	static void Place(FState& Server, int32 ClientIndex, const FVector& Location, double Yaw)
	{
		ServerCharacter(Server, ClientIndex)->TeleportTo(Location, FRotator(0.0, Yaw, 0.0));
		Server.ClientConnections[ClientIndex]->PlayerController->ClientSetRotation(FRotator(0.0, Yaw, 0.0));
	}

	void Wait(double Seconds)
	{
		Network
			.Then([this, Seconds]() { Until = FPlatformTime::Seconds() + Seconds; })
			.Until(TEXT("Wait"), [this]() { return FPlatformTime::Seconds() >= Until; });
	}

	/** Feeds an input action on one client, as its device would, for some time. EachFrame may check things. */
	void Hold(int32 ClientIndex, const TCHAR* Action, const FInputActionValue& Value, double Seconds, TFunction<void(FState&)> EachFrame = nullptr)
	{
		Network.Then([this, Seconds]() { Until = FPlatformTime::Seconds() + Seconds; });
		Network.UntilClient(TEXT("Hold input"), ClientIndex, [this, Action, Value, EachFrame](FState& Client)
		{
			UInputAction* InputAction = LoadObject<UInputAction>(nullptr, Action);
			Controller(Client)->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>()->InjectInputForAction(InputAction, Value, {}, {});
			if (EachFrame)
			{
				EachFrame(Client);
			}
			return FPlatformTime::Seconds() >= Until;
		});
	}

	/** The character has walked straight ahead from the origin for about a second. */
	void CheckWalked(const AFinalsCharacter& Character)
	{
		// About 6 m in a second, less the time to speed up.
		this->TestRunner->AddInfo(FString::Printf(TEXT("Walked to %s"), *Character.GetActorLocation().ToCompactString()));
		ASSERT_THAT(IsTrue(Character.GetActorLocation().X > 400.0 && Character.GetActorLocation().X < 700.0));
		ASSERT_THAT(IsNear(Character.GetActorLocation().Y, 0.0, 5.0));
	}
};

/** Begins a test class like TEST_CLASS, with TFinalsNetworkTest as its start. */
#define FINALS_NETWORK_TEST_CLASS(_ClassName, _TestDir) TEST_CLASS_WITH_BASE_AND_FLAGS(_ClassName, _TestDir, TFinalsNetworkTest, NetworkTestContext)

#endif // ENABLE_PIE_NETWORK_TEST
