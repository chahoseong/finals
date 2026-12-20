// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "FinalsCharacter.generated.h"

class UCameraComponent;
class USkeletalMeshComponent;
class USpringArmComponent;
class UFinalsCharacterMovementComponent;

/**
 * The player character: a third-person rifleman seen over the right shoulder.
 *
 * Every machine has a copy: the server (authority), the owning client (autonomous proxy) and the other
 * clients (simulated proxies). The CharacterMovementComponent predicts the owner's moves, has the server
 * confirm or correct them, and replicates the result to the others.
 *
 * Aiming is part of that movement: UFinalsCharacterMovementComponent sets it with every move on the owner and
 * on the server, and the server replicates it to the other clients. The camera follows it, on the local
 * player's copy only.
 *
 * Meshes and the animation Blueprint are set in the Blueprint subclass.
 */
UCLASS()
class FINALSGAME_API AFinalsCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AFinalsCharacter(const FObjectInitializer& ObjectInitializer);

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void NotifyControllerChanged() override;

	UFinalsCharacterMovementComponent* GetFinalsMovement() const;

	/** Passes on the local player's aim button. Harmless to call every frame. */
	void SetWantsToAim(bool bWants);

	/** Aiming down the sights: predicted on the owner, decided on the server, replicated to the others. */
	bool IsAiming() const { return bIsAiming; }

	/** The rule for when aiming is allowed, checked by the owner and the server. Nothing forbids it yet. */
	bool CanAim() const { return true; }

	/** For the movement component, which decides this with every move. */
	void SetIsAiming(bool bNewIsAiming) { bIsAiming = bNewIsAiming; }

	/** How far the local view has gone from the normal (0) to the aiming one (1), eased. 0 on other copies. */
	float GetAimViewAlpha() const;

	USpringArmComponent* GetCameraBoom() const { return CameraBoom; }
	UCameraComponent* GetFollowCamera() const { return FollowCamera; }
	USkeletalMeshComponent* GetWeaponMesh() const { return WeaponMesh; }

	/** Bone or socket on the character mesh that holds the weapon. */
	static const FName WeaponAttachSocket;

protected:
	virtual void BeginPlay() override;

	/** Moves the local player's camera towards the view for the current state. */
	void UpdateAimView(float DeltaSeconds);

	/**
	 * Camera distance while aiming. The normal distance is CameraBoom's TargetArmLength. Keep the boom's
	 * SocketOffset the same for both: then the camera only slides along the line of sight, and whatever was
	 * under the crosshair stays there at every distance.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Camera|Aiming", meta = (ClampMin = "0", ForceUnits = "cm"))
	float AimArmLength = 150.f;

	/** Horizontal field of view while aiming. The normal one is FollowCamera's. */
	UPROPERTY(EditDefaultsOnly, Category = "Camera|Aiming", meta = (ClampMin = "5", ClampMax = "170", ForceUnits = "deg"))
	float AimFieldOfView = 70.f;

	/** Seconds for the whole way between the two views, either way. */
	UPROPERTY(EditDefaultsOnly, Category = "Camera|Aiming", meta = (ClampMin = "0", ForceUnits = "s"))
	float AimViewTime = 0.2f;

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

private:
	/** Not sent to the owner, who predicts it. */
	UPROPERTY(Replicated)
	bool bIsAiming = false;

	/** Position in the view transition, 0 to 1, linear in time. Reversing goes back from where it is. */
	float AimViewProgress = 0.f;

	float NormalArmLength = 0.f;
	float NormalFieldOfView = 0.f;
};
