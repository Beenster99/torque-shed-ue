// [AI traffic, stage 5] The traffic's sounds: the nearest few vehicles' engines, tyres and the rush of air off a big one
// passing, and the odd one-shot (a lorry's or bus's air brakes letting go as it stops, a bus's doors at a stop). It reads
// where every vehicle is from ATorqueTraffic::Views (World/TorqueTraffic.h) and plays the loops made by
// Tools/audio/make_traffic_sounds.py (Data/Audio/Traffic, read by UTorqueSfx) through UTorqueSfx's loops, each one's pitch
// from a gearbox of its own (so you hear it change up), its load (Accel) and the Doppler shift as it passes you.
// Other bikers (EKind::Biker) each get one of our own engine recordings, picked by their id, louder than the cars.
// Made by the traffic's hook (Traffic/TrafficHooks.h OnKeep) whenever there is traffic; silent when there's none (the
// Traffic setting off, or no ride). Every machine runs its own: sounds aren't sent.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "TrafficSound.generated.h"

class USceneComponent;

UCLASS(NotPlaceable, Transient)
class ATorqueTrafficSound : public AActor
{
	GENERATED_BODY()

public:
	ATorqueTrafficSound();
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	static constexpr int32 Slots = 8;        // vehicles heard at once (the nearest, the loud ones weighted nearer)
	static constexpr double HearM = 320.0;   // none heard farther than this

private:
	struct FSlot
	{
		uint32 Id = 0;                  // the vehicle in this slot (0: empty)
		uint8 Kind = 0;
		int32 Engine = 0, Tyres = 0, Wind = 0;   // UTorqueSfx loops
		int32 Gear = 0;
		double Pitch = 1.0, Doppler = 1.0, LastV = 0.0, Stood = 0.0;
		bool bStopSounded = true, bDoorsSounded = true;
	};
	FSlot Slot[Slots];
	UPROPERTY(Transient) TArray<TObjectPtr<USceneComponent>> Ears;   // one per slot, on its vehicle
	FVector LastEye = FVector::ZeroVector, EyeVel = FVector::ZeroVector;
	bool bEyeKnown = false;
	uint32 Rand = 0x9e3779b9u;

	FVector Eye() const;
	void Empty(int32 S, bool bFree);
	float Chance();
};
