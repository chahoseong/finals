// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"

#include "Blueprint/UserWidget.h"
#include "Character/FinalsCharacter.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Misc/DataValidation.h"
#include "Player/FinalsPlayerController.h"
#include "Support/FinalsTestObstacles.h"
#include "Tests/AutomationCommon.h"

/**
 * That a player whose HUD cannot be made plays on without one, and that the log and the editor's data validation say
 * so. In a small world without a screen. HUDNetworkTests has the HUD that works.
 */
TEST_CLASS(HUDInitialization, "Finals.Player")
{
	TUniquePtr<FTestWorldWrapper> TestWorld;
	AFinalsPlayerController* Player = nullptr;

	BEFORE_EACH()
	{
		TestRunner->AddExpectedMessagePlain(TEXT("GetSocketInfoByName(weapon_r): No SkeletalMesh"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		TestWorld = MakeUnique<FTestWorldWrapper>();
		TestWorld->CreateTestWorld(EWorldType::Game);
		TestWorld->BeginPlayInTestWorld();
	}

	AFTER_EACH()
	{
		if (Player)
		{
			Player->Player = nullptr;
		}
		TestWorld.Reset();
	}

	static UClass* WorkingHUDClass()
	{
		return LoadClass<UUserWidget>(nullptr, TEXT("/Game/Finals/UI/WBP_HUD.WBP_HUD_C"));
	}

	/** By its name: the property is for Blueprint subclasses, so C++ has no other way to it from outside. */
	static void SetHUDClass(AFinalsPlayerController& Controller, UClass* HUDClass)
	{
		FindFProperty<FClassProperty>(Controller.GetClass(), TEXT("HUDWidgetClass"))->SetObjectPropertyValue_InContainer(&Controller, HUDClass);
	}

	/** A local player's controller begins play with this HUD class. */
	void BeginPlayWith(UClass* HUDClass)
	{
		Player = TestWorld->GetTestWorld()->SpawnActorDeferred<AFinalsPlayerController>(AFinalsPlayerController::StaticClass(), FTransform::Identity);
		Player->Player = NewObject<ULocalPlayer>(GEngine);
		Player->SetAsLocalPlayerController();
		SetHUDClass(*Player, HUDClass);
		Player->FinishSpawning(FTransform::Identity);
	}

	void CheckPlaysWithoutHUD()
	{
		const UObject* HUD = FindFProperty<FObjectProperty>(Player->GetClass(), TEXT("HUDWidget"))->GetObjectPropertyValue_InContainer(Player);
		ASSERT_THAT(IsNull(HUD));

		UWorld* World = TestWorld->GetTestWorld();
		FinalsTests::AddBox(*World, FVector(0.0, 0.0, -50.0), FVector(20000.0, 20000.0, 100.0));
		AFinalsCharacter* Character = World->SpawnActor<AFinalsCharacter>(FVector(0.0, 0.0, 92.0), FRotator::ZeroRotator);
		Player->Possess(Character);
		for (int32 Index = 0; Index < 30; ++Index)
		{
			Character->SetWantsToAim(true);
			Character->AddMovementInput(FVector::ForwardVector);
			TestWorld->TickTestWorld(1.f / 60.f);
		}
		ASSERT_THAT(IsTrue(Character->IsAiming()));
		ASSERT_THAT(IsTrue(Character->GetActorLocation().X > 50.0));
	}

	TEST_METHOD(NoClass_IsLoggedAndPlayGoesOn)
	{
		TestRunner->AddExpectedMessagePlain(TEXT("FinalsPlayerController has no HUDWidgetClass; the player has no UI."), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		BeginPlayWith(nullptr);
		CheckPlaysWithoutHUD();
	}

	TEST_METHOD(ClassThatCannotBeCreated_IsLoggedAndPlayGoesOn)
	{
		// The engine's own message, which is in the language of the editor, then ours.
		TestRunner->AddExpectedMessage(TEXT("Abstract.*Deprecated.*UserWidget"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		TestRunner->AddExpectedMessagePlain(TEXT("FinalsPlayerController could not create its HUD from UserWidget; the player has no UI."), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		BeginPlayWith(UUserWidget::StaticClass());
		CheckPlaysWithoutHUD();
	}

	TEST_METHOD(NoScreen_IsLoggedAndPlayGoesOn)
	{
		// The engine's own message, then ours.
		TestRunner->AddExpectedMessagePlain(TEXT("No game viewport was found."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TestRunner->AddExpectedMessagePlain(TEXT("FinalsPlayerController could not add its HUD WBP_HUD_C to the screen; the player has no UI."), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		BeginPlayWith(WorkingHUDClass());
		CheckPlaysWithoutHUD();
	}

	TEST_METHOD(DataValidation_ReportsAClassThatCannotWork)
	{
		AFinalsPlayerController* Controller = NewObject<AFinalsPlayerController>();
		auto ErrorsWith = [Controller](UClass* HUDClass)
		{
			SetHUDClass(*Controller, HUDClass);
			FDataValidationContext Context;
			Controller->IsDataValid(Context);
			return static_cast<int32>(Context.GetNumErrors());
		};
		ASSERT_THAT(AreEqual(1, ErrorsWith(nullptr)));
		ASSERT_THAT(AreEqual(1, ErrorsWith(UUserWidget::StaticClass())));
		ASSERT_THAT(AreEqual(0, ErrorsWith(WorkingHUDClass())));

		const UClass* GameController = LoadClass<AFinalsPlayerController>(nullptr, TEXT("/Game/Finals/Game/B_FinalsPlayerController.B_FinalsPlayerController_C"));
		FDataValidationContext Context;
		ASSERT_THAT(IsTrue(GameController->GetDefaultObject()->IsDataValid(Context) != EDataValidationResult::Invalid));
	}
};
