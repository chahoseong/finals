// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Support/FinalsNetworkTest.h"

#if ENABLE_PIE_NETWORK_TEST

FINALS_NETWORK_TEST_CLASS(MovementNetwork, "Finals.Character")
{
	TEST_METHOD(WalkingForward_MovesTheCharacterForEveryone)
	{
		Hold(0, MoveAction, FInputActionValue(FVector2D(0.0, 1.0)), 1.0);
		Wait(0.5);
		Network
			.ThenServer([this](FState& Server) { CheckWalked(*ServerCharacter(Server, 0)); })
			.ThenClient(0, [this](FState& A) { CheckWalked(*OwnCharacter(A)); })
			.ThenClient(1, [this](FState& B)
			{
				CheckWalked(*OtherCharacter(B));
				ASSERT_THAT(IsNear(OwnCharacter(B)->GetActorLocation().X, 0.0, 1.0));
			});
	}
};

#endif // ENABLE_PIE_NETWORK_TEST
