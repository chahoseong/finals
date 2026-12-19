// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Plays a timed list of key and mouse events into the game viewport, for repeatable play tests.
//
// The events enter where the operating system's input does: UGameViewportClient::InputKey / InputAxis.
// From there they take the same path as real input (player input, Enhanced Input mappings, the player
// controller, the movement component, network moves). Nothing here moves the character directly.
//
// A script is a text file. Each line is "<seconds> <command> [arguments]", the seconds counted from the
// start time:
//   start <unix time in ms>     When second 0 is. Optional; without it, second 0 is when the pawn appears.
//   <t> press <key>             Key down, for example W, A, S, D (FKey names).
//   <t> release <key>           Key up.
//   <t> mouse <dx> <dy> <dur>   Moves the mouse by dx, dy (mouse counts; dy > 0 is up) spread over dur seconds.
//   <t> end                     Releases anything still held and stops.
// '#' starts a comment.
//
// Start a script with the FINALS_INPUT_SCRIPT environment variable (read at startup), or with the console
// command Finals.Input.Run <path>. Either way, nothing plays before the local player has a pawn. Several
// clients given the same start time act together, as they share the machine's clock. Not built in Shipping.

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogFinalsInput, Log, All);

namespace FinalsInputDriver
{
	struct FEvent
	{
		double Time = 0.0;
		FString Command;
		FKey Key;
		FVector2D Mouse = FVector2D::ZeroVector;
		double Duration = 0.0;
	};

	struct FMouseMove
	{
		double Start = 0.0;
		double End = 0.0;
		FVector2D Total = FVector2D::ZeroVector;
		FVector2D Sent = FVector2D::ZeroVector;
	};

