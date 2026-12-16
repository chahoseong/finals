// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FinalsNetStatsSubsystem.h"

#if WITH_FINALS_NET_STATS

#include "CanvasItem.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/SlateRenderer.h"
#include "UObject/UnrealType.h"

#if !DO_ENABLE_NET_TEST
#error "WITH_FINALS_NET_STATS needs the engine's packet simulation (DO_ENABLE_NET_TEST)."
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFinalsNet, Log, All);

namespace FinalsNetStats
{
	constexpr float LogIntervalSeconds = 1.f;

	TAutoConsoleVariable<bool> CVarOverlay(
		TEXT("finals.NetStats"),
		false,
		TEXT("Show the packet simulation settings and the connection statistics of this client."));

	TAutoConsoleVariable<bool> CVarLog(
		TEXT("finals.NetStats.Log"),
		false,
		TEXT("Log the connection statistics once per second."));

	// ---- Packet simulation settings ----

	struct FKnownProfile
	{
		FString Name;
		FPacketSimulationSettings Settings;
	};

	/** Off and the profiles found in Engine.ini, read the same way as by NetEmulation.PktEmulationProfile. */
	const TArray<FKnownProfile>& GetKnownProfiles()
	{
		static const TArray<FKnownProfile> Profiles = []()
		{
			TArray<FKnownProfile> Result;
			Result.Add({ TEXT("Off"), FPacketSimulationSettings() });
			for (const TCHAR* Name : { TEXT("Good"), TEXT("Average"), TEXT("Bad") })
			{
				FPacketSimulationSettings Settings;
				if (Settings.LoadEmulationProfile(Name))
				{
					Result.Add({ Name, Settings });
				}
			}
			return Result;
		}();
		return Profiles;
	}

	bool AreSettingsEqual(const FPacketSimulationSettings& A, const FPacketSimulationSettings& B)
	{
		return FPacketSimulationSettings::StaticStruct()->CompareScriptStruct(&A, &B, PPF_None);
	}

	/** The engine does not keep the name of the applied profile, so compare every setting. */
	FString IdentifyProfile(const FPacketSimulationSettings& Settings)
	{
		const FKnownProfile* Profile = GetKnownProfiles().FindByPredicate([&Settings](const FKnownProfile& Candidate)
		{
			return AreSettingsEqual(Candidate.Settings, Settings);
		});
		return Profile ? Profile->Name : FString(TEXT("Custom"));
	}

	/** Calls Visitor(Name, Value) for each setting. All of them are int32 properties. */
	template <typename VisitorType>
	void ForEachSetting(const FPacketSimulationSettings& Settings, VisitorType&& Visitor)
	{
		for (TFieldIterator<FIntProperty> It(FPacketSimulationSettings::StaticStruct()); It; ++It)
		{
			Visitor(It->GetFName(), It->GetPropertyValue_InContainer(&Settings));
		}
	}

	/** Settings in effect that the delay ranges and loss rates do not show. Some override the delay ranges. */
	TArray<FString> ListOtherSettings(const FPacketSimulationSettings& Settings)
	{
		static const TSet<FName> Summarized = {
			GET_MEMBER_NAME_CHECKED(FPacketSimulationSettings, PktLagMin),
			GET_MEMBER_NAME_CHECKED(FPacketSimulationSettings, PktLagMax),
			GET_MEMBER_NAME_CHECKED(FPacketSimulationSettings, PktIncomingLagMin),
			GET_MEMBER_NAME_CHECKED(FPacketSimulationSettings, PktIncomingLagMax),
			GET_MEMBER_NAME_CHECKED(FPacketSimulationSettings, PktLoss),
			GET_MEMBER_NAME_CHECKED(FPacketSimulationSettings, PktIncomingLoss)
		};

		TArray<FString> Parts;
		ForEachSetting(Settings, [&Parts](FName Name, int32 Value)
		{
			if (Value != 0 && !Summarized.Contains(Name))
			{
				Parts.Add(FString::Printf(TEXT("%s=%d"), *Name.ToString(), Value));
			}
		});
		return Parts;
	}

