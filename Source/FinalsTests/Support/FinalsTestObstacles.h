// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class AActor;
class UWorld;

namespace FinalsTests
{
	/**
	 * Puts a solid, invisible box into the world, like a wall of a level: it blocks characters and cameras.
	 * Not replicated. In a multiplayer test, add it to the server's world and to every client's.
	 */
	AActor* AddBox(UWorld& World, const FVector& Center, const FVector& Size, const FRotator& Rotation = FRotator::ZeroRotator);
}
