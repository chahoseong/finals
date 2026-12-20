// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class AFinalsCharacter;

/** Where a character's camera is, measured without using anything the camera's collision computes. In cm. */
namespace FinalsTests
{
	/** The camera relative to its place right at the shoulder: X along the view, Y to the right, Z up. */
	FVector CameraFromShoulder(const AFinalsCharacter& Character);

	/** How far the camera is behind the shoulder. */
	double CameraDistance(const AFinalsCharacter& Character);

	/** How far the line of sight is from where it would be without obstacles. */
	double SightError(const AFinalsCharacter& Character);

	/**
	 * Whether the camera would show the inside of an obstacle: something solid is between the camera and the
	 * near clip plane of a 16:9 screen.
	 */
	bool CameraCutsIntoObstacle(const AFinalsCharacter& Character);

	/** Whether an obstacle separates the camera from the character: no way leads over to the shoulder and back. */
	bool IsCameraBehindObstacle(const AFinalsCharacter& Character);
}