	FString FormatRange(int32 Min, int32 Max)
	{
		return Min == Max ? FString::FromInt(Min) : FString::Printf(TEXT("%d\u2013%d"), Min, Max);
	}

	/** Follows the order of precedence in UNetConnection::CheckOutgoingPacketEmulation. */
	FString FormatOutgoingDelay(const FPacketSimulationSettings& Settings)
	{
		if (Settings.PktFrameDelay > 0 || Settings.PktOrder != 0 || Settings.PktJitter != 0)
		{
			return TEXT("Other");
		}
		if (Settings.PktLag != 0)
		{
			return FormatRange(Settings.PktLag - Settings.PktLagVariance, Settings.PktLag + Settings.PktLagVariance);
		}
		return FormatRange(Settings.PktLagMin, Settings.PktLagMax);
	}

	/** Follows the order of precedence in UNetConnection::CheckIncomingPacketEmulation. */
	FString FormatIncomingDelay(const FPacketSimulationSettings& Settings)
	{
		const bool bHasRange = Settings.PktIncomingLagMin > 0 || Settings.PktIncomingLagMax > 0;
		if (!bHasRange && Settings.PktIncomingFrameDelay != 0)
		{
			return TEXT("Other");
		}
		return FormatRange(Settings.PktIncomingLagMin, Settings.PktIncomingLagMax);
	}

	// ---- Overlay ----

	struct FNetStatsTextStyle
	{
		float SizePx;
		/** Typeface of the engine's default font. */
		FName Typeface;
	};

	/** All sizes are in canvas units: pixels at a DPI scale of 1. */
	struct FNetStatsOverlayStyle
	{
		FLinearColor Background = FLinearColor::FromSRGBColor(FColor(0x11, 0x18, 0x27)).CopyWithNewOpacity(0.85f);
		FLinearColor PrimaryText = FLinearColor::FromSRGBColor(FColor(0xF3, 0xF4, 0xF6));
		FLinearColor SecondaryText = FLinearColor::FromSRGBColor(FColor(0x9C, 0xA3, 0xAF));
		FLinearColor SectionTitle = FLinearColor::FromSRGBColor(FColor(0x93, 0xC5, 0xFD));
		FLinearColor Connected = FLinearColor::FromSRGBColor(FColor(0x4A, 0xDE, 0x80));
		FLinearColor Disconnected = FLinearColor::FromSRGBColor(FColor(0xF8, 0x71, 0x71));
		FLinearColor Divider = FLinearColor::FromSRGBColor(FColor(0x37, 0x41, 0x51));

		FNetStatsTextStyle TitleText = { 16.f, TEXT("Bold") };
		FNetStatsTextStyle MetricText = { 24.f, TEXT("Bold") };
		FNetStatsTextStyle SectionText = { 12.f, TEXT("Medium") };
		FNetStatsTextStyle BodyText = { 14.f, TEXT("Regular") };
		FNetStatsTextStyle CaptionText = { 12.f, TEXT("Regular") };

		float ScreenMargin = 16.f;
		float PanelPadding = 12.f;
		float SectionGap = 16.f;
		float TitleGap = 8.f;
		float RowGap = 4.f;
		float PanelWidth = 360.f;

		/** Width of the Outgoing and Incoming columns, which end at the right edge of the content. */
		float ColumnWidth = 96.f;
		/** Width of the RTT and jitter fields; each is centered in its half and right-aligned inside. */
		float MetricWidth = 120.f;

		float ContentWidth() const { return PanelWidth - 2.f * PanelPadding; }
	};

	const FNetStatsOverlayStyle& GetOverlayStyle()
	{
		static const FNetStatsOverlayStyle Style;
		return Style;
	}

	/** Text of one frame of the overlay, collected before any layout. */
	struct FNetStatsOverlayData
	{
		bool bConnected = false;

		FString AppliedProfile;
		FString OutDelay;
		FString InDelay;
		FString OutLossSetting;
		FString InLossSetting;
		FString OtherSettings;

