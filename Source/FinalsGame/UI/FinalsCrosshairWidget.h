// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "FinalsCrosshairWidget.generated.h"

/**
 * The crosshair: a dot in the middle of the screen with four short lines around it, outlined so that it can
 * be told from bright and dark backgrounds. While the local player's view moves in to aim, the lines draw in
 * and fade, which leaves the dot.
 *
 * It paints itself instead of using images, to stay sharp: every edge is on a whole screen pixel. Sizes are
 * in pixels of a 1080p screen and grow with the project's DPI scale.
 */
UCLASS(Abstract)
class UFinalsCrosshairWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UFinalsCrosshairWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	UPROPERTY(EditDefaultsOnly, Category = "Crosshair")
	FLinearColor Color = FLinearColor::White;

	UPROPERTY(EditDefaultsOnly, Category = "Crosshair")
	FLinearColor OutlineColor = FLinearColor(0.f, 0.f, 0.f, 0.8f);

	UPROPERTY(EditDefaultsOnly, Category = "Crosshair", meta = (ClampMin = "0"))
	float OutlineThickness = 1.f;

	/** Width and height of the dot. */
	UPROPERTY(EditDefaultsOnly, Category = "Crosshair", meta = (ClampMin = "0"))
	float DotSize = 4.f;

	UPROPERTY(EditDefaultsOnly, Category = "Crosshair", meta = (ClampMin = "0"))
	float LineLength = 8.f;

	UPROPERTY(EditDefaultsOnly, Category = "Crosshair", meta = (ClampMin = "0"))
	float LineThickness = 2.f;

	/** From the centre of the screen to the start of each line. */
	UPROPERTY(EditDefaultsOnly, Category = "Crosshair", meta = (ClampMin = "0"))
	float LineDistance = 10.f;

	/** The same at the end of the move into the aiming view, when the lines have faded. */
	UPROPERTY(EditDefaultsOnly, Category = "Crosshair", meta = (ClampMin = "0"))
	float AimLineDistance = 3.f;
};
