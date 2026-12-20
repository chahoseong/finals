// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"

#include "Camera/CameraComponent.h"
#include "Character/FinalsCharacter.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "GameFramework/SpringArmComponent.h"
#include "Math/RandomStream.h"
#include "Player/FinalsPlayerController.h"
#include "Support/FinalsTestCamera.h"
#include "Support/FinalsTestObstacles.h"
#include "Tests/AutomationCommon.h"

/**
 * The local player's camera among obstacles, in a small world that the test steps frame by frame.
 *
 * The player stands at the origin and looks along +X unless a test turns them, so the camera is at -X and the
 * right shoulder at +Y. Distances are in cm.
 */
TEST_CLASS(Collision, "Finals.Camera")
{
	static constexpr float Frame = 1.f / 60.f;

	TUniquePtr<FTestWorldWrapper> TestWorld;
	UWorld* World = nullptr;
	AFinalsPlayerController* Player = nullptr;
	AFinalsCharacter* Character = nullptr;

	/** The distances the character's camera keeps when nothing is in its way. */
	double NormalDistance = 0.0;
	double AimDistance = 0.0;

	BEFORE_EACH()
	{
		// The camera needs no mesh, and the C++ class has none.
		TestRunner->AddExpectedMessagePlain(TEXT("GetSocketInfoByName(weapon_r): No SkeletalMesh"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

		StartWorld();
		Step(30);
		NormalDistance = Distance();
		Aim(true);
		Step(30);
		AimDistance = Distance();
		Aim(false);
		Step(30);
		ASSERT_THAT(IsNear(Distance(), NormalDistance, 0.1));
		ASSERT_THAT(IsTrue(AimDistance < NormalDistance));
	}

	AFTER_EACH()
	{
		TestWorld.Reset();
	}

	void StartWorld()
	{
		TestWorld = MakeUnique<FTestWorldWrapper>();
		TestWorld->CreateTestWorld(EWorldType::Game);
		World = TestWorld->GetTestWorld();
		TestWorld->BeginPlayInTestWorld();
		FinalsTests::AddBox(*World, FVector(0.0, 0.0, -50.0), FVector(20000.0, 20000.0, 100.0));
		Player = World->SpawnActor<AFinalsPlayerController>();
		Player->SetAsLocalPlayerController();
		Character = World->SpawnActor<AFinalsCharacter>(FVector(0.0, 0.0, 92.0), FRotator::ZeroRotator);
		Player->Possess(Character);
	}

	// What the player does ---------------------------------------------------------------------------

	void Step(int32 Frames = 1, float DeltaTime = Frame)
	{
		for (int32 Index = 0; Index < Frames; ++Index)
		{
			TestWorld->TickTestWorld(DeltaTime);
		}
	}

	void Look(double Yaw, double Pitch) { Player->SetControlRotation(FRotator(Pitch, Yaw, 0.0)); }
	void Aim(bool bAim) { Character->SetWantsToAim(bAim); }

	// Where the camera is ----------------------------------------------------------------------------

	double Distance() const { return FinalsTests::CameraDistance(*Character); }
	double SightError() const { return FinalsTests::SightError(*Character); }
	bool CutsIntoObstacle() const { return FinalsTests::CameraCutsIntoObstacle(*Character); }

	/** Whether the player's own character is left out of their view. */
	bool IsCharacterHidden()
	{
		TSet<FPrimitiveComponentId> Hidden;
		Player->UpdateHiddenComponents(Character->GetFollowCamera()->GetComponentLocation(), Hidden);
		return Hidden.Num() > 0;
	}

	/** Reports a failed expectation and carries on, so that one run shows everything that is wrong. */
	void Expect(bool bMet, const TCHAR* What)
	{
		if (!bMet)
		{
			TestRunner->AddError(FString::Printf(TEXT("Expected: %s"), What));
		}
	}

	// Tests ------------------------------------------------------------------------------------------

	TEST_METHOD(WallBehind_KeepsTheLineOfSight)
	{
		for (const double WallDistance : { 200.0, 120.0, 60.0 })
		{
			AActor* Wall = FinalsTests::AddBox(*World, FVector(-WallDistance - 50.0, 0.0, 200.0), FVector(100.0, 2000.0, 400.0));
			Step(60);
			TestRunner->AddInfo(FString::Printf(TEXT("Wall at %.0f: distance %.1f, line of sight off by %.1f"), WallDistance, Distance(), SightError()));
			Expect(Distance() < WallDistance, TEXT("in front of the wall"));
			Expect(Distance() > WallDistance - 40.0, TEXT("no closer than needed"));
			Expect(SightError() < 0.5, TEXT("still looks along the same line"));
			Expect(!CutsIntoObstacle(), TEXT("does not cut into the wall"));
			Wall->Destroy();
			Step(120);
		}
	}

	TEST_METHOD(WallAtTheRightShoulder_MovesTheCameraSidewaysOnly)
	{
		FinalsTests::AddBox(*World, FVector(0.0, 45.0 + 50.0, 200.0), FVector(2000.0, 100.0, 400.0));
		Step(60);
		TestRunner->AddInfo(FString::Printf(TEXT("Distance %.1f, to the right of the shoulder %.1f"), Distance(), FinalsTests::CameraFromShoulder(*Character).Y));
		Expect(FMath::IsNearlyEqual(Distance(), NormalDistance, 1.0), TEXT("keeps its distance"));
		Expect(Character->GetFollowCamera()->GetComponentLocation().Y > 0.0 && Character->GetFollowCamera()->GetComponentLocation().Y < 45.0, TEXT("between the character's middle and the wall"));
		Expect(!CutsIntoObstacle(), TEXT("does not cut into the wall"));
	}

	TEST_METHOD(ObstacleGone_ReturnsSmoothly)
	{
		AActor* Wall = FinalsTests::AddBox(*World, FVector(-110.0, 0.0, 200.0), FVector(100.0, 2000.0, 400.0));
		Step(60);
		const double Start = Distance();
		Wall->Destroy();

		double Previous = Start;
		double LargestStep = 0.0;
		bool bTurnedBack = false;
		for (int32 Index = 0; Index < 90; ++Index)
		{
			Step();
			LargestStep = FMath::Max(LargestStep, Distance() - Previous);
			bTurnedBack |= Distance() < Previous - 0.01 || Distance() > NormalDistance + 0.01;
			Previous = Distance();
		}
		TestRunner->AddInfo(FString::Printf(TEXT("From %.1f to %.1f, at most %.1f in a frame"), Start, Distance(), LargestStep));
		Expect(Start < NormalDistance * 0.5, TEXT("the wall was in the way"));
		Expect(LargestStep < NormalDistance * 0.1, TEXT("no jump"));
		Expect(!bTurnedBack, TEXT("neither turns back nor overshoots"));
		Expect(FMath::IsNearlyEqual(Distance(), NormalDistance, 1.0), TEXT("is back after 1.5 s"));
	}

	TEST_METHOD(AimingWhilePulledIn_ReturnsToTheViewOfTheMoment)
	{
		const FVector WallCenter(-150.0, 0.0, 200.0);
		const FVector WallSize(100.0, 2000.0, 400.0);

		AActor* Wall = FinalsTests::AddBox(*World, WallCenter, WallSize);
		Step(60);
		const double PulledIn = Distance();
		const float NormalFov = Character->GetFollowCamera()->FieldOfView;
		Aim(true);
		Step(60);
		Expect(FMath::IsNearlyEqual(Distance(), PulledIn, 8.0), TEXT("aiming does not move a camera that is closer already"));
		Expect(Character->GetFollowCamera()->FieldOfView < NormalFov - 5.f, TEXT("aiming still narrows the view"));
		Wall->Destroy();
		Step(90);
		Expect(FMath::IsNearlyEqual(Distance(), AimDistance, 1.0), TEXT("returns to the aiming distance"));

		Wall = FinalsTests::AddBox(*World, WallCenter, WallSize);
		Step(60);
		Aim(false);
		Step(60);
		Wall->Destroy();
		Step(90);
		Expect(FMath::IsNearlyEqual(Distance(), NormalDistance, 1.0), TEXT("returns to the normal distance"));
	}

	TEST_METHOD(FrameRate_DoesNotChangeTheReturn)
	{
		TArray<TArray<double>> Distances;
		for (const int32 Rate : { 30, 60, 120 })
		{
			AActor* Wall = FinalsTests::AddBox(*World, FVector(-110.0, 0.0, 200.0), FVector(100.0, 2000.0, 400.0));
			Step(Rate, 1.f / Rate);
			Wall->Destroy();
			TArray<double>& Samples = Distances.AddDefaulted_GetRef();
			FString Text;
			for (int32 Index = 0; Index < 10; ++Index)
			{
				Step(Rate / 10, 1.f / Rate);
				Samples.Add(Distance());
				Text += FString::Printf(TEXT(" %.0f"), Distance());
			}
			TestRunner->AddInfo(FString::Printf(TEXT("%d fps, every 0.1 s:%s"), Rate, *Text));
			Step(Rate, 1.f / Rate);
		}
		for (int32 Index = 0; Index < 10; ++Index)
		{
			Expect(FMath::Abs(Distances[0][Index] - Distances[1][Index]) < 10.0, TEXT("30 and 60 fps agree"));
			Expect(FMath::Abs(Distances[2][Index] - Distances[1][Index]) < 10.0, TEXT("120 and 60 fps agree"));
		}
	}

	TEST_METHOD(AnotherCharacterBehind_DoesNotPushTheCamera)
	{
		World->SpawnActor<AFinalsCharacter>(FVector(-120.0, 30.0, 92.0), FRotator::ZeroRotator);
		Step(30);
		Expect(FMath::IsNearlyEqual(Distance(), NormalDistance, 0.1), TEXT("keeps its distance"));
		Expect(SightError() < 0.1, TEXT("still looks along the same line"));
	}

	TEST_METHOD(WalkingPastAPillar_DoesNotJump)
	{
		// Walks to the right. The pillar comes between the character and the camera on the way.
		FinalsTests::AddBox(*World, FVector(-120.0, 400.0, 200.0), FVector(40.0, 40.0, 400.0));
		ExpectNoJump(120, [this](int32) { Character->AddMovementInput(FVector::RightVector); });
	}

	TEST_METHOD(TurningPastAPillar_DoesNotJump)
	{
		// Turns around once in two seconds. The pillar is in the way about half of it.
		FinalsTests::AddBox(*World, FVector(120.0, 0.0, 200.0), FVector(40.0, 40.0, 400.0));
		ExpectNoJump(120, [this](int32 Index) { Look(Index * 3.0, 0.0); });
	}

	TEST_METHOD(WalkingAlongAWall_KeepsTheDistance)
	{
		// The walls leave the camera just enough room, so nothing calls for coming closer.
		FinalsTests::AddBox(*World, FVector(0.0, 60.0 + 25.0 + 50.0, 200.0), FVector(4000.0, 100.0, 400.0));
		FinalsTests::AddBox(*World, FVector(0.0, -50.0 - 50.0, 200.0), FVector(4000.0, 100.0, 400.0));
		double Closest = Distance();
		for (int32 Index = 0; Index < 90; ++Index)
		{
			Character->AddMovementInput(FVector::ForwardVector);
			Step();
			Closest = FMath::Min(Closest, Distance());
		}
		TestRunner->AddInfo(FString::Printf(TEXT("Closest %.1f"), Closest));
		Expect(FMath::IsNearlyEqual(Closest, NormalDistance, 1.0), TEXT("keeps its distance"));
	}

	TEST_METHOD(ShakyAimAtTheEdgeOfAPillar_DoesNotShakeTheCamera)
	{
		// Finds the direction where the pillar just begins to be in the way, then sways by half a degree there.
		FinalsTests::AddBox(*World, FVector(-150.0, 150.0, 200.0), FVector(40.0, 40.0, 400.0));
		double Edge = 0.0;
		while (Edge > -90.0 && Distance() > NormalDistance - 20.0)
		{
			Edge -= 0.25;
			Look(Edge, 0.0);
			Step(30);
		}
		double Travel = 0.0;
		for (int32 Index = 0; Index < 120; ++Index)
		{
			const double Before = Distance();
			Look(Edge + 0.5 * FMath::Sin(Index * Frame * 5.0 * UE_DOUBLE_TWO_PI), 0.0);
			Step();
			Travel += Index >= 60 ? FMath::Abs(Distance() - Before) : 0.0;
		}
		TestRunner->AddInfo(FString::Printf(TEXT("Edge at %.2f degrees, distance %.1f, moved %.1f in the last second"), Edge, Distance(), Travel));
		Expect(Edge > -90.0, TEXT("the pillar was in the way"));
		Expect(Travel < 10.0, TEXT("the camera stays still"));
	}

	TEST_METHOD(NoRoomForTheCamera_HidesTheOwnCharacter)
	{
		AActor* Behind = FinalsTests::AddBox(*World, FVector(-95.0, 0.0, 200.0), FVector(100.0, 2000.0, 400.0));
		Step(60);
		Expect(!IsCharacterHidden(), TEXT("is visible beside the camera while the shoulder has room"));

		AActor* Right = FinalsTests::AddBox(*World, FVector(0.0, 95.0, 200.0), FVector(2000.0, 100.0, 400.0));
		Step(60);
		Expect(IsCharacterHidden(), TEXT("is hidden when the camera is at the head"));

		Behind->Destroy();
		Right->Destroy();
		Step(60);
		Expect(!IsCharacterHidden(), TEXT("comes back"));
	}

	void ExpectNoJump(int32 Frames, TFunctionRef<void(int32)> Act)
	{
		double Previous = Distance();
		double Closest = Previous;
		double LargestIn = 0.0;
		double LargestOut = 0.0;
		bool bCuts = false;
		for (int32 Index = 0; Index < Frames; ++Index)
		{
			Act(Index);
			Step();
			LargestIn = FMath::Max(LargestIn, Previous - Distance());
			LargestOut = FMath::Max(LargestOut, Distance() - Previous);
			Closest = FMath::Min(Closest, Distance());
			Previous = Distance();
			bCuts |= CutsIntoObstacle();
		}
		TestRunner->AddInfo(FString::Printf(TEXT("Closest %.1f, at most %.1f in and %.1f out in a frame"), Closest, LargestIn, LargestOut));
		Expect(Closest < NormalDistance * 0.6, TEXT("the obstacle was in the way"));
		Expect(LargestIn < 50.0, TEXT("no jump when the obstacle comes"));
		Expect(LargestOut < 25.0, TEXT("no jump when it is gone"));
		Expect(!bCuts, TEXT("never cuts into the obstacle"));
	}

	TEST_METHOD(RandomObstacles_NeverShowTheOtherSide)
	{
		constexpr int32 Scenes = 2000;
		int32 Cuts = 0;
		int32 Behind = 0;
		int32 SightMoved = 0;
		for (int32 Scene = 0; Scene < Scenes; ++Scene)
		{
			// The number of the scene decides everything in it, so a failure can be repeated alone.
			FRandomStream Random(Scene);
			Character->SetActorLocation(FVector(0.0, 0.0, 92.0));
			TArray<AActor*> Boxes;
			for (int32 Box = Random.RandRange(1, 5); Box > 0; --Box)
			{
				const FVector Center(Random.FRandRange(-350.0, 350.0), Random.FRandRange(-350.0, 350.0), Random.FRandRange(0.0, 350.0));
				const FVector Size(Random.FRandRange(10.0, 300.0), Random.FRandRange(10.0, 300.0), Random.FRandRange(10.0, 400.0));
				const FRotator Rotation(0.0, Random.FRandRange(0.0, 90.0), 0.0);
				// Leaves the character room to stand.
				const FVector ToCharacter = Rotation.UnrotateVector(Character->GetActorLocation() - Center).GetAbs() - Size * 0.5;
				if (FMath::Max(ToCharacter.X, ToCharacter.Y) > 45.0 || ToCharacter.Z > 95.0)
				{
					Boxes.Add(FinalsTests::AddBox(*World, Center, Size, Rotation));
				}
			}

			double Yaw = Random.FRandRange(-180.0, 180.0);
			const double Pitch = Random.FRandRange(-60.0, 60.0);
			const double TurnRate = Random.FRandRange(-240.0, 240.0);
			const FVector Direction = FRotator(0.0, Random.FRandRange(-180.0, 180.0), 0.0).Vector();
			Aim(Random.RandRange(0, 1) == 1);
			bool bCuts = false;
			bool bBehind = false;
			for (int32 Index = 0; Index < 60; ++Index)
			{
				Look(Yaw, Pitch);
				Character->AddMovementInput(Direction);
				Step();
				Yaw += TurnRate * Frame;
				bCuts |= CutsIntoObstacle();
				bBehind |= FinalsTests::IsCameraBehindObstacle(*Character);
			}

			// At rest. With plenty of room around the shoulder, nothing may have moved the line of sight.
			Step(90);
			const USpringArmComponent* Boom = Character->GetCameraBoom();
			const FVector Pivot = Boom->GetComponentLocation();
			const bool bRoomAtShoulder = !World->SweepTestByChannel(Pivot, Pivot + Player->GetControlRotation().RotateVector(Boom->SocketOffset), FQuat::Identity, ECC_Camera,
				FCollisionShape::MakeSphere(30.f), FCollisionQueryParams(NAME_None, false, Character));
			const bool bMoved = bRoomAtShoulder && SightError() > 0.5;

			Cuts += bCuts;
			Behind += bBehind;
			SightMoved += bMoved;
			if ((bCuts || bBehind || bMoved) && Cuts + Behind + SightMoved <= 8)
			{
				TestRunner->AddInfo(FString::Printf(TEXT("Scene %d:%s%s%s"), Scene, bCuts ? TEXT(" cuts into an obstacle") : TEXT(""),
					bBehind ? TEXT(" is behind an obstacle") : TEXT(""), bMoved ? TEXT(" line of sight moved") : TEXT("")));
			}
			for (AActor* Box : Boxes)
			{
				Box->Destroy();
			}
		}
		TestRunner->AddInfo(FString::Printf(TEXT("Of %d scenes: %d cut into an obstacle, %d behind one, %d with a moved line of sight"), Scenes, Cuts, Behind, SightMoved));
		Expect(Cuts == 0, TEXT("never cuts into an obstacle"));
		Expect(Behind == 0, TEXT("never behind an obstacle"));
		Expect(SightMoved == 0, TEXT("keeps the line of sight where the shoulder has room"));
	}
};