		// Stay like this until the engine has measured the connection.
		FString Rtt = TEXT("--");
		FString Jitter = TEXT("--");
		FString OutLoss = TEXT("--");
		FString InLoss = TEXT("--");
		FString OutPackets = TEXT("--");
		FString InPackets = TEXT("--");
	};

	/** Places text in rows from the top of the panel down. Positions are relative to the panel content, before scaling. */
	class FNetStatsOverlayPainter
	{
	public:
		FNetStatsOverlayPainter(UCanvas& InCanvas, const UFont& InFont)
			: Canvas(InCanvas)
			, Font(InFont)
			, FontMeasure(FSlateApplication::Get().GetRenderer()->GetFontMeasureService())
			, DPIScale(InCanvas.GetDPIScale())
		{
		}

		/** Until this is called, rows only add to the height and nothing is drawn. */
		void BeginDraw(const FVector2D& InOrigin, float InScale)
		{
			bDraw = true;
			Origin = InOrigin;
			Scale = InScale;
			Y = 0.f;
		}

		float GetHeight() const { return Y; }

		void AddSpace(float Height) { Y += Height; }

		void BeginRow(const FNetStatsTextStyle& TallestText) { RowHeight = GetLineHeight(TallestText); }
		void EndRow() { Y += RowHeight; }

		void TextLeft(const FString& Text, float Left, const FNetStatsTextStyle& Style, const FLinearColor& Color)
		{
			DrawText(Text, Left, false, Style, Color);
		}

		void TextRight(const FString& Text, float Right, const FNetStatsTextStyle& Style, const FLinearColor& Color)
		{
			DrawText(Text, Right, true, Style, Color);
		}

		/** Draws a horizontal line at the current height, without taking up space. */
		void Divider(float Width, const FLinearColor& Color)
		{
			if (bDraw)
			{
				FCanvasLineItem Line(ToCanvas(0.f, Y), ToCanvas(Width, Y));
				Line.SetColor(Color);
				Canvas.DrawItem(Line);
			}
		}

	private:
		FSlateFontInfo MakeFont(const FNetStatsTextStyle& Style, float InScale) const
		{
			// Slate font sizes are in points at 96 DPI.
			constexpr float PointsPerPixel = 72.f / 96.f;
			return FSlateFontInfo(&Font, Style.SizePx * PointsPerPixel * InScale, Style.Typeface);
		}

		/** Independent of Scale, so that measuring and drawing agree on the height. */
		float GetLineHeight(const FNetStatsTextStyle& Style) const
		{
			return FontMeasure->GetMaxCharacterHeight(MakeFont(Style, 1.f), DPIScale) / DPIScale;
		}

		/** Snapped to whole pixels to keep text and lines sharp. */
		FVector2D ToCanvas(float X, float InY) const
		{
			return FVector2D(
				FMath::RoundToDouble((Origin.X + X * Scale) * DPIScale) / DPIScale,
				FMath::RoundToDouble((Origin.Y + InY * Scale) * DPIScale) / DPIScale);
		}

		void DrawText(const FString& Text, float X, bool bAlignRight, const FNetStatsTextStyle& Style, const FLinearColor& Color)
		{
			if (!bDraw)
			{
				return;
			}

			const FSlateFontInfo FontInfo = MakeFont(Style, Scale);
			if (bAlignRight)
			{
				// UCanvas::StrLen measures only at the font's own size and typeface.
				const FVector2D Size = FontMeasure->Measure(Text, FontInfo, DPIScale);
				X -= static_cast<float>(Size.X) / (DPIScale * Scale);
			}

			const float CenteredY = Y + (RowHeight - GetLineHeight(Style)) * 0.5f;
			FCanvasTextItem Item(ToCanvas(X, CenteredY), FText::FromString(Text), FontInfo, Color);
			Canvas.DrawItem(Item);
		}

		UCanvas& Canvas;
		const UFont& Font;
		TSharedRef<FSlateFontMeasure> FontMeasure;
		float DPIScale = 1.f;
		float Scale = 1.f;
		FVector2D Origin = FVector2D::ZeroVector;
		float Y = 0.f;
		float RowHeight = 0.f;
		bool bDraw = false;
	};

