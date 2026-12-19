// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Character/FinalsCharacterMovementComponent.h"

#include "Character/FinalsCharacter.h"

namespace FinalsCharacterMovement
{
	/** A move of the owning client, kept until the server has confirmed it. */
	class FSavedMove : public FSavedMove_Character
	{
		using Super = FSavedMove_Character;

	public:
		static constexpr uint8 FLAG_WantsToAim = FLAG_Custom_0;

		virtual void Clear() override
		{
			Super::Clear();
			bWantsToAim = false;
		}

		virtual void SetMoveFor(ACharacter* Character, float InDeltaTime, FVector const& NewAccel, FNetworkPredictionData_Client_Character& ClientData) override
		{
			Super::SetMoveFor(Character, InDeltaTime, NewAccel, ClientData);
			bWantsToAim = CastChecked<UFinalsCharacterMovementComponent>(Character->GetCharacterMovement())->WantsToAim();
		}

		// The engine also compares these flags: moves that differ in them are not combined into one, and a move
		// that changes them is sent again until the server has acknowledged it.
		virtual uint8 GetCompressedFlags() const override
		{
			return Super::GetCompressedFlags() | (bWantsToAim ? FLAG_WantsToAim : 0);
		}

	private:
		bool bWantsToAim = false;
	};

	class FPredictionData : public FNetworkPredictionData_Client_Character
	{
	public:
		using FNetworkPredictionData_Client_Character::FNetworkPredictionData_Client_Character;

		virtual FSavedMovePtr AllocateNewMove() override
		{
			return FSavedMovePtr(new FSavedMove());
		}
	};
}

FNetworkPredictionData_Client* UFinalsCharacterMovementComponent::GetPredictionData_Client() const
{
	if (!ClientPredictionData)
	{
		UFinalsCharacterMovementComponent* MutableThis = const_cast<UFinalsCharacterMovementComponent*>(this);
		MutableThis->ClientPredictionData = new FinalsCharacterMovement::FPredictionData(*this);
	}
	return ClientPredictionData;
}

void UFinalsCharacterMovementComponent::UpdateFromCompressedFlags(uint8 Flags)
{
	Super::UpdateFromCompressedFlags(Flags);
	bWantsToAim = (Flags & FinalsCharacterMovement::FSavedMove::FLAG_WantsToAim) != 0;
}

bool UFinalsCharacterMovementComponent::ClientUpdatePositionAfterServerUpdate()
{
	// Replaying the unconfirmed moves sets bWantsToAim to what each of them was made with. The engine puts
	// back the inputs it knows, such as bWantsToCrouch; this one has to be put back here, or the move that
	// follows in this frame would be made with the aim of an old one.
	const bool bRealWantsToAim = bWantsToAim;
	const bool bReplayed = Super::ClientUpdatePositionAfterServerUpdate();
	bWantsToAim = bRealWantsToAim;
	return bReplayed;
}

void UFinalsCharacterMovementComponent::UpdateCharacterStateBeforeMovement(float DeltaSeconds)
{
	Super::UpdateCharacterStateBeforeMovement(DeltaSeconds);

	// Other clients get the state from the server instead.
	AFinalsCharacter* Character = Cast<AFinalsCharacter>(CharacterOwner);
	if (Character && Character->GetLocalRole() != ROLE_SimulatedProxy)
	{
		Character->SetIsAiming(bWantsToAim && Character->CanAim());
	}
}

float UFinalsCharacterMovementComponent::GetMaxSpeed() const
{
	const float MaxSpeed = Super::GetMaxSpeed();
	const AFinalsCharacter* Character = Cast<AFinalsCharacter>(CharacterOwner);
	return Character && Character->IsAiming() && IsMovingOnGround() ? FMath::Min(MaxSpeed, MaxWalkSpeedAiming) : MaxSpeed;
}

void UFinalsCharacterMovementComponent::ApplyVelocityBraking(float DeltaTime, float Friction, float BrakingDeceleration)
{
	// Only while the player keeps going roughly the same way: letting go or turning back brakes as usual.
	// This depends on nothing but the velocity and this move's input, so a replayed move slows down the same way.
	const AFinalsCharacter* Character = Cast<AFinalsCharacter>(CharacterOwner);
	if (Character && Character->IsAiming() && IsMovingOnGround() && (Acceleration | Velocity) > 0.0 && IsExceedingMaxSpeed(GetMaxSpeed()))
	{
		Friction = 0.f;
		BrakingDeceleration = AimingDeceleration;
	}
	Super::ApplyVelocityBraking(DeltaTime, Friction, BrakingDeceleration);
}
