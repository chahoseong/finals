// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Logs every Finals character once per frame while Finals.Trace.Movement is 1, so that a play test can
// compare what the server, the owner and an observer saw at the same moment. Not built in Shipping.
//
// One line per character and frame:
//   TRACE t=<platform seconds> world=<Server|Client> pawn=<name> player=<name> role=<local role>
//         loc=<actor location> yaw=<actor yaw> mesh=<mesh location> meshyaw=<mesh yaw>
//         vel=<horizontal velocity> speed=<anim speed> dir=<anim direction> moving=<0|1>
//         ctrl=<control pitch,yaw, or - where the character has no controller>
//         aim=<0|1> max=<maximum speed of the movement component>
//         cam=<location of the view> view=<its pitch,yaw> fov=<its field of view>, local player only
// t uses FPlatformTime::Seconds, the machine-wide performance counter, so lines from different processes
// on the same machine can be ordered. Lines are written right after the world's actors have ticked, so t
// is close to when this frame's movement happened: a client's own move, and on the server the moves
// received at the start of the frame. The mesh fields show where the character is drawn: on other
// clients the movement component smooths the mesh towards the replicated actor location.

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Animation/FinalsAnimInstance.h"
#include "Character/FinalsCharacter.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogFinalsTrace, Log, All);

namespace FinalsMovementTrace
{
	static int32 GEnabled = 0;
	static FAutoConsoleVariableRef CVarEnabled(
		TEXT("Finals.Trace.Movement"),
		GEnabled,
		TEXT("1: log every Finals character's location, rotation, velocity and animation inputs once per frame."));

	static const TCHAR* RoleName(ENetRole Role)
	{
		switch (Role)
		{
		case ROLE_Authority: return TEXT("Authority");
		case ROLE_AutonomousProxy: return TEXT("Autonomous");
		case ROLE_SimulatedProxy: return TEXT("Simulated");
		default: return TEXT("None");
		}
	}

	static void OnPostActorTick(UWorld* World, ELevelTick, float)
	{
		if (!GEnabled || !World || !World->IsGameWorld())
		{
			return;
		}

		const double Now = FPlatformTime::Seconds();
		const TCHAR* WorldName = World->GetNetMode() == NM_Client ? TEXT("Client") : TEXT("Server");
		for (TActorIterator<AFinalsCharacter> It(World); It; ++It)
		{
			const AFinalsCharacter* Character = *It;
			const USkeletalMeshComponent* Mesh = Character->GetMesh();
			const UFinalsAnimInstance* Anim = Mesh ? Cast<UFinalsAnimInstance>(Mesh->GetAnimInstance()) : nullptr;
			const APlayerState* PlayerState = Character->GetPlayerState();
			const FVector Location = Character->GetActorLocation();
			const FVector MeshLocation = Mesh ? Mesh->GetComponentLocation() : FVector::ZeroVector;
			const FVector Velocity = Character->GetVelocity();
			const AController* Controller = Character->GetController();
			const FString Control = Controller
				? FString::Printf(TEXT("%.2f,%.2f"), Controller->GetControlRotation().GetNormalized().Pitch, Controller->GetControlRotation().Yaw)
				: FString(TEXT("-"));

			// What the player sees, after everything that has a say in the camera.
			FString View;
			if (const APlayerController* Player = Cast<APlayerController>(Controller); Player && Player->IsLocalController() && Player->PlayerCameraManager)
			{
				const FMinimalViewInfo& Pov = Player->PlayerCameraManager->GetCameraCacheView();
				const FRotator Rotation = Pov.Rotation.GetNormalized();
				View = FString::Printf(TEXT(" cam=%.2f,%.2f,%.2f view=%.3f,%.3f fov=%.3f"),
					Pov.Location.X, Pov.Location.Y, Pov.Location.Z, Rotation.Pitch, Rotation.Yaw, Pov.FOV);
			}

			UE_LOG(LogFinalsTrace, Log,
				TEXT("TRACE t=%.4f world=%s pawn=%s player=%s role=%s loc=%.1f,%.1f,%.1f yaw=%.2f mesh=%.1f,%.1f,%.1f meshyaw=%.2f vel=%.1f,%.1f speed=%.1f dir=%.1f moving=%d ctrl=%s aim=%d max=%.1f%s"),
				Now, WorldName, *Character->GetName(), PlayerState ? *PlayerState->GetPlayerName() : TEXT("-"),
				RoleName(Character->GetLocalRole()),
				Location.X, Location.Y, Location.Z, Character->GetActorRotation().Yaw,
				MeshLocation.X, MeshLocation.Y, MeshLocation.Z, Mesh ? Mesh->GetComponentRotation().Yaw : 0.0,
				Velocity.X, Velocity.Y,
				Anim ? Anim->GetGroundSpeed() : -1.f, Anim ? Anim->GetDirection() : 0.f, Anim ? int32(Anim->IsMoving()) : -1,
				*Control, int32(Character->IsAiming()), Character->GetCharacterMovement()->GetMaxSpeed(), *View);
		}
	}

	static FDelayedAutoRegisterHelper Register(EDelayedRegisterRunPhase::EndOfEngineInit, []()
	{
		FWorldDelegates::OnWorldPostActorTick.AddStatic(&OnPostActorTick);
	});
}

#endif // !UE_BUILD_SHIPPING