	/** Runs once to measure the content height and once to draw. */
	void LayoutOverlay(FNetStatsOverlayPainter& Painter, const FNetStatsOverlayData& Data, const FNetStatsOverlayStyle& Style)
	{
		const float Right = Style.ContentWidth();

		const auto BeginSection = [&Painter, &Style, Right]()
		{
			Painter.AddSpace(Style.SectionGap * 0.5f);
			Painter.Divider(Right, Style.Divider);
			Painter.AddSpace(Style.SectionGap * 0.5f);
		};

		const auto SectionTitle = [&Painter, &Style](const TCHAR* Title)
		{
			Painter.BeginRow(Style.SectionText);
			Painter.TextLeft(Title, 0.f, Style.SectionText, Style.SectionTitle);
			Painter.EndRow();
			Painter.AddSpace(Style.TitleGap);
		};

		const auto ColumnHeader = [&Painter, &Style, Right]()
		{
			Painter.BeginRow(Style.CaptionText);
			Painter.TextRight(TEXT("Outgoing"), Right - Style.ColumnWidth, Style.CaptionText, Style.SecondaryText);
			Painter.TextRight(TEXT("Incoming"), Right, Style.CaptionText, Style.SecondaryText);
			Painter.EndRow();
		};

		const auto ColumnRow = [&Painter, &Style, Right](const TCHAR* Label, const FString& Outgoing, const FString& Incoming)
		{
			Painter.AddSpace(Style.RowGap);
			Painter.BeginRow(Style.BodyText);
			Painter.TextLeft(Label, 0.f, Style.BodyText, Style.SecondaryText);
			Painter.TextRight(Outgoing, Right - Style.ColumnWidth, Style.BodyText, Style.PrimaryText);
			Painter.TextRight(Incoming, Right, Style.BodyText, Style.PrimaryText);
			Painter.EndRow();
		};

		// Header
		Painter.BeginRow(Style.TitleText);
		Painter.TextLeft(TEXT("NETWORK DEBUG"), 0.f, Style.TitleText, Style.PrimaryText);
		Painter.TextRight(Data.bConnected ? TEXT("Connected") : TEXT("Disconnected"), Right, Style.BodyText,
			Data.bConnected ? Style.Connected : Style.Disconnected);
		Painter.EndRow();

		if (!Data.bConnected)
		{
			BeginSection();
			Painter.BeginRow(Style.BodyText);
			Painter.TextLeft(TEXT("No active server connection."), 0.f, Style.BodyText, Style.SecondaryText);
			Painter.EndRow();
			return;
		}

		// Settings in effect
		BeginSection();
		SectionTitle(TEXT("EMULATION"));
		Painter.BeginRow(Style.BodyText);
		Painter.TextLeft(TEXT("Profile"), 0.f, Style.BodyText, Style.SecondaryText);
		Painter.TextRight(Data.AppliedProfile, Right, Style.BodyText, Style.PrimaryText);
		Painter.EndRow();
		Painter.AddSpace(Style.TitleGap);
		ColumnHeader();
		ColumnRow(TEXT("Delay (ms)"), Data.OutDelay, Data.InDelay);
		ColumnRow(TEXT("Loss (%)"), Data.OutLossSetting, Data.InLossSetting);
		if (!Data.OtherSettings.IsEmpty())
		{
			Painter.AddSpace(Style.RowGap);
			Painter.BeginRow(Style.CaptionText);
			Painter.TextLeft(Data.OtherSettings, 0.f, Style.CaptionText, Style.SecondaryText);
			Painter.EndRow();
		}

		// Measured by the engine
		BeginSection();
		SectionTitle(TEXT("CONNECTION"));
		const float RttRight = Right * 0.25f + Style.MetricWidth * 0.5f;
		const float JitterRight = Right * 0.75f + Style.MetricWidth * 0.5f;
		Painter.BeginRow(Style.CaptionText);
		Painter.TextRight(TEXT("RTT"), RttRight, Style.CaptionText, Style.SecondaryText);
		Painter.TextRight(TEXT("Jitter (In)"), JitterRight, Style.CaptionText, Style.SecondaryText);
		Painter.EndRow();
		Painter.BeginRow(Style.MetricText);
		Painter.TextRight(Data.Rtt, RttRight, Style.MetricText, Style.PrimaryText);
		Painter.TextRight(Data.Jitter, JitterRight, Style.MetricText, Style.PrimaryText);
		Painter.EndRow();
		Painter.AddSpace(Style.TitleGap);
		ColumnHeader();
		ColumnRow(TEXT("Loss (%)"), Data.OutLoss, Data.InLoss);
		ColumnRow(TEXT("Packets/s"), Data.OutPackets, Data.InPackets);
	}

