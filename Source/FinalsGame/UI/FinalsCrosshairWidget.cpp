// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UI/FinalsCrosshairWidget.h"

#include "Camera/FinalsSpringArmComponent.h"
#include "GameFramework/Pawn.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

UFinalsCrosshairWidget::UFinalsCrosshairWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Never takes a click, and is painted every frame because its look follows the view.
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);
	ForceVolatile(true);
}

int32 UFinalsCrosshairWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	LayerId = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

	// Looked up for every picture: the player's character comes and goes while the crosshair stays.
	const APawn* Pawn = GetOwningPlayerPawn();
	const UFinalsSpringArmComponent* View = Pawn ? Pawn->FindComponentByClass<UFinalsSpringArmComponent>() : nullptr;
	if (!View)
	{
		return LayerId;
	}
	const float Aim = View->GetAimViewAlpha();

	// Work in screen pixels. Widths are even, so that they have the centre of the screen in their middle.
	const float Scale = AllottedGeometry.Scale;
	const FVector2f Centre = FVector2f(AllottedGeometry.GetLocalSize()) * Scale * 0.5f;
	const auto ToPixels = [Scale](float Size) { return FMath::RoundToFloat(Size * Scale); };
	const auto ToEvenPixels = [Scale](float Size) { return Size > 0.f ? FMath::Max(2.f, 2.f * FMath::RoundToFloat(Size * Scale * 0.5f)) : 0.f; };

	const float Dot = ToEvenPixels(DotSize);
	const float Thickness = ToEvenPixels(LineThickness);
	const float Length = ToPixels(LineLength);
	const float Start = ToPixels(FMath::Lerp(LineDistance, AimLineDistance, Aim));
	const float Outline = OutlineThickness > 0.f ? FMath::Max(1.f, ToPixels(OutlineThickness)) : 0.f;
	const float LineOpacity = 1.f - Aim;

	struct FPart
	{
		FVector2f Min;
		FVector2f Size;
		float Opacity;
	};
	const FPart Parts[] = {
		{ FVector2f(Start, -Thickness * 0.5f), FVector2f(Length, Thickness), LineOpacity },
		{ FVector2f(-Start - Length, -Thickness * 0.5f), FVector2f(Length, Thickness), LineOpacity },
		{ FVector2f(-Thickness * 0.5f, Start), FVector2f(Thickness, Length), LineOpacity },
		{ FVector2f(-Thickness * 0.5f, -Start - Length), FVector2f(Thickness, Length), LineOpacity },
		{ FVector2f(-Dot * 0.5f), FVector2f(Dot), 1.f },
	};

	const FSlateBrush* Brush = FCoreStyle::Get().GetBrush("GenericWhiteBox");
	const auto Draw = [&](const FPart& Part, float Grow, FLinearColor Tint, int32 Layer)
	{
		if (Part.Opacity <= 0.f || Part.Size.X <= 0.f || Part.Size.Y <= 0.f)
		{
			return;
		}
		Tint.A *= Part.Opacity * InWidgetStyle.GetColorAndOpacityTint().A;
		const FVector2f Min = Centre + Part.Min - FVector2f(Grow);
		const FVector2f Size = Part.Size + FVector2f(2.f * Grow);
		FSlateDrawElement::MakeBox(OutDrawElements, Layer,
			AllottedGeometry.ToPaintGeometry(Size / Scale, FSlateLayoutTransform(Min / Scale)), Brush, ESlateDrawEffect::None, Tint);
	};

	// All outlines first, so that none covers a neighbouring part.
	for (const FPart& Part : Parts)
	{
		if (Outline > 0.f)
		{
			Draw(Part, Outline, OutlineColor, LayerId + 1);
		}
	}
	for (const FPart& Part : Parts)
	{
		Draw(Part, 0.f, Color, LayerId + 2);
	}
	return LayerId + 2;
}
