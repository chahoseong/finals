// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Support/FinalsNetworkTest.h"

#if ENABLE_PIE_NETWORK_TEST

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Input/HittestGrid.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SWindow.h"

/** That each player has one HUD, which outlives their character and follows the view of the one they have. */
FINALS_NETWORK_TEST_CLASS(HUDNetwork, "Finals.UI")
{
	/** What the crosshair consists of, each part with its outline: the dot alone while aiming, four lines more else. */
	static constexpr int32 Nothing = 0;
	static constexpr int32 DotOnly = 2;
	static constexpr int32 DotAndLines = 10;

	TWeakObjectPtr<UUserWidget> FirstCrosshair;
	TWeakObjectPtr<AFinalsCharacter> FirstCharacter;
	int32 PartsWhileAiming = INDEX_NONE;

	/** The only crosshair in this client's world. */
	UUserWidget* Crosshair(FState& Client)
	{
		TArray<UUserWidget*> Found;
		UWidgetBlueprintLibrary::GetAllWidgetsOfClass(Client.World, Found, LoadClass<UUserWidget>(nullptr, TEXT("/Game/Finals/UI/WBP_Crosshair.WBP_Crosshair_C")), false);
		TestRunner->TestEqual(TEXT("crosshairs"), Found.Num(), 1);
		return Found.Num() == 1 ? Found[0] : nullptr;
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

	TEST_METHOD(NewCharacter_KeepsTheHUDAndShowsTheNewView)
	{
		Network.ThenClient(0, [this](FState& A)
		{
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
				ASSERT_THAT(IsTrue(Crosshair(A) == FirstCrosshair.Get()));
				ASSERT_THAT(AreEqual(Nothing, PaintedParts(A)));
			})
			.ThenServer(TEXT("Give a new character"), [this](FState& Server)
			{
				Server.World->GetAuthGameMode()->RestartPlayer(Server.ClientConnections[0]->PlayerController);
			})
			.UntilClient(TEXT("New character"), 0, [this](FState& A) { return OwnCharacter(A) != nullptr; })
			.ThenClient(0, [this](FState& A)
			{
				ASSERT_THAT(IsTrue(Crosshair(A) == FirstCrosshair.Get()));
				ASSERT_THAT(AreEqual(DotAndLines, PaintedParts(A)));
			});
		Hold(0, AimAction, FInputActionValue(true), 1.0, [this](FState& A) { PartsWhileAiming = PaintedParts(A); });
		Network.Then([this]() { ASSERT_THAT(AreEqual(DotOnly, PartsWhileAiming)); });
	}
};

#endif // ENABLE_PIE_NETWORK_TEST