	void PaintOverlay(UCanvas& Canvas, const FNetStatsOverlayData& Data)
	{
		const UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
		if (!Font || !FSlateApplication::IsInitialized() || Canvas.ClipX <= 0.f || Canvas.ClipY <= 0.f)
		{
			return;
		}

		const FNetStatsOverlayStyle& Style = GetOverlayStyle();
		FNetStatsOverlayPainter Painter(Canvas, *Font);
		LayoutOverlay(Painter, Data, Style);

		// Shrink everything, margins included, when the viewport is smaller than the panel.
		const float PanelHeight = Painter.GetHeight() + 2.f * Style.PanelPadding;
		const float Scale = FMath::Min3(1.f,
			Canvas.ClipX / (Style.PanelWidth + 2.f * Style.ScreenMargin),
			Canvas.ClipY / (PanelHeight + 2.f * Style.ScreenMargin));
		const FVector2D PanelPosition(Style.ScreenMargin * Scale, Style.ScreenMargin * Scale);
		const FVector2D ContentOffset(Style.PanelPadding * Scale, Style.PanelPadding * Scale);

		FCanvasTileItem Background(PanelPosition, FVector2D(Style.PanelWidth * Scale, PanelHeight * Scale), Style.Background);
		Background.BlendMode = SE_BLEND_Translucent; // the default ignores opacity
		Canvas.DrawItem(Background);

		Painter.BeginDraw(PanelPosition + ContentOffset, Scale);
		LayoutOverlay(Painter, Data, Style);
	}
}

#endif // WITH_FINALS_NET_STATS

bool UFinalsNetStatsSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if WITH_FINALS_NET_STATS
	// Other targets can still run as a dedicated server with -server.
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
#else
	return false;
#endif
}

void UFinalsNetStatsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

#if WITH_FINALS_NET_STATS
	DrawHandle = UDebugDrawService::Register(TEXT("Game"),
		FDebugDrawDelegate::CreateUObject(this, &UFinalsNetStatsSubsystem::DrawOverlay));
	LogTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UFinalsNetStatsSubsystem::LogStats), FinalsNetStats::LogIntervalSeconds);
#endif
}

void UFinalsNetStatsSubsystem::Deinitialize()
{
#if WITH_FINALS_NET_STATS
	FTSTicker::RemoveTicker(LogTickerHandle);
	UDebugDrawService::Unregister(DrawHandle);
#endif

	Super::Deinitialize();
}

#if WITH_FINALS_NET_STATS

// ---- Statistics ----

const UNetConnection* UFinalsNetStatsSubsystem::FindServerConnection() const
{
	const UGameInstance* GameInstance = GetGameInstance();
	const UWorld* World = GameInstance ? GameInstance->GetWorld() : nullptr;
	const UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
	const UNetConnection* Connection = NetDriver ? NetDriver->ServerConnection.Get() : nullptr;

	// On a client the connection opens when the server has sent its player controller
	// (UNetConnection::HandleClientPlayer), not when the driver connects.
	return IsValid(Connection) && Connection->Driver && Connection->GetConnectionState() == USOCK_Open ? Connection : nullptr;
}

