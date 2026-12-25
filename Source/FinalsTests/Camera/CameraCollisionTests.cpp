// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"

#include "Camera/CameraComponent.h"
#include "Camera/FinalsSpringArmComponent.h"
#include "Character/FinalsCharacter.h"
#include "Engine/World.h"
#include "Player/FinalsPlayerController.h"
#include "Support/FinalsTestCamera.h"
#include "Support/FinalsTestObstacles.h"
#include "Tests/AutomationCommon.h"

/**
 * The local player's camera among obstacles, in a small world that the test steps frame by frame.
 *
 * The player looks along +X, so the camera is at -X and the right shoulder at +Y. Distances are in cm.
 *
 * Only rules that stay true however the camera is tuned. How its movement feels is for playing L_CameraTest.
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

	void Aim(bool bAim) { Character->SetWantsToAim(bAim); }

	// Where the camera is ----------------------------------------------------------------------------

	double Distance() const { return FinalsTests::CameraDistance(*Character); }
	float Fov() const { return Character->GetFollowCamera()->FieldOfView; }
	float AimViewAlpha() const { return Character->FindComponentByClass<UFinalsSpringArmComponent>()->GetAimViewAlpha(); }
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

	TEST_METHOD(LosingControl_LeavesTheNormalView)
	{
		const float NormalFov = Fov();
		FinalsTests::AddBox(*World, FVector(-110.0, 0.0, 200.0), FVector(100.0, 2000.0, 400.0));
		Aim(true);
		Step(60);
		Expect(AimViewAlpha() == 1.f && Fov() < NormalFov && Distance() < AimDistance, TEXT("aims, pulled in, before"));
		Player->UnPossess();
		Step();
		Expect(AimViewAlpha() == 0.f, TEXT("no aiming view"));
		Expect(FMath::IsNearlyEqual(Fov(), NormalFov, 0.01f), TEXT("the normal field of view"));
		Expect(FMath::IsNearlyEqual(Distance(), NormalDistance, 0.1), TEXT("the normal distance"));
	}

	TEST_METHOD(RegainingControl_StartsWithTheViewOfTheMoment)
	{
		const float NormalFov = Fov();
		AActor* Wall = FinalsTests::AddBox(*World, FVector(-110.0, 0.0, 200.0), FVector(100.0, 2000.0, 400.0));
		Aim(true);
		Step(60);
		Player->UnPossess();
		Step(10);
		Wall->Destroy();
		Player->Possess(Character);
		Step();
		TestRunner->AddInfo(FString::Printf(TEXT("Without the wall: distance %.1f, field of view %.1f"), Distance(), Fov()));
		Expect(FMath::IsNearlyEqual(Distance(), NormalDistance, 0.1), TEXT("nothing left of the wall that is gone"));
		Expect(FMath::IsNearlyEqual(Fov(), NormalFov, 0.01f) && AimViewAlpha() == 0.f, TEXT("nothing left of the aiming view"));

		Player->UnPossess();
		Step(10);
		FinalsTests::AddBox(*World, FVector(-110.0, 0.0, 200.0), FVector(100.0, 2000.0, 400.0));
		Player->Possess(Character);
		Step();
		Expect(Distance() < 60.0 && !CutsIntoObstacle(), TEXT("in front of a wall that is new, from the first frame"));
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
};
