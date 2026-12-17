// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FinalsGame.h"
#include "Modules/ModuleManager.h"

// Dedicated servers, and clients outside Shipping, keep their 1 ms timer while their window is hidden.
#define FINALS_KEEP_TIMER_RESOLUTION (PLATFORM_WINDOWS && !WITH_EDITOR && (UE_SERVER || !UE_BUILD_SHIPPING))

#if FINALS_KEEP_TIMER_RESOLUTION
#include "Windows/WindowsHWrapper.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFinalsGame, Log, All);

namespace FinalsGame
{
	/**
	 * The engine asks Windows for a 1 ms timer (timeBeginPeriod) so that the frame-rate limiter can sleep
	 * precisely. Windows 11 stops honoring that request while none of the process's windows is visible:
	 * sleeps fall back to the 15.6 ms system timer, and a server limited to 30 Hz runs at about 21 Hz
	 * when its console window is minimized or covered. Every client's RTT then rises by about 13 ms, which
	 * corrupts any latency measurement. Opting out of that throttling keeps the tick rate independent of
	 * the desktop layout.
	 */
	static void KeepTimerResolutionWhenHidden()
	{
#if FINALS_KEEP_TIMER_RESOLUTION
		PROCESS_POWER_THROTTLING_STATE State = {};
		State.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
		State.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
		State.StateMask = 0; // 0 = do not ignore timer resolution requests, i.e. always honor them.

		if (::SetProcessInformation(::GetCurrentProcess(), ProcessPowerThrottling, &State, sizeof(State)))
		{
			UE_LOG(LogFinalsGame, Log, TEXT("Timer resolution requests are honored while the window is hidden."));
		}
		else
		{
			UE_LOG(LogFinalsGame, Warning, TEXT("Could not opt out of timer resolution throttling (error %u)."), ::GetLastError());
		}
#endif
	}
}

class FFinalsGameModule : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override
	{
		FinalsGame::KeepTimerResolutionWhenHidden();
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE( FFinalsGameModule, FinalsGame, "FinalsGame" );
