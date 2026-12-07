// [AI traffic, stage 6] The AI bikers drawn on Ride UK's roads (beenster, Nov 30 2026: "we do want them to wave or nod
// at us as we pass them"). Plan: https://claude.ai/code/artifact/bc25348b-c815-43c7-93a5-f8fb4235845d
//
// The traffic (Traffic/TrafficCore.h, ATorqueTraffic) moves every vehicle, bikers included; the bikers' riding is
// Traffic/BikerBrain.h's. This actor, one per ride, only draws the bikers where the traffic says they are, and makes
// them solid:
//   - each biker as a handful of instances (Tools/blender_ai_bikers.py's models, in the ride's prop kit): its bike, its
//     two wheels (turning), its rider, the left arm about the shoulder and the head about the neck, so the head nods and
//     the arm comes off the bar to wave with no skinned mesh; the rider's jacket, helmet and trousers coloured per
//     instance (M_RideFacade), each biker dressed its own way from its id; the far versions are the models' own LODs;
//   - a glow on each headlamp and tail lamp, always lit;
//   - the gesture from the vehicle's Aux (BikerBrain's AuxGesture / AuxCount): every co-op machine starts the same nod;
//   - near a bike, each biker as two capsules (the bike, the rider) in its contacts, moving at its speed: hit one at more
//     than about 9 mph and you come off, as with the cars (ATorqueTraffic::Capsules adds them).
// Nothing is drawn while the models aren't in the level (logged once): never a stand-in box.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include <vector>

#include "TorqueAIBikers.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UStaticMesh;
namespace TorqueSim { struct ContactCapsule; }
namespace TorqueTraffic { struct VehicleView; }

UCLASS(NotPlaceable, Transient)
class ATorqueAIBikers : public AActor
{
	GENERATED_BODY()

public:
	ATorqueAIBikers();
	virtual void Tick(float DeltaSeconds) override;

	// The ride's one, found or made (ATorqueTraffic calls it when it is made).
	static ATorqueAIBikers* Keep(UWorld* InWorld);
	// The bikers within 40 m of (X, Y, Z) (the bike sim's frame: m, y up) as moving capsules for its contacts.
	static void AddCapsules(const UWorld* InWorld, double X, double Y, double Z, std::vector<TorqueSim::ContactCapsule>& Out);
	// For the log and TorqueShedTest ("aibikers:count", "aibikers:models", "aibikers:where").
	static FString Test(const UWorld* InWorld, const FString& What);
	// [179] The engine a biker's bike has (TorqueTraffic::Bikers::Engine, as an int: its sound traffic_biker_<n>), or -1
	// when the models aren't in (TrafficSound then picks by id).
	static int32 EngineOf(const UWorld* InWorld, uint32 Id);

	static constexpr double DrawM = 900.0;   // drawn within this of the camera (m)

private:
	// One AI bike model's pieces and where they sit on it (Data/RideUK/Traffic/ai_bikers.json, bike-local cm).
	struct FModel
	{
		int32 Bike = INDEX_NONE, Wheel[2] = {INDEX_NONE, INDEX_NONE}, Rider = INDEX_NONE, Arm = INDEX_NONE;
		FVector Axle[2] = {FVector::ZeroVector, FVector::ZeroVector};
		double Radius[2] = {0.3, 0.3};
		FVector Shoulder = FVector::ZeroVector, Neck = FVector::ZeroVector;
		FVector HeadLamp = FVector::ZeroVector, TailLamp = FVector::ZeroVector;   // (the middles of their lenses)
		bool bLamps = false;
		double HeadPitchDeg = 0.0;
		int32 EngineKind = 0;   // [179] TorqueTraffic::Bikers::Engine
		bool bV3 = false;   // [178] a V3 (bought) bike's AI version (Data/RideUK/Bought), only on the PC that made it
		bool bOk = false;
	};
	TArray<FModel> Bikes;
	int32 Head = INDEX_NONE;
	// The lamps: a small glowing disc on each headlamp and tail lamp (the trains' lit lamp materials), always on, as
	// riders ride with dipped headlights; no real light (cheap).
	int32 HeadLamps = INDEX_NONE, TailLamps = INDEX_NONE;

	// The pieces, one instanced mesh each (an index into Parts), and the frame the prop kit's models came in.
	UPROPERTY(Transient) TArray<TObjectPtr<UInstancedStaticMeshComponent>> Parts;
	TArray<bool> PartTinted;
	FTransform Fix = FTransform::Identity;
	bool bLoaded = false, bMissingLogged = false;
	void Load();
	int32 ModelFor(uint32 Id) const;   // which of Bikes a biker rides (by id, the same on every co-op machine), or -1
	int32 MakePart(UStaticMesh* Mesh, UMaterialInterface* Material, bool bTinted, const TCHAR* PartName, bool bShadow = true);

	// Each biker's own: how far its wheels have turned, its gesture under way.
	struct FAnim
	{
		double Spin = 0.0;
		int32 Count = -1;
		uint8 Gesture = 0;
		double Since = 1e9;
		double Seen = 0.0;
	};
	TMap<uint32, FAnim> Anims;
	double Now = 0.0;

	// This frame's bikers (the views of kind Biker), nearest first, for the capsules and the tests.
	struct FShown { uint32 Id = 0; double X = 0.0, Y = 0.0, Z = 0.0, Yaw = 0.0, Pitch = 0.0, Lean = 0.0, V = 0.0; int32 Model = 0; double Dist = 0.0; };
	TArray<FShown> Shown;

	double CostMs = 0.0, WorstMs = 0.0, LogClock = 0.0;
	int32 CostFrames = 0;
};