	class FDriver
	{
	public:
		bool Load(const FString& Path)
		{
			TArray<FString> Lines;
			if (!FFileHelper::LoadFileToStringArray(Lines, *Path))
			{
				UE_LOG(LogFinalsInput, Error, TEXT("Cannot read input script %s"), *Path);
				return false;
			}

			Stop();
			StartUnixMs = 0;
			for (int32 Index = 0; Index < Lines.Num(); ++Index)
			{
				FString Line = Lines[Index];
				int32 Hash;
				if (Line.FindChar(TEXT('#'), Hash))
				{
					Line.LeftInline(Hash);
				}
				TArray<FString> Words;
				Line.ParseIntoArrayWS(Words);
				if (Words.IsEmpty())
				{
					continue;
				}
				if (Words[0] == TEXT("start") && Words.Num() == 2)
				{
					StartUnixMs = FCString::Atoi64(*Words[1]);
					continue;
				}

				FEvent Event;
				Event.Time = FCString::Atod(*Words[0]);
				Event.Command = Words.Num() > 1 ? Words[1].ToLower() : FString();
				bool bValid = false;
				if ((Event.Command == TEXT("press") || Event.Command == TEXT("release")) && Words.Num() == 3)
				{
					Event.Key = FKey(*Words[2]);
					bValid = Event.Key.IsValid();
				}
				else if (Event.Command == TEXT("mouse") && Words.Num() == 5)
				{
					Event.Mouse = FVector2D(FCString::Atod(*Words[2]), FCString::Atod(*Words[3]));
					Event.Duration = FMath::Max(0.0, FCString::Atod(*Words[4]));
					bValid = true;
				}
				else if (Event.Command == TEXT("end") && Words.Num() == 2)
				{
					bValid = true;
				}
				if (!bValid)
				{
					UE_LOG(LogFinalsInput, Error, TEXT("%s:%d: cannot read '%s'"), *Path, Index + 1, *Lines[Index]);
					Events.Reset();
					return false;
				}
				Events.Add(Event);
			}
			Events.StableSort([](const FEvent& A, const FEvent& B) { return A.Time < B.Time; });
			ScriptPath = Path;
			UE_LOG(LogFinalsInput, Log, TEXT("Loaded %d events from %s"), Events.Num(), *Path);

			TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FDriver::Tick));
			return true;
		}

		void Stop()
		{
			if (TickHandle.IsValid())
			{
				FTSTicker::RemoveTicker(TickHandle);
				TickHandle.Reset();
			}
			Events.Reset();
			MouseMoves.Reset();
			NextEvent = 0;
			ZeroSeconds = -1.0;
		}

	private:
		static UGameViewportClient* GetViewportClient()
		{
			return GEngine ? GEngine->GameViewport.Get() : nullptr;
		}

		static bool HasPawn(UGameViewportClient* ViewportClient)
		{
			UWorld* World = ViewportClient ? ViewportClient->GetWorld() : nullptr;
			APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
			return Controller && Controller->GetPawn();
		}

		bool Tick(float DeltaTime)
		{
			UGameViewportClient* ViewportClient = GetViewportClient();
			if (!ViewportClient || !ViewportClient->Viewport)
			{
				return true;
			}

			const double Now = FPlatformTime::Seconds();
			if (ZeroSeconds < 0.0)
			{
				if (!HasPawn(ViewportClient))
				{
					return true;
				}
				if (StartUnixMs > 0)
				{
					const FDateTime UtcNow = FDateTime::UtcNow();
					const int64 NowUnixMs = UtcNow.ToUnixTimestamp() * 1000 + UtcNow.GetMillisecond();
					ZeroSeconds = Now + (StartUnixMs - NowUnixMs) / 1000.0;
				}
				else
				{
					ZeroSeconds = Now;
				}
				UE_LOG(LogFinalsInput, Log, TEXT("Script second 0 is at %.4f (platform seconds)"), ZeroSeconds);
			}

			const double ScriptTime = Now - ZeroSeconds;
			const FInputDeviceId Device = IPlatformInputDeviceMapper::Get().GetDefaultInputDevice();
			FViewport* Viewport = ViewportClient->Viewport;

			while (NextEvent < Events.Num() && Events[NextEvent].Time <= ScriptTime)
			{
				const FEvent& Event = Events[NextEvent++];
				if (Event.Command == TEXT("press") || Event.Command == TEXT("release"))
				{
					const EInputEvent Type = Event.Command == TEXT("press") ? IE_Pressed : IE_Released;
					ViewportClient->InputKey(FInputKeyEventArgs(Viewport, Device, Event.Key, Type, FPlatformTime::Cycles64()));
					if (Type == IE_Pressed)
					{
						Held.Add(Event.Key);
					}
					else
					{
						Held.Remove(Event.Key);
					}
				}
				else if (Event.Command == TEXT("mouse"))
				{
					MouseMoves.Add({ Event.Time, Event.Time + Event.Duration, Event.Mouse, FVector2D::ZeroVector });
				}
				UE_LOG(LogFinalsInput, Log, TEXT("INPUT t=%.4f script=%.3f %s %s"), Now, ScriptTime, *Event.Command,
					Event.Command == TEXT("mouse") ? *Event.Mouse.ToString() : *Event.Key.ToString());

				if (Event.Command == TEXT("end"))
				{
					for (const FKey& Key : Held)
					{
						ViewportClient->InputKey(FInputKeyEventArgs(Viewport, Device, Key, IE_Released, FPlatformTime::Cycles64()));
					}
					Held.Reset();
					UE_LOG(LogFinalsInput, Log, TEXT("Finished %s"), *ScriptPath);
					TickHandle.Reset();
					Events.Reset();
					return false;
				}
			}

			// Mouse movement is spread over frames like a real mouse, one axis event per frame and axis.
			for (int32 Index = MouseMoves.Num() - 1; Index >= 0; --Index)
			{
				FMouseMove& Move = MouseMoves[Index];
				const double Alpha = Move.End > Move.Start ? FMath::Clamp((ScriptTime - Move.Start) / (Move.End - Move.Start), 0.0, 1.0) : 1.0;
				const FVector2D Delta = Move.Total * Alpha - Move.Sent;
				Move.Sent += Delta;
				if (!FMath::IsNearlyZero(Delta.X))
				{
					ViewportClient->InputAxis(FInputKeyEventArgs(Viewport, Device, EKeys::MouseX, float(Delta.X), DeltaTime, 1, FPlatformTime::Cycles64()));
				}
				if (!FMath::IsNearlyZero(Delta.Y))
				{
					ViewportClient->InputAxis(FInputKeyEventArgs(Viewport, Device, EKeys::MouseY, float(Delta.Y), DeltaTime, 1, FPlatformTime::Cycles64()));
				}
				if (Alpha >= 1.0)
				{
					MouseMoves.RemoveAt(Index);
				}
			}
			return true;
		}

		TArray<FEvent> Events;
		TArray<FMouseMove> MouseMoves;
		TSet<FKey> Held;
		FString ScriptPath;
		int64 StartUnixMs = 0;
		int32 NextEvent = 0;
		double ZeroSeconds = -1.0;
		FTSTicker::FDelegateHandle TickHandle;
	};

	static FDriver& GetDriver()
	{
		static FDriver Driver;
		return Driver;
	}

	static FAutoConsoleCommand RunCommand(
		TEXT("Finals.Input.Run"),
		TEXT("Plays a timed input script into the game viewport. Usage: Finals.Input.Run <path>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() == 1)
			{
				GetDriver().Load(Args[0]);
			}
			else
			{
				UE_LOG(LogFinalsInput, Error, TEXT("Usage: Finals.Input.Run <path>"));
			}
		}));

	static FAutoConsoleCommand StopCommand(
		TEXT("Finals.Input.Stop"),
		TEXT("Stops the input script."),
		FConsoleCommandDelegate::CreateLambda([]() { GetDriver().Stop(); }));

	// Loads the script named by FINALS_INPUT_SCRIPT once the engine is running.
	static FDelayedAutoRegisterHelper LoadFromEnvironment(EDelayedRegisterRunPhase::EndOfEngineInit, []()
	{
		const FString Path = FPlatformMisc::GetEnvironmentVariable(TEXT("FINALS_INPUT_SCRIPT"));
		if (!Path.IsEmpty() && !GIsEditor && !IsRunningDedicatedServer())
		{
			GetDriver().Load(Path);
		}
	});
}

#endif // !UE_BUILD_SHIPPING
