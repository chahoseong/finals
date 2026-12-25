// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Support/FinalsNetworkTest.h"

#if ENABLE_PIE_NETWORK_TEST

#include "Camera/CameraComponent.h"
#include "Engine/NetDriver.h"
#include "Support/FinalsTestCamera.h"

/** That the camera's collision works over the network and stays the business of the player behind it. */
FINALS_NETWORK_TEST_CLASS(CollisionNetwork, "Finals.Camera")
{
	/** A wall close behind A, and not behind B, in everyone's world. */
	void AddWallBehindA()
	{
		auto Add = [](FState& State) { FinalsTests::AddBox(*State.World, FVector(-200.0, 0.0, 200.0), FVector(100.0, 400.0, 400.0)); };
		Network.ThenServer(TEXT("Add the wall"), Add).ThenClients(TEXT("Add the wall"), Add);
	}

	TEST_METHOD(WallBehindOnePlayer_MovesOnlyThatPlayersCamera)
	{
		AddWallBehindA();
		Wait(1.0);
		Network
			.ThenClient(0, [this](FState& A)
			{
				TestRunner->AddInfo(FString::Printf(TEXT("A's camera at %.1f"), FinalsTests::CameraDistance(*OwnCharacter(A))));
				ASSERT_THAT(IsTrue(FinalsTests::CameraDistance(*OwnCharacter(A)) < 150.0));
				ASSERT_THAT(IsTrue(FinalsTests::SightError(*OwnCharacter(A)) < 0.5));
				ASSERT_THAT(IsFalse(FinalsTests::CameraCutsIntoObstacle(*OwnCharacter(A))));
			})
			.ThenClient(1, [this](FState& B)
			{
				ASSERT_THAT(IsNear(FinalsTests::CameraDistance(*OwnCharacter(B)), 250.0, 0.1));
				// B's copy of A does not look for obstacles at all.
				ASSERT_THAT(IsNear(FinalsTests::CameraDistance(*OtherCharacter(B)), 250.0, 0.1));
			})
			.ThenServer([this](FState& Server)
			{
				ASSERT_THAT(IsNear(FinalsTests::CameraDistance(*ServerCharacter(Server, 0)), 250.0, 0.1));
				// Now A stands right behind B.
				Place(Server, 0, FVector(-150.0, 530.0, 100.0), 0.0);
			});
		Wait(1.0);
		Network.ThenClient(1, [this](FState& B)
		{
			ASSERT_THAT(IsNear(OtherCharacter(B)->GetActorLocation().X, -150.0, 5.0));
			ASSERT_THAT(IsNear(FinalsTests::CameraDistance(*OwnCharacter(B)), 250.0, 0.1));
		});
	}

	TEST_METHOD(AimingAndWalkingAwayFromAWall_ChangesTheViewAsUsual)
	{
		AddWallBehindA();
		Hold(0, AimAction, FInputActionValue(true), 1.0);
		Network
			.ThenClient(0, [this](FState& A)
			{
				ASSERT_THAT(IsTrue(OwnCharacter(A)->IsAiming()));
				ASSERT_THAT(IsNear(OwnCharacter(A)->GetFollowCamera()->FieldOfView, 70.f, 0.1f));
				ASSERT_THAT(IsTrue(FinalsTests::CameraDistance(*OwnCharacter(A)) < 150.0));
			})
			.ThenServer([this](FState& Server) { ASSERT_THAT(IsTrue(ServerCharacter(Server, 0)->IsAiming())); });
		Hold(0, MoveAction, FInputActionValue(FVector2D(0.0, 1.0)), 1.0);
		Wait(1.0);
		Network
			.ThenServer([this](FState& Server) { CheckWalked(*ServerCharacter(Server, 0)); })
			.ThenClient(0, [this](FState& A)
			{
				CheckWalked(*OwnCharacter(A));
				ASSERT_THAT(IsFalse(OwnCharacter(A)->IsAiming()));
				ASSERT_THAT(IsNear(FinalsTests::CameraDistance(*OwnCharacter(A)), 250.0, 0.5));
				ASSERT_THAT(IsNear(OwnCharacter(A)->GetFollowCamera()->FieldOfView, 90.f, 0.1f));
			});
	}

	TEST_METHOD(Aiming_ChangesOnlyTheAimingPlayersView)
	{
		Network
			.ThenClient(1, [this](FState& B) { Others = { OwnCharacter(B), OtherCharacter(B) }; })
			.ThenServer([this](FState& Server) { Others.Add(ServerCharacter(Server, 0)); });
		// Checked while A holds the button: the others soon learn that A has let go.
		Hold(0, AimAction, FInputActionValue(true), 1.0, [this](FState& A)
		{
			AimDistance = FinalsTests::CameraDistance(*OwnCharacter(A));
			AimFieldOfView = OwnCharacter(A)->GetFollowCamera()->FieldOfView;
			OthersAiming = 0;
			for (const TWeakObjectPtr<AFinalsCharacter>& Other : Others)
			{
				OthersAiming += Other->IsAiming();
				OthersMoved += !FMath::IsNearlyEqual(FinalsTests::CameraDistance(*Other), 250.0, 0.1) || !FMath::IsNearlyEqual(Other->GetFollowCamera()->FieldOfView, 90.f, 0.1f);
			}
		});
		Network.Then([this]()
		{
			ASSERT_THAT(IsNear(AimDistance, 150.0, 0.1));
			ASSERT_THAT(IsNear(AimFieldOfView, 70.f, 0.1f));
			// B's copy of A and the server's know that A aims, and still leave its camera alone. So does B's own.
			ASSERT_THAT(AreEqual(2, OthersAiming));
			ASSERT_THAT(AreEqual(0, OthersMoved));
		});
	}

	TArray<TWeakObjectPtr<AFinalsCharacter>> Others;
	int32 OthersAiming = 0;
	int32 OthersMoved = 0;
	double AimDistance = 0.0;
	float AimFieldOfView = 0.f;

	TEST_METHOD(LosingAndRegainingControl_LeavesNothingOfTheAimingView)
	{
		auto CheckNormalView = [this](const AFinalsCharacter& Character)
		{
			ASSERT_THAT(IsNear(FinalsTests::CameraDistance(Character), 250.0, 0.1));
			ASSERT_THAT(IsNear(Character.GetFollowCamera()->FieldOfView, 90.f, 0.1f));
		};
		Network
			.ThenClient(0, [this](FState& A) { Lost = OwnCharacter(A); })
			.ThenServer([this](FState& Server) { ServerLost = ServerCharacter(Server, 0); });
		// The server takes the character away while A still holds the button.
		Hold(0, AimAction, FInputActionValue(true), 1.0, [this](FState& A)
		{
			if (AController* Controller = ServerLost->GetController(); Controller && OwnCharacter(A) && Lost->GetFollowCamera()->FieldOfView < 70.1f)
			{
				bAimedWhenLost = true;
				Controller->UnPossess();
			}
		});
		Network.UntilClient(TEXT("A has no character"), 0, [this](FState& A) { return !OwnCharacter(A); });
		Wait(0.2);
		Network
			.ThenClient(0, [this, CheckNormalView](FState& A)
			{
				ASSERT_THAT(IsTrue(bAimedWhenLost));
				ASSERT_THAT(IsFalse(Lost->IsAiming()));
				CheckNormalView(*Lost);
			})
			.ThenServer(TEXT("Give it back"), [this](FState& Server) { Server.ClientConnections[0]->PlayerController->Possess(ServerLost.Get()); })
			.UntilClient(TEXT("A has it back"), 0, [this](FState& A) { return OwnCharacter(A) == Lost.Get(); })
			.ThenClient(0, [this, CheckNormalView](FState& A) { CheckNormalView(*Lost); });
	}

	TWeakObjectPtr<AFinalsCharacter> Lost;
	TWeakObjectPtr<AFinalsCharacter> ServerLost;
	bool bAimedWhenLost = false;

	TEST_METHOD(BadConnection_DoesNotLetTheCameraIntoAWall)
	{
		auto Worsen = [](FState& State)
		{
			FPacketSimulationSettings Settings;
			Settings.PktLag = 100;
			Settings.PktLagVariance = 20;
			Settings.PktLoss = 2;
			State.World->GetNetDriver()->SetPacketSimulationSettings(Settings);
		};
		AddWallBehindA();
		Network.ThenServer(Worsen).ThenClients(Worsen);
		Wait(0.5);

		// Walks along the wall. On the way the server moves A back, which A's client learns late.
		Hold(0, MoveAction, FInputActionValue(FVector2D(1.0, 0.0)), 0.2, [this](FState& A) { CheckCameraFrame(A); });
		Network.ThenServer([this](FState& Server) { ServerCharacter(Server, 0)->TeleportTo(FVector(-60.0, -100.0, 92.0), FRotator::ZeroRotator); });
		Hold(0, MoveAction, FInputActionValue(FVector2D(1.0, 0.0)), 1.0, [this](FState& A) { CheckCameraFrame(A); });
		Network.Then([this]()
		{
			TestRunner->AddInfo(FString::Printf(TEXT("%d frames, %d corrections, cut into the wall in %d, moved back at most %.0f cm/s"), Frames, Corrections, Cuts, FastestReturn));
			ASSERT_THAT(IsTrue(Corrections > 0));
			ASSERT_THAT(AreEqual(0, Cuts));
			ASSERT_THAT(IsTrue(FastestReturn < 1500.0));
		});
	}

	int32 Frames = 0;
	int32 Corrections = 0;
	int32 Cuts = 0;
	double FastestReturn = 0.0;
	double LastDistance = 0.0;
	FVector LastLocation = FVector::ZeroVector;

	void CheckCameraFrame(FState& A)
	{
		const AFinalsCharacter& Character = *OwnCharacter(A);
		const double Distance = FinalsTests::CameraDistance(Character);
		if (Frames++ > 0)
		{
			Cuts += FinalsTests::CameraCutsIntoObstacle(Character);
			Corrections += FVector::Dist(Character.GetActorLocation(), LastLocation) > 30.0;
			FastestReturn = FMath::Max(FastestReturn, (Distance - LastDistance) / A.World->GetDeltaSeconds());
		}
		LastDistance = Distance;
		LastLocation = Character.GetActorLocation();
	}
};

#endif // ENABLE_PIE_NETWORK_TEST
