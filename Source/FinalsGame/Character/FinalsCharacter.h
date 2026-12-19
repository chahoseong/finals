// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "FinalsCharacter.generated.h"

class UCameraComponent;
class USkeletalMeshComponent;
class USpringArmComponent;

/**
 * The player character: a third-person rifleman seen over the right shoulder.
 *
 * Every machine has a copy: the server (authority), the owning client (autonomous proxy) and the other
 * clients (simulated proxies). The CharacterMovementComponent predicts the owner's moves, has the server
 * confirm or correct them, and replicates the result to the others. This class adds no replicated state.
 *
 * Meshes and the animation Blueprint are set in the Blueprint subclass.
 */
UCLASS()
class AFinalsCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AFinalsCharacter(const FObjectInitializer& ObjectInitializer);

	USpringArmComponent* GetCameraBoom() const { return CameraBoom; }
	UCameraComponent* GetFollowCamera() const { return FollowCamera; }
	USkeletalMeshComponent* GetWeaponMesh() const { return WeaponMesh; }

	/** Bone or socket on the character mesh that holds the weapon. */
	static const FName WeaponAttachSocket;

protected:
	/**
	 * Holds the camera behind the right shoulder and turns with the control rotation. Every copy has one,
	 * but only the local player's view uses it.
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
	TObjectPtr<USpringArmComponent> CameraBoom;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
	TObjectPtr<UCameraComponent> FollowCamera;

	/** Cosmetic rifle. Each copy creates its own; nothing about it is replicated. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<USkeletalMeshComponent> WeaponMesh;
};
