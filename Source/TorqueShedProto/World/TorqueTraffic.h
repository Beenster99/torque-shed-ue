// [AI traffic] Cars, vans, lorries, buses and other bikers on Ride UK's roads: the Unreal side of the traffic
// (Traffic/TrafficCore.h, plain C++). Plan: https://claude.ai/code/artifact/bc25348b-c815-43c7-93a5-f8fb4235845d
//
// One per ride. The host (or a solo game) runs the stream: a rail for the road each rider is on (Traffic/TrafficRoads.h),
// vehicles made out of sight round them and driven along it, and five times a second the vehicles sent to the crew as
// numbers (Snap, replicated), with the rails' keys, so every machine shows the same vehicle in the same place.
// Every machine then:
//   - draws the vehicles: cars as the Fab cars the car parks use (ATorqueRideWorld::PropModel, the parked car props),
//     the other kinds as the stage 5 models where they are in (Data/RideUK/Traffic/traffic.json), each an instance of
//     its model, near ones casting shadows; bikers are drawn by the bikers' own actor (Traffic/TrafficHooks.h);
//   - after dark, real headlight beams on the nearest few only;
//   - gives a bike its contacts: the vehicles near it as moving capsules (hit one faster than about 9 mph and you come
//     off, BikeSim's RIDER_KNOCK); a bike that bumps one stops it with its hazards on for a few seconds.
// The frame governor (the host's): when the frame (the game thread, the drawing thread or the GPU, whichever is the
// longest) runs over its budget, traffic is the first thing thinned: fewer vehicles are let out (Settings::Cap), out of
// sight; with room again they come back. The amount slider sets the most, never the least.
// Settings > Gameplay: Traffic (off by default), Other bikers, Amount of traffic, Driver speed: the host's for everyone
// (ATorqueGameState). Its game-thread time is the "traffic" line of the ride's costs.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include <memory>
#include <unordered_map>
#include <vector>

#include "Traffic/TrafficCore.h"   // (the full types: the generated code instantiates the vectors' destructors, MSVC C2036)
#include "Traffic/TrafficLooks.h"

#include "TorqueTraffic.generated.h"

class ATorqueBikePawn;
class ATorqueRideWorld;
class UInstancedStaticMeshComponent;
class USpotLightComponent;
class UPointLightComponent;
class UStaticMesh;
namespace TorqueSim { struct ContactCapsule; }
namespace TorqueWorld { class RidePlan; }

USTRUCT()
struct FTorqueTrafficRail
{
	GENERATED_BODY()
	UPROPERTY() int32 Id = 0;
	UPROPERTY() FString Key;
};

UCLASS(NotPlaceable, Transient)
class ATorqueTraffic : public AActor
{
	GENERATED_BODY()

public:
	ATorqueTraffic();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// The ride world, every 0.2 s: the traffic stood up for this ride (the host spawns it; a client's comes from the host).
	static void Keep(ATorqueRideWorld* Ride, const std::shared_ptr<TorqueWorld::RidePlan>& Plan, const FVector2D& RiderAt);
	// Where every vehicle is drawn this frame (the bikers' and the vehicles' threads read this), null with no traffic.
	static const std::vector<TorqueTraffic::VehicleView>* Views(const UWorld* InWorld);
	// The vehicles within 40 m of (X, Y, Z) (the bike sim's frame: m, y up) as moving capsules for its contacts (and the
	// hooked ones: the bikers').
	static void Capsules(const UWorld* InWorld, double X, double Y, double Z, std::vector<TorqueSim::ContactCapsule>& Out);
	// Whether any vehicle is within Reach (m) of (X, Z) now (a bike makes its contacts for it).
	static bool AnyNear(const UWorld* InWorld, double X, double Z, double Reach);
	// For the log and TorqueShedTest traffic:<what>: "status" (how many, wanted, cap, cost), "check" (the stream's checks),
	// "near" (the nearest vehicle), "goto" (our bike put on the road ahead of the nearest vehicle coming towards it).
	static FString Test(const UWorld* InWorld, const FString& What, ATorqueBikePawn* Bike = nullptr);
	// [178] The robot rider's (TorqueBikePawn's -TorqueAutoRide) point to steer for: on its own side of the ride's road, on
	// the lane line, round roundabouts the way the road goes (TorqueTraffic::AimRider). (X, Z) and (Hx, Hz) the bike's place
	// and heading (the ride's frame). False with no ride plan here (a client), or off the road: it steers by its route.
	static bool RobotAim(const UWorld* InWorld, double X, double Z, double Hx, double Hz, double Look, TorqueTraffic::RiderAim& Out);

