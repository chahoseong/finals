// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Engine/EngineBaseTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "FinalsNetStatsSubsystem.generated.h"

class APlayerController;
class UCanvas;
class UNetConnection;
class UNetDriver;

/** The engine has no packet simulation in Shipping, and only the client measures its connection. */
#define WITH_FINALS_NET_STATS (!UE_BUILD_SHIPPING && !UE_SERVER)

/** Statistics the engine keeps for the client's connection to the server. */
struct FFinalsNetStats
{
	/** Average time from sending a packet to receiving its ack, over the last second. */
	float RttMs = 0.f;
	/** Smoothed variation in the transit time of packets received from the server. Incoming only. */
	float JitterMs = 0.f;
	/** Packets reported lost, averaged over the last three seconds. */
	float InLossPercent = 0.f;
	float OutLossPercent = 0.f;
	/** Counted before packet simulation, so packets it drops are included. */
	int32 InPacketsPerSecond = 0;
	int32 OutPacketsPerSecond = 0;
};

/**
 * Client-only network debugging: reads the packet simulation settings in effect and the engine's
 * connection statistics, and shows them in an overlay or writes them to the log (LogFinalsNet).
 *
 * finals.NetStats 0|1       Overlay.
 * finals.NetStats.Log 0|1   Statistics in the log, once per second. Always on while a schedule runs.
 * finals.Net.EmulationSchedule <SegmentSeconds> <Profile> <Profile> ...
 *                           Switches between Off, Good, Average and Bad on a timetable, starting
 *                           once the client has joined a server. The last profile stays applied.
 */
UCLASS()
class UFinalsNetStatsSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

#if WITH_FINALS_NET_STATS
	/** Replaces any running schedule. Returns false and changes nothing if an argument is invalid. */
	bool StartEmulationSchedule(const FString& SegmentSecondsText, TConstArrayView<FString> ProfileNames, FString& OutError);

private:
	/** The connection to the server, or null until the client has joined and after the connection closes. */
	const UNetConnection* FindServerConnection() const;

	/** Returns false when there is no connection or the engine has not measured it yet. */
	bool TryReadStats(FFinalsNetStats& OutStats) const;

	bool IsScheduleActive() const { return ScheduleProfiles.Num() > 0; }
	bool IsScheduleRunning() const { return IsScheduleActive() && ScheduleSegment != INDEX_NONE; }

	bool TickSchedule(float DeltaTime);
	void StartSegment(int32 Segment);
	void AbortSchedule(const FString& Reason, const FString& Detail = FString());
	void ClearSchedule();

	void OnNetworkFailure(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& Error);
	void OnTravelFailure(UWorld* World, ETravelFailure::Type FailureType, const FString& Error);

	bool LogStats(float DeltaTime);
	void DrawOverlay(UCanvas* Canvas, APlayerController* PlayerController);

	/** Requested profiles, one per segment. Empty when there is no schedule. */
	TArray<FString> ScheduleProfiles;
	float ScheduleSegmentSeconds = 0.f;
	/** Index into ScheduleProfiles; INDEX_NONE while waiting for the connection. */
	int32 ScheduleSegment = INDEX_NONE;
	double SegmentStartSeconds = 0.0;

	FTSTicker::FDelegateHandle ScheduleTickerHandle;
	FTSTicker::FDelegateHandle LogTickerHandle;
	FDelegateHandle DrawHandle;
	FDelegateHandle NetworkFailureHandle;
	FDelegateHandle TravelFailureHandle;
#endif // WITH_FINALS_NET_STATS
};