bool UFinalsNetStatsSubsystem::TryReadStats(FFinalsNetStats& OutStats) const
{
	const UNetConnection* Connection = FindServerConnection();
	// The engine updates RTT, loss and packet rates together; RTT stays 0 until it has seen an ack.
	if (!Connection || Connection->AvgLag <= 0.f)
	{
		return false;
	}

	OutStats.RttMs = Connection->AvgLag * 1000.f;
	OutStats.JitterMs = Connection->GetAverageJitterInMS();
	OutStats.InLossPercent = Connection->GetInLossPercentage().GetAvgLossPercentage() * 100.f;
	OutStats.OutLossPercent = Connection->GetOutLossPercentage().GetAvgLossPercentage() * 100.f;
	OutStats.InPacketsPerSecond = Connection->InPacketsPerSecond;
	OutStats.OutPacketsPerSecond = Connection->OutPacketsPerSecond;
	return true;
}

bool UFinalsNetStatsSubsystem::LogStats(float DeltaTime)
{
	if (!FinalsNetStats::CVarLog.GetValueOnGameThread())
	{
		return true;
	}

	FFinalsNetStats Stats;
	if (TryReadStats(Stats))
	{
		const FPacketSimulationSettings& Settings = FindServerConnection()->Driver->PacketSimulationSettings;

		// Meant to be parsed by scripts: keep the keys and their order stable.
		UE_LOG(LogFinalsNet, Log, TEXT("NetStats Profile=%s Emu=[Out=%d-%d In=%d-%d Loss=%d/%d] Other=[%s] ")
			TEXT("RttMs=%.1f JitterMs=%.1f InLoss=%.2f OutLoss=%.2f InPps=%d OutPps=%d"),
			*FinalsNetStats::IdentifyProfile(Settings),
			Settings.PktLagMin, Settings.PktLagMax, Settings.PktIncomingLagMin, Settings.PktIncomingLagMax,
			Settings.PktLoss, Settings.PktIncomingLoss,
			*FString::Join(FinalsNetStats::ListOtherSettings(Settings), TEXT(" ")),
			Stats.RttMs, Stats.JitterMs, Stats.InLossPercent, Stats.OutLossPercent,
			Stats.InPacketsPerSecond, Stats.OutPacketsPerSecond);
	}
	return true;
}

// ---- Overlay ----

void UFinalsNetStatsSubsystem::DrawOverlay(UCanvas* Canvas, APlayerController* PlayerController)
{
	if (!Canvas || !FinalsNetStats::CVarOverlay.GetValueOnGameThread())
	{
		return;
	}

	// Every viewport in the process calls this. In PIE, the server and the other clients have their own subsystem.
	if (!PlayerController || PlayerController->GetWorld() != GetGameInstance()->GetWorld())
	{
		return;
	}

	FinalsNetStats::FNetStatsOverlayData Data;
	if (const UNetConnection* Connection = FindServerConnection())
	{
		const FPacketSimulationSettings& Settings = Connection->Driver->PacketSimulationSettings;
		Data.bConnected = true;
		Data.AppliedProfile = FinalsNetStats::IdentifyProfile(Settings);
		Data.OutDelay = FinalsNetStats::FormatOutgoingDelay(Settings);
		Data.InDelay = FinalsNetStats::FormatIncomingDelay(Settings);
		Data.OutLossSetting = FString::FromInt(Settings.PktLoss);
		Data.InLossSetting = FString::FromInt(Settings.PktIncomingLoss);
		if (const int32 NumOther = FinalsNetStats::ListOtherSettings(Settings).Num())
		{
			Data.OtherSettings = FString::Printf(TEXT("Other settings in effect: %d (see Other= in the log)"), NumOther);
		}

		FFinalsNetStats Stats;
		if (TryReadStats(Stats))
		{
			Data.Rtt = FString::Printf(TEXT("%.0f ms"), Stats.RttMs);
			Data.Jitter = FString::Printf(TEXT("%.0f ms"), Stats.JitterMs);
			Data.OutLoss = FString::Printf(TEXT("%.1f"), Stats.OutLossPercent);
			Data.InLoss = FString::Printf(TEXT("%.1f"), Stats.InLossPercent);
			Data.OutPackets = FString::FromInt(Stats.OutPacketsPerSecond);
			Data.InPackets = FString::FromInt(Stats.InPacketsPerSecond);
		}
	}

	FinalsNetStats::PaintOverlay(*Canvas, Data);
}

#endif // WITH_FINALS_NET_STATS