	static constexpr double DrawM = 1000.0;      // vehicles drawn within this of the camera (they despawn at 950 m)
	static constexpr double ShadowM = 150.0;     // and cast shadows within this
	static constexpr double BeamM = 150.0;       // real headlight beams on the nearest few within this, after dark
	static constexpr int32 Beams = 6;            // [179] (beenster, 177 co-op ride: lamps that "cast a headlight spread
	                                             // (like ours do)"; 3 lit only the nearest cars)
	static constexpr double GlowM = 60.0;        // [179] red light off the tail and brake lamps on the road behind
	static constexpr int32 Glows = 4;            // the nearest few
	static constexpr double SendEvery = 0.2;     // the host's snapshots, s
	static constexpr double BudgetMs = 15.5;     // the frame governor's budget (a 60 fps floor with some room)
	static constexpr int32 FeedersMost = 8;      // [stage 4] side roads' rails kept round the riders

	// (replicated: the host's rails and its latest snapshot of the vehicles)
	UPROPERTY(Replicated) TArray<FTorqueTrafficRail> RailKeys;
	UPROPERTY(Replicated) TArray<float> Snap;
	UPROPERTY(Replicated) float SnapTime = 0.0f;
	UPROPERTY(Replicated) int32 SnapSeq = 0;

private:
	std::shared_ptr<TorqueWorld::RidePlan> Plan;
	std::unique_ptr<TorqueTraffic::Stream> Traffic;
	// [178] the robot rider's rail (the ride's road), the plan it was made from, where it was along it, when to try again
	std::unique_ptr<TorqueTraffic::Rail> RobotRail;
	std::shared_ptr<TorqueWorld::RidePlan> RobotPlan;
	double RobotHint = TorqueTraffic::NaN, RobotRetry = 0.0;
	std::vector<TorqueTraffic::VehicleView> Shown;
	bool bHost = true;
	int32 SeenSeq = -1;
	double SinceSend = 0.0, SinceRails = 0.0;
	void MakeStream();
	void KeepRails(const std::vector<TorqueTraffic::Rider>& Riders);
	void FollowHost();
	void GatherRiders(std::vector<TorqueTraffic::Rider>& Out) const;
	void ReadSettings();
	void Govern(float Dt);
	void BumpCheck(const std::vector<TorqueTraffic::Rider>& Riders);
	FVector Eye() const;
	double ClockNow() const;

	// Drawing: one instanced mesh per (model, shadowed).
	UPROPERTY(Transient) TMap<int32, TObjectPtr<UInstancedStaticMeshComponent>> Parts;   // (mesh index x 2 + 1 when shadowed)
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMesh>> Meshes;
	UPROPERTY(Transient) TArray<TObjectPtr<USpotLightComponent>> BeamLights;
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> GlowLights;   // [179] tail and brake lamps' red
	struct FSize { double HalfLong = 2.2, HalfWide = 0.9, Height = 1.5; };
	std::unordered_map<uint32_t, FSize> Sizes;   // by vehicle id: its model's size as drawn (for the capsules)
	int32 MeshIndex(UStaticMesh* M);
	void Draw(float Dt);
	// [stage 5] The vans, lorries, buses, coach and tractor (Data/RideUK/Traffic/traffic.json): their parts' and wheels'
	// meshes (indices into Meshes, -1 not in this build), and how far each vehicle's wheels have rolled.
	std::shared_ptr<TorqueTraffic::Looks> Looks;
	std::vector<int32> PartMesh, WheelMesh;
	std::unordered_map<uint32_t, double> Rolled;
	void LoadLooks();
	bool Drawable(TorqueTraffic::EKind Kind) const;
	bool OwnModel(TorqueTraffic::EKind Kind) const;
	void HideAll();
	bool bNight = false;

	// The governor's state, and the log's.
	double OverFor = 0.0, UnderFor = 0.0, FrameMs = 0.0;
	int32 Cap = 1000;
	int32 ForceCount = -1;   // -TorqueTrafficCount=N (the frame rate measurement): exactly N round each rider, no governor
	double LogClock = 0.0, CostMs = 0.0, WorstMs = 0.0;
	int32 CostFrames = 0;
};
