// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Support/FinalsNetworkTest.h"

#if ENABLE_PIE_NETWORK_TEST

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Input/HittestGrid.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SWindow.h"

/** That each player has one HUD on their screen, which outlives their character and follows the view of the one they have. */
FINALS_NETWORK_TEST_CLASS(HUDNetwork, "Finals.UI")
{
	/** What the crosshair consists of, each part with its outline: the dot alone while aiming, four lines more else. */
	static constexpr int32 Nothing = 0;
	static constexpr int32 DotOnly = 2;
	static constexpr int32 DotAndLines = 10;

	TWeakObjectPtr<UUserWidget> FirstHUD;
	TWeakObjectPtr<UUserWidget> FirstCrosshair;
	TWeakObjectPtr<AFinalsCharacter> FirstCharacter;
	int32 PartsWhileAiming = INDEX_NONE;

	static constexpr const TCHAR* HUDClass = TEXT("/Game/Finals/UI/WBP_HUD.WBP_HUD_C");
	static constexpr const TCHAR* CrosshairClass = TEXT("/Game/Finals/UI/WBP_Crosshair.WBP_Crosshair_C");

	/** All widgets of a class in this world, on the screen or not. */
	static TArray<UUserWidget*> Widgets(FState& State, const TCHAR* Class)
	{
		TArray<UUserWidget*> Found;
		UWidgetBlueprintLibrary::GetAllWidgetsOfClass(State.World, Found, LoadClass<UUserWidget>(nullptr, Class), false);
		return Found;
	}

	/** The only one of a class in this client's world. */
	UUserWidget* Only(FState& Client, const TCHAR* Class)
	{
		const TArray<UUserWidget*> Found = Widgets(Client, Class);
		TestRunner->TestEqual(Class, Found.Num(), 1);
		return Found.Num() == 1 ? Found[0] : nullptr;
	}

	UUserWidget* Crosshair(FState& Client) { return Only(Client, CrosshairClass); }

	/** The client has one HUD, which is its player's and on the screen, and the crosshair is part of it. */
	void CheckHUD(FState& Client)
	{
		UUserWidget* HUD = Only(Client, HUDClass);
		ASSERT_THAT(IsNotNull(HUD));
		ASSERT_THAT(IsTrue(HUD->GetOwningPlayer() == Controller(Client)));
		ASSERT_THAT(IsTrue(HUD->IsInViewport()));
		UUserWidget* Part = Crosshair(Client);
		ASSERT_THAT(IsNotNull(Part));
		ASSERT_THAT(IsTrue(Part->GetTypedOuter<UUserWidget>() == HUD));
	}

	/** The same as at the start. */
	void CheckHUDIsKept(FState& Client)
	{
		CheckHUD(Client);
		ASSERT_THAT(IsTrue(Only(Client, HUDClass) == FirstHUD.Get()));
		ASSERT_THAT(IsTrue(Crosshair(Client) == FirstCrosshair.Get()));
	}

	/** Paints the crosshair, without a screen, and counts what it consists of. */
	int32 PaintedParts(FState& Client)
	{
		UUserWidget* Widget = Crosshair(Client);
		if (!Widget)
		{
			return INDEX_NONE;
		}
		const FVector2f Size(1920.f, 1080.f);
		const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(Size));
		FSlateWindowElementList Elements(Window);
		FHittestGrid Grid;
		const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.f);
		Widget->TakeWidget()->Paint(Args, FGeometry::MakeRoot(Size, FSlateLayoutTransform()), FSlateRect(0.f, 0.f, Size.X, Size.Y), Elements, 0, FWidgetStyle(), true);
		return Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>().Num();
	}

	TEST_METHOD(EachPlayer_HasOneHUDOnTheirScreen)
	{
		Network
			.ThenClients([this](FState& Client) { CheckHUD(Client); })
			.ThenServer([this](FState& Server)
			{
				ASSERT_THAT(AreEqual(0, Widgets(Server, HUDClass).Num()));
				ASSERT_THAT(AreEqual(0, Widgets(Server, CrosshairClass).Num()));
			});
	}

	TEST_METHOD(NewCharacter_KeepsTheHUDAndShowsTheNewView)
	{
		Network.ThenClient(0, [this](FState& A)
		{
			CheckHUD(A);
			FirstHUD = Only(A, HUDClass);
			FirstCrosshair = Crosshair(A);
			FirstCharacter = OwnCharacter(A);
			ASSERT_THAT(AreEqual(DotAndLines, PaintedParts(A)));
		});
		Hold(0, AimAction, FInputActionValue(true), 1.0, [this](FState& A) { PartsWhileAiming = PaintedParts(A); });
		Network.Then([this]() { ASSERT_THAT(AreEqual(DotOnly, PartsWhileAiming)); });
		Network
			.ThenClient(1, [this](FState& B) { ASSERT_THAT(AreEqual(DotAndLines, PaintedParts(B))); })
			.ThenServer(TEXT("Remove the character"), [this](FState& Server) { ServerCharacter(Server, 0)->Destroy(); })
			.UntilClient(TEXT("No character"), 0, [this](FState& A) { return !FirstCharacter.IsValid() && !OwnCharacter(A); })
			.ThenClient(0, [this](FState& A)
			{
				CheckHUDIsKept(A);
				ASSERT_THAT(AreEqual(Nothing, PaintedParts(A)));
			})
			.ThenServer(TEXT("Give a new character"), [this](FState& Server)
			{
				Server.World->GetAuthGameMode()->RestartPlayer(Server.ClientConnections[0]->PlayerController);
			})
			.UntilClient(TEXT("New character"), 0, [this](FState& A) { return OwnCharacter(A) != nullptr; })
			.ThenClient(0, [this](FState& A)
			{
				CheckHUDIsKept(A);
				ASSERT_THAT(AreEqual(DotAndLines, PaintedParts(A)));
			});
		Hold(0, AimAction, FInputActionValue(true), 1.0, [this](FState& A) { PartsWhileAiming = PaintedParts(A); });
		Network.Then([this]() { ASSERT_THAT(AreEqual(DotOnly, PartsWhileAiming)); });
	}
};

#endif // ENABLE_PIE_NETWORK_TEST
