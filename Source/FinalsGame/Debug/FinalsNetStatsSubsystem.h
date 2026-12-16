// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "FinalsNetStatsSubsystem.generated.h"

class APlayerController;
class UCanvas;
class UNetConnection;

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
 * finals.NetStats.Log 0|1   Statistics in the log, once per second.
 *
 * Profiles are switched with the engine's commands, NetEmulation.PktEmulationProfile <Name> and
 * NetEmulation.Off, or chosen at startup with -PktEmulationProfile=<Name>.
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
private:
	/** The connection to the server, or null until the client has joined and after the connection closes. */
	const UNetConnection* FindServerConnection() const;

	/** Returns false when there is no connection or the engine has not measured it yet. */
	bool TryReadStats(FFinalsNetStats& OutStats) const;

	bool LogStats(float DeltaTime);
	void DrawOverlay(UCanvas* Canvas, APlayerController* PlayerController);

	FTSTicker::FDelegateHandle LogTickerHandle;
	FDelegateHandle DrawHandle;
#endif // WITH_FINALS_NET_STATS
};
