// The ridden bike in Unreal: holds the plain C++ riding sim (Sim/BikeSim), steps it at a fixed
// 120 Hz, lets it see the world through line traces, and draws it, a chase camera and a small HUD.
//
// Frames. The sim works in metres with y up and z south (Torque Shed's region frame, relative to
// the route's origin). Unreal is centimetres with x east, y south, z up, so a sim point (x, y, z)
// is Unreal (100 x, 100 z, 100 y). Body space in the sim is x right, y up, -z forward; in Unreal
// it is x forward, y right, z up.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "Sim/BikeSim.h"   // the full type: the code Unreal generates for this class deletes it
#include "RiderRig.h"
#include "Shed/TorqueAvatar.h"   // the full type: a member below
#include "SonyPad.h"
#include "TorqueAudio/RideSound.h"   // the full type, as for the sim
#include "TorqueDash.h"   // the dashboard: a member below
#include "TorqueLights.h"   // [lights] the lamps: a member below
#include "TorqueBikePawn.generated.h"

class UStaticMeshComponent;
class UMeshComponent;
class UPoseableMeshComponent;
class UCameraComponent;
class UStaticMesh;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class USoundWaveProcedural;
class UAudioComponent;
class UTorqueNetBikeComponent;
class UTorqueTftComponent;
class UCanvas;
class AHUD;
class FTorquePartsComputer;
class ATorqueForecourtGarage;
struct FTorqueComputerAction;

// A part of the Speed Twin model moved by its slot's offset from geometry mode (the bay's saved fit).
// On a part that turns with a group (the bars with the steering), the offset is in that group's frame,
// so it's set once; a wheel's part spins, so its offset (in the fork's or swingarm's frame) is put
// back on it every frame, on top of the spin.
struct FTorqueRideFit
{
	TWeakObjectPtr<UStaticMeshComponent> Part;
	FTransform Rest;                      // its place on its group, without the fit
	USceneComponent* Spin = nullptr;      // the wheel's pivot it spins on (null: set once)
	USceneComponent* Carrier = nullptr;   // the fork lowers or the swingarm that carry that wheel
	FTransform Move;                      // the offset, in the carrier's frame
};

// [shocks] A piece of a V2 bike's rear shock, worked every frame as the swingarm moves (Fit/ShockMove.h): the
// body end turns about the top mount, the rod end rides on the swingarm's mount, the spring is squeezed between.
struct FTorqueShockPart
{
	TWeakObjectPtr<UStaticMeshComponent> Part;
	FTransform Rest;          // its place on the bike at rest
	int32 Kind = 0;           // 0 the top end, 1 the bottom end, 2 the spring
	double A = 0.0, B = 0.0;  // the spring: where it starts and ends along the shock from the top mount (cm)
};

// [mirrors] A V2 mirror: its glass and its head, turned together on the head's ball joint so the rider's own eyes
// see the road behind in it (Fit/MirrorAim.h; AimMirrors).
struct FTorqueMirror
{
	TWeakObjectPtr<UStaticMeshComponent> Glass, Head;
	FTransform GlassRest, HeadRest;   // as drawn, on what each hangs from
	FVector At = FVector::ZeroVector, Normal = FVector::ForwardVector;   // the glass's middle and normal, in its own mesh (cm)
};

struct FHudLine
{
	FString Text;
	FColor Colour = FColor::White;
	float Size = 1.0f;   // times the large font at 1080p
	// [shed] Where the walker's HUD puts it (hud.gd): 0 the corner, 1 the look panel's title, 2 its
	// lines, 3 its prompts, 4 the message across the top.
	uint8 Role = 0;
};

// What the bike was doing at one moment, for the telemetry overlay (Torque Shed's telemetry_overlay.gd).
struct FTorqueTelemetry
{
	float Speed = 0.0f;      // m/s
	float Rpm = 0.0f;
	float Throttle = 0.0f, FrontBrake = 0.0f, RearBrake = 0.0f;   // 0 .. 1
	float Lean = 0.0f;       // degrees, + right
	int32 Gear = 0;
	// Torque Shed's telemetry_overlay.gd (beenster, Nov 12: tyre and engine temperatures and more):
	// per wheel [0 front, 1 rear].
	float Steer = 0.0f;                          // degrees, + right
	float SlipRatio[2] = {0.0f, 0.0f};           // kappa
	float SlipAngle[2] = {0.0f, 0.0f};           // degrees
	float GripUsed[2] = {0.0f, 0.0f};            // 1 = the limit
	float LoadN[2] = {0.0f, 0.0f};
	bool bContact[2] = {true, true};
	float SuspMm[2] = {0.0f, 0.0f}, TravelMm[2] = {0.0f, 0.0f};
	bool bBottomed[2] = {false, false};
	float TyreSurface[2] = {20.0f, 20.0f}, TyreCarcass[2] = {20.0f, 20.0f}, TyreC[2] = {20.0f, 20.0f};
	int8 TyreBand[2] = {0, 0};                   // -1 cold, 0 working, 1 overheated
	float DiscC[2] = {20.0f, 20.0f};
	float EngineC = 20.0f, OilC = 20.0f, AirC = 15.0f, RoadC = 15.0f;
	int8 EngineBand = 0;                         // -1 cold, 0 warm, 1 hot
	bool bLiquid = true, bFan = false;
	float PitchDeg = 0.0f, RakeDeg = 0.0f, TrailMm = 0.0f, TrailStandMm = 0.0f;
	float PowerMult = 1.0f;                      // what the heat leaves of the engine's power
};


// [tyre fx] A tyre scrubbing the road now (ATorqueBikePawn::TyreScrub).
struct FTorqueTyreScrub
{
	double SlideMs = 0.0;
	double RoadMs = 0.0;       // the bike's own speed over the road, m/s
	double HalfWidthCm = 7.0;  // half the tread laid on the road
	double RadiusCm = 30.0;    // the tyre's (its axle is RadiusCm up from At)
	double SpinMs = 0.0;       // the tread's speed round the wheel, m/s (+ rolling forward)
	bool bTarmac = true;
	FVector At = FVector::ZeroVector, Fwd = FVector::ForwardVector, Up = FVector::UpVector;
};

UCLASS()
class ATorqueBikePawn : public APawn
{
	GENERATED_BODY()

public:
	ATorqueBikePawn();
	virtual ~ATorqueBikePawn() override;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;

	const TArray<FHudLine>& GetHudLines() const { return HudLines; }
	// [dash] The dashboard as Torque Shed has it (TorqueDash.h): what the dash part shows, the trip
	// computer and the petrol, for the HUD's speedo (hud.gd _draw_speedo); and how far the petrol goes.
	const FTorqueDash& GetDash() const { return Dash; }
	double DashRangeKm() const { return Sim ? Dash.RangeKm(Sim->Build) : 0.0; }
	// [lights] The headlight, main beam, fog lights, indicators and stop lamp (TorqueLights.h), for the
	// HUD's tell-tales and the co-op snapshot.
	const FTorqueLights& GetLights() const { return Lights; }
	// The engine still being started (the starter cranking it over), for the speedo's "Starting...".
	bool IsStarting() const { return EngineCatchIn > 0.0; }
	bool EngineRunning() const;   // on, or catching (left idling when you get off)
	// The telemetry overlay's samples, oldest first (ATorqueHUD draws them as strips).
	const TArray<FTorqueTelemetry>& GetTelemetry() const { return Telemetry; }
	// [info] For the info panel's riders: how fast it's going (m/s, our sim or a co-op rider's
	// snapshots), and whether its rider is off.
	double SpeedMs() const;
	bool RiderCrashed() const;
	// [tyre fx] A tyre scrubbing the road now, for the burnout smoke and the darkies (Weather/TorqueTyreFx),
	// ours or a co-op rider's (from their snapshots). Wheel 0 the front, 1 the rear. False when it's off
	// the ground, the bike's down or parked. SlideMs: how fast the tread slides over the road, m/s (a
	// burnout: the whole rim speed; a locked wheel: the road speed; a slide past the tyre's grip: some
	// of it). At: the contact patch (world cm); Fwd: the way the bike points, level; Up: the ground's
	// way up there as the bike stands on it.
	bool TyreScrub(int32 WheelIndex, FTorqueTyreScrub& Out) const;
	// [exhaust flames, beenster build 160] A sports engine's pops and bangs on the overrun shoot flame out
	// of its pipe(s) (Weather/TorqueTyreFx draws them). TakeExhaustFlames: the flames due by world time
	// Now, timed to the pops heard (the sound's queued ahead), each true for a bang. ExhaustTips: each
	// silencer's open end (world cm) and the way the flame shoots out of it; false with none fitted.
	int32 TakeExhaustFlames(double Now, TArray<bool>& OutBangs);
	bool ExhaustTips(TArray<FVector>& OutAt, FVector& OutDir) const;
	// [info] The pointer is out (M) to click a place in the info panel: the mouse moves it, not the view.
	bool IsPointing() const { return bPointing; }
	void SetPointing(bool bOn) { bPointing = bOn; }
	// [garage] On foot in a forecourt garage (World/TorqueForecourtGarage.h) with the bike parked in it:
	// the spanner works on the bike there (hold Work: take off the part looked at, or fit the part in
	// your hands), and the wall computer sells parts straight into your hands. Its page is up (the HUD
	// draws it and the mouse works it), or was closed this moment (Esc shuts it, not into the pause menu).
	bool InGarage() const;
	bool GarageComputerUp() const { return bGarageComputer; }
	// [circuits] To the nearest race circuit's start (within 5 km), upright on the track a little before the line
	// facing the way it's raced, the lap timer cleared: false (and nowhere) with none. Name: the circuit's.
	bool ToCircuitStart(FString& Name);
	bool GarageComputerUpOrJustClosed() const;
	void DrawGarageComputer(AHUD* Hud, UCanvas* Canvas) const;
	// For TorqueShedTest: "where", "buy:<part>", "fit[:<slot>]", "off:<slot>", "stow", "computer".
	FString TestGarage(const FString& What);

	// Off the bike (Torque Shed's get off, F): stopped, the rider steps off to its left and walks about
	// in first person; the bike stands on its side stand (leaned over on it), else its centre stand
	// (the back wheel lifted), its engine left as it was, ticking over if it was running. F by the
	// bike gets back on. Parked: a bike seen standing with nobody on it (ours, or in co-op another
	// rider's), its stand down and the rider hidden.
	bool IsOnFoot() const { return bOnFoot; }
	// [drone] The PlayStation pad as it is now (the drone camera reads it while it's up: one reader).
	FSonyPadState PadState() const;
	void SetParkedLook(bool bParked);
	// [co-op] Riding a mate's bike on the road (beenster, build 141): a bike standing parked with its
	// rider off it, ours or as their snapshots say. Their parked bike nearest our feet (within reach),
	// if any. The host swaps the two bikes over (ATorquePlayerController::ServerTakeBike); then on
	// each rider's machine the bike now theirs is taken over where it stands, its engine as it was
	// (TakeOver: on foot where they stood, and the one who asked gets on), and the one let go of
	// stops being ridden here (LetOver).
	bool IsParkedUp() const { return !Sim->IsCrashed && (bOnFoot || bParkedLook) && !bPushing; }
	ATorqueBikePawn* MateBikeInReach() const;
	FVector FeetAt() const { return FootPos; }
	// [cafes] (beenster Nov 26: "I also want to be able to sit at tables outside them") On foot by a roadside cafe's
	// outside tables (World/WorldRideCafes.cpp), F sits on the nearest free chair or bench: the view drops to a sitter's
	// eye, facing the table; F or a step stands up where you stood. Seen by mates sat down (FTorqueBikeNetState::Sounds 4).
	bool IsSeated() const { return bSeated; }
	// Where someone's sat (seat's top, world cm): ours, or a mate's as their snapshots say.
	bool SatAt(FVector& Out) const { Out = bSeated ? FootPos : NetSatAt; return bSeated || bNetSat; }
	// [ferries] Carried by a ferry (World/TorqueFerry.h) as its deck moves From To (world): our feet, our bike parked
	// on its stand, or both. Getting back on is held until FerryHoldUntil (world seconds) while it's under way.
	void FerryCarry(const FTransform& From, const FTransform& To, bool bFeet, bool bBike);
	// [build 174 feedback] (beenster, co-op on the Arran ferry: "all of the characters seemed to run on the spot") A
	// mate's body walking about on a moving deck: where it last stood carried with the deck, so its walk is its pace
	// over the deck, not the boat's speed.
	void CarryNetWalker(const FTransform& From, const FTransform& To) { NetWalkerWas = To.TransformPosition(From.InverseTransformPosition(NetWalkerWas)); }
	bool IsNetWalking() const { return bNetWalkerShown; }
	FVector NetWalkerAt() const { return NetWalkerWas; }
	double FerryHoldUntil = -1.0;
	double FeetYaw() const { return FootYaw; }
	void TakeOver(const FVector& Feet, double Yaw, bool bRide);
	void LetOver();
	double TakeAskedAt = -100.0;   // when we last asked the host for a mate's bike (world seconds)
	// [gestures] The rider's nod (R3 or the Y key tapped) and wave (R3 or the U key held: the left hand off the bar):
	// what they're doing now, and a co-op rider's as their snapshots say (TorqueNetBike), so the
	// others see it. A nod starts on the bit's rising edge and runs its own course.
	bool IsNodding() const;
	bool IsWaving() const { return bWaving; }
	void SetNetGestures(bool bNod, bool bWave);
	// For TorqueShedTest: "off" or "on" as F does, "push" / "letgo" as holding F by it and F again,
	// "walk:<cm>" steps that far ahead (on foot, the bike alongside if it's being wheeled).
	FString TestFoot(const FString& What);
	// [washride] For TorqueShedTest: put the bike at (X, Y) world cm facing Yaw, stopped, on the ground there
	// (bPlace false: left where it is); says where it is and what its wheels stand on.
	FString TestPlaceAt(double X, double Y, double Yaw, bool bPlace = true);

	// Co-op: to start slot Slot (0 the front, then two abreast, a row every 7 m back).
	void PlaceForSlot(int32 Slot);
	// [yard] Ridden in the shed's yard (the concrete pad outside the roller door, Tools/shed_yard.py)
	// rather than on Buttertubs: the yard's route and walls, no finish, a crashed rider put back on
	// where he fell, and Backspace parks it and walks back in (Shed/TorqueYard.h).
	bool InYard() const { return bYard; }
	// The shed bay whose bike this is (-1 the Speed Twin model). The yard's spawner sets it before
	// BeginPlay (SpawnActorDeferred): on the host, a joined rider's bike isn't theirs to ask yet.
	int32 GetRideBay() const { return RideBay; }
	void SetYardBay(int32 Bay) { YardBay = Bay; }
	// [yard] Where it starts (Unreal cm, yaw degrees): where the bike stood in the shed when the rider
	// got on it there. Set by the host before BeginPlay and sent with the bike, so the rider's own
	// machine (which runs the bike) starts it there too, not at the door.
	void SetYardStart(const FVector& At, double Yaw) { bYardStart = true; YardStartAt = At; YardStartYaw = (float)Yaw; }
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UPROPERTY(Replicated) bool bYardStart = false;
	UPROPERTY(Replicated) FVector YardStartAt = FVector::ZeroVector;
	UPROPERTY(Replicated) float YardStartYaw = 0.0f;
	// Back to the start of the road, the clock reset (Home, or the pause menu).
	void RestartRide();

	// For TorqueShedTest: the bike's riding spec and what it's doing now (speed, distance from the
	// start, gear, revs, lean, steering, the wheels' spin and the suspension), one line each; and
	// the hands-off robot rider (-TorqueAutoRide's) switched on or off for this bike.
	FString TestRideLog() const;
	void TestAutoRide(bool bOn) { bTestAutoRide = bOn; }
	// [test] robot:mph:N: the speed the robot holds (default 36 mph, or -TorqueAutoMph=).
	static inline float TestRobotMph = 0.f;
	// The test's stop: brakes on while the robot steers (bOn), then the robot off, the brakes left on.
	void TestStop(bool bOn)
	{
		bTestStopping = bOn;
		bTestAutoRide = bOn;
		if (!bOn) { Throttle = 0.0; FrontBrake = 0.8; RearBrake = 0.4; }
	}
	double TestSpeedMph() const;
	// Hold a lever for a check of the rider's fingers on it: Side 0 the clutch, 1 the front brake;
	// Pull 0..1 with the fingers over it, below 0 to let it go back to the riding.
	void TestLever(int32 Side, double Pull) { TestLeverHold[FMath::Clamp(Side, 0, 1)] = Pull; }
	// The rider's right hand rolled to this throttle (0..1) for the pose only, the bike's own throttle untouched (below 0: none).
	void TestGripThrottle(double Roll) { TestGripThrottleHold = Roll; }
	// The stage 3 controls for TorqueShedTest, as the keys work them: What "gear" (Arg +1 up, -1 down, as
	// X / Z: the box goes manual), "ignition" (as I), "clutch" (Arg 1 held, 0 let go, as Left Alt) or "state"
	// (nothing). Says the gear, the engine, the clutch and the speed after it.
	FString TestControl(const FString& What, int32 Arg);
	// [lights] For TorqueShedTest: What "state" (just say), "dipped", "main", "fog", "off" (the headlight
	// switches as the keys leave them), "cycle" (the pad's Triangle tap), "left", "right", "hazard",
	// "cancel" (indicators off), "brake" / "nobrake" (the stop lamp held on), "night" / "day" (the clock
	// at 23:00, or the level's own light: the host's), then the lamps shown at once and described.
	FString TestLights(const FString& What);
	// [tft] tft[:state|left|right|up|down|overlay|map|zoomin|zoomout|arrange|cruise]: works the bike's screen as its
	// buttons do, then what it is and shows in one line.
	FString TestTft(const FString& What);
	UTorqueTftComponent* GetTft() const { return Tft; }
	// Measured manoeuvres for the physics checks (TorqueShedTest's brakestop and lean verbs). The robot
	// rides the road up to Mph and holds it on a straight, then: Kind 0 brakes as hard as a road test
	// does (front full, rear 0.6, no weight forward) to a stop; Kind 1 holds the steer input full at
	// that speed for 6 s on a level test pad (the road's edge, banks and ditches are no part of it) and
	// comes back to where the bend began. bFlat puts a brake stop on the pad too (else it's on the
	// road, its grade allowed for in the log). Riding realism is the road tests' 0.5 while measuring.
	// Kind 2 and 3 are knocks, on the test pad: Kind 2 rides at Mph into a drystone wall stood across
	// its path 12 m ahead (as collision.json's wall boxes), Kind 3 into a stand-in bike of the same
	// build stopped across it (seen as a debug outline only), the robot holding the line and the speed
	// until it hits. The log has the hit's speed and whether the rider came off.
	// Kind 4 is a launch on the test pad, as SimTest/realism_test's: rolling at Mph (10) it stops, stands
	// a second, then full throttle with the weight forward on the automatic box for 10 s; the log has
	// 0-60 mph (and 0-30, 0-100 km/h) and the quarter of the way's speed.
	// [tests off Buttertubs] Kind 5 is a climb on the real road: the steepest 300 m or more of the ride
	// (the Buttertubs' 1 in 4 on Hawes to Thwaite), started at its foot rolling at Mph (30), the robot
	// riding it at up to Mph and slowing for its bends; the log has the height, grade, time, the slowest
	// and the average speed, and CLIMB PASS (at the top, no fall, never under 3 mph, 12 mph or more on
	// average) or CLIMB FAIL.
	// TestMoveBusy until it's done, then TestMoveResult says what it measured.
	void TestStartMove(int32 Kind, double Mph, bool bFlat = false);
	bool TestMoveBusy() const { return TestMove >= 0; }
	const FString& TestMoveResult() const { return TestMoveText; }
	// And the camera: 0 chase, 1 first person, 2 chin, 4 drive-by, 3 the showroom orbit held at Yaw degrees round
	// from straight ahead (90: side on from the bike's right).
	// Dist and Fov: the orbit's distance (cm) and field of view (degrees), 0 for the showroom's own.
	// Rise: the orbit's height above what it looks at (cm; 0 for the showroom's own, below 0 looks up
	// from under); At: 0 the bike, 1 the rider's left hand, 2 the right hand.
	void TestCamera(int32 Mode, double Yaw, double Dist = 0.0, double Fov = 0.0, double Rise = 0.0, int32 At = 0)
	{
		OrbitRise = Rise;
		OrbitAt = FMath::Clamp(At, 0, 2);
		CameraMode = FMath::Clamp(Mode, 0, CameraModes - 1);
		OrbitYaw = Yaw;
		bOrbitHeld = true;
		OrbitDist = Dist > 0.0 ? Dist : 270.0;
		OrbitFov = Fov > 0.0 ? Fov : 40.0;
	}

	// Riding realism: 0 full sim .. 1 easy (as Torque Shed's slider). [ and ] change it in game.
	UPROPERTY(EditAnywhere, Category = "Ride", meta = (ClampMin = "0", ClampMax = "1"))
	float Assist = 0.6f;

	// The route written by Tools/export_buttertubs.py, relative to the project folder.
	UPROPERTY(EditAnywhere, Category = "Ride")
	FString RouteFile = TEXT("Data/Buttertubs/route.json");
	FString RouteName = TEXT("Buttertubs");   // on the ride's line of the HUD

	UPROPERTY(VisibleAnywhere, Category = "Bike") USceneComponent* Root;
	UPROPERTY(VisibleAnywhere, Category = "Bike") UStaticMeshComponent* Body;
	UPROPERTY(VisibleAnywhere, Category = "Bike") UStaticMeshComponent* Tank;
	UPROPERTY(VisibleAnywhere, Category = "Bike") UStaticMeshComponent* Rider;
	UPROPERTY(VisibleAnywhere, Category = "Bike") USceneComponent* FrontPivot;
	UPROPERTY(VisibleAnywhere, Category = "Bike") USceneComponent* RearPivot;
	UPROPERTY(VisibleAnywhere, Category = "Bike") UStaticMeshComponent* FrontWheel;
	UPROPERTY(VisibleAnywhere, Category = "Bike") UStaticMeshComponent* RearWheel;
	UPROPERTY(VisibleAnywhere, Category = "Bike") UCameraComponent* Camera;
	// The Speed Twin model's moving groups (see Tools/make_speedtwin.py).
	UPROPERTY(VisibleAnywhere, Category = "Bike") USceneComponent* SteerGroup;
	UPROPERTY(VisibleAnywhere, Category = "Bike") USceneComponent* FrontHub;
	UPROPERTY(VisibleAnywhere, Category = "Bike") USceneComponent* SwingGroup;

	// The model's parts, made at BeginPlay from Data/Bike/SpeedTwin/ue_assets.json.
	UPROPERTY(Transient) TArray<UStaticMeshComponent*> ModelParts;
	UPROPERTY(Transient) TArray<UStaticMeshComponent*> ExhaustParts;   // the silencers (else the exhaust), for the flames
	struct FFlameDue { double Due = 0.0; bool bBang = false; };
	TArray<FFlameDue> FlamesDue;
	int32 PopsSeen = 0, BangsSeen = 0;
	// The clutch (0) and front brake (1) levers, which the rider's fingers pull.
	UPROPERTY(Transient) UStaticMeshComponent* LeverParts[2];

	// The rider (Tools/make_rider.py): a skinned body in riding kit and a helmet, posed every frame:
	// hands on the grips, feet on the pegs (or down when stopped), weight and lean as you ride.
	UPROPERTY(Transient) UPoseableMeshComponent* RiderBody = nullptr;
	// The skinned rider and helmet hang off this: on the bike it sits on Root, and in a crash it's
	// let go so the rider is thrown clear and slides along the road on his back.
	UPROPERTY(VisibleAnywhere, Category = "Bike") USceneComponent* RiderRoot = nullptr;
	UPROPERTY(Transient) UMeshComponent* RiderHelmet = nullptr;
	// Until the level script has imported it, a rider made of simple shapes.
	UPROPERTY(Transient) TArray<UStaticMeshComponent*> RiderParts;
	// A dial and needles drawn over the clock: speed, and revs on a small dial below.
	UPROPERTY(Transient) TArray<UStaticMeshComponent*> ClockParts;
	UPROPERTY() UStaticMesh* ShapeCube = nullptr;
	UPROPERTY() UStaticMesh* ShapeCylinder = nullptr;
	UPROPERTY() UStaticMesh* ShapeSphere = nullptr;

	// Co-op (Coop/TorqueNetBike): sends this bike to the others, or draws someone else's from theirs.
	UPROPERTY(VisibleAnywhere, Category = "Net") UTorqueNetBikeComponent* NetBike = nullptr;

	// Sound: made by TorqueSound::RideSound and fed to Unreal as it plays.
	UPROPERTY(Transient) USoundWaveProcedural* SoundWave = nullptr;
	UPROPERTY(Transient) UAudioComponent* SoundAudio = nullptr;

private:
	friend class UTorqueNetBikeComponent;   // reads our bike to send it, or sets someone else's
	TUniquePtr<TorqueSim::BikeSim> Sim;
	// [Ride UK] the ride's cattle grids handed to the sim once its plan is there.
	bool bRideGridsSet = false;
	double NavWas = -1.0;   // [Ride UK] the sat nav's last place along the ride's road
	// What the bike bumps into besides the ground (Sim/BikeContacts.h): the ride's walls, buildings,
	// gates and props from Data/Buttertubs/collision.json (Tools/make_collision.py), and the other
	// riders' bikes, gathered each frame. HitsHeard: the sim's knock count already sounded.
	TUniquePtr<TorqueSim::ContactWorld> Contacts;
	int32 HitsHeard = 0;
	void LoadContacts();
	void GatherOtherBikes();
	// [furniture] The ride's own boxes, and the yard's solid kit added to them (TorqueFurniture.h):
	// rebuilt whenever the kit's moved (its ContactVersion changes).
	TArray<TorqueSim::ContactBox> BaseBoxes;
	int32 FurnitureSeen = 0;
	int32 GarageSeen = 0;   // [garage] ATorqueForecourtGarage::ContactVersion as last taken in
	int32 FerrySeen = 0;    // [ferries] ATorqueFerry::ContactVersion as last taken in
	int32 CrossingSeen = 0; // [level crossings] ATorqueLevelCrossing::ContactVersion as last taken in
	FVector2D ParkedFrom = FVector2D(1e18, 1e18);   // [car parks] where the parked cars round the rider were last gathered
	TUniquePtr<FSonyPad> Pad;          // a PlayStation pad read directly (Unreal reads Xbox pads itself)
	FRiderRig RiderRig;                // the skinned rider, when the level script has imported it
	// The rider as their MetaHuman (Profile page; Shed/TorqueAvatar.h), in the rider rig's place: it
	// reaches for the joints RiderRig was posed to on this bike (seat, grips, pegs), the helmet on its
	// head. The rig's own kit body is hidden then. -TorqueKitRider keeps the kit rider.
	FTorqueAvatar RiderAvatar;
	int32 RiderAvatarFor = -2;
	TArray<uint8> RiderAvatarLook;
	// [co-op, foot] Someone else off their bike: their MetaHuman standing and walking where their
	// snapshot says they are (NetBike), shown only while they're off it. Ours is first person.
	TUniquePtr<FTorqueAvatar> NetWalker;
	UPROPERTY(Transient) TObjectPtr<USceneComponent> NetWalkerRoot = nullptr;
	TWeakObjectPtr<const APlayerState> NetWalkerFor;   // [co-op] whose body NetWalker is (bikes can be swapped)
	FVector NetWalkerWas = FVector::ZeroVector;
	bool bNetWalkerShown = false, bNetWalkerTried = false;
	void ShowNetWalker(bool bOn, const FVector& Feet, double Yaw, float Dt, bool bSat = false);
	bool bNetSat = false;   // [cafes] their snapshot has them sat at a cafe table (Feet the seat's top)
	FVector NetSatAt = FVector::ZeroVector;
	void UpdateRiderAvatar();
	// [helmet plan] The rider's helmet paint (this machine's profile, or the co-op rider's), put on
	// again whenever it changes.
	void UpdateHelmetPaint();
	TArray<uint8> HelmetPaintLook;
	double RiderWave = 0.0, RiderWaveTime = 0.0;   // [build 155] the wave as last posed (for the MetaHuman)
	bool bHelmetPaintDone = false;
	void ShowRiderAvatar();
	uint32 PrevPadButtons = 0;
	bool bTrigSeen[4] = {false, false, false, false}, bTrigLive[4] = {false, false, false, false};
	double TrigRest[4] = {0, 0, 0, 0};
	double InputLogTimer = 0.0;
	int32 InputLogCount = 0;
	TUniquePtr<TorqueSound::RideSound> Sound;
	// Torque Shed's horn on this bike (TorqueAudio/TorqueSfx: its part's recordings or synthesis), held on
	// J or the d-pad's left; and the starter cranking it over before the engine catches.
	int32 HornId = 0;
	bool bHornDown = false;
	double EngineCatchIn = 0.0;
	int32 RideBay = INDEX_NONE;   // the shed bay whose bike this is (BuildCatalogueModel): its engine sound
	// [yard, co-op] SetYardBay's: the bay to draw, before anyone asks whose bike it is. Set by the host
	// before BeginPlay (the yard's spawner, and ATorqueGameMode on the road from the rider's player
	// state) and sent with the bike, so every machine draws each rider's own bike from the start.
	UPROPERTY(Replicated) int32 YardBay = INDEX_NONE;
	bool bYard = false;           // [yard] InYard
	FBox2D YardOpen = FBox2D(ForceInit);   // [yard] the open concrete (sim x, z) a fallen rider goes back on
	void BackOnWheels();          // after a crash or Triangle: back on the road (the yard: where he fell)
	TArray<float> SoundFloat;
	TArray<int16> SoundPcm;
	int32 LastGear = 1;
	bool bManual = false;            // gears changed by hand (the first press of a shift button)
	bool bAbs = true;                // the ABS switched on; off lets the rear lock
	bool bAbsHintShown = false;      // [build 168] said once a ride: ABS off for skids
	double AbsHintHeld = 0.0;
	bool bHasAbs[2] = {true, true};  // the bike has ABS at the front, the rear (a catalogue bike's ECU may not)
	double GearNoteFor = 0.0;
	// A word on the HUD for a moment: "Engine off", "Out of petrol!" (EngineNote, for EngineNoteFor s).
	FString EngineNote;
	double EngineNoteFor = 0.0;
	int32 StallsSeen = 0;   // [build 167] the sim's stall count last shown (Sim->Stalls)
	bool bEngineWas = true;   // the sim's engine running last frame (to hear it catch or stop)
	// Performance: P shows frame, game, render and GPU times; O (or -TorqueProfile) logs them each
	// second to Saved/Profiling/torque_perf_<time>.csv.
	bool bPerfShow = false, bPerfLog = false;
	double PerfClock = 0.0, PerfSum = 0.0, PerfWorst = 0.0, PerfRun = 0.0;
	int32 PerfFrames = 0;
	FString PerfText, PerfFile;
	void UpdatePerf(float Dt);
	TArray<FHudLine> HudLines;
	FTorqueDash Dash;   // [dash]
	FTorqueLights Lights;   // [lights]
	void StepLights(float Dt, bool bRemote);
	// [tft] The bike's TFT screen and phone sat nav (TorqueTft.h): its ride modes go on the sim from
	// the bike as built (ModeBase); cruise control holds CruiseMs.
	UPROPERTY(Transient) UTorqueTftComponent* Tft = nullptr;
	TorqueSim::BikeSpec ModeBase;
	bool bModeBase = false;
	int32 TftStickWas = 0;        // the right stick's last push with LB held (the map's zoom: one step a push)
	bool bTftPadNav = false;      // LB is working the screen (not the clutch) until it's let go
	bool bCruise = false;
	double CruiseMs = 0.0, CruiseHeld = 0.0;
	void StepTft(float Dt, bool bRemote);
	void ApplyRideMode();
	void TftPress(int32 Which);   // 0 left, 1 right, 2 up, 3 down
	void ToggleCruise();
	void LightsNote(const FString& Text, bool bOk);
	// [dash] The trip check: every 10 s of riding, a log line with the dash's trip next to speed x
	// time, the route's progress and how far the clock says (TripLog).
	double TripLogClock = 0.0, TripSpeedKm = 0.0, TripLogTime = 0.0;
	double BrakeLogHeld[2] = {0.0, 0.0};   // seconds each brake was on since the last trip line
	void TripLog(const TCHAR* Why);
	bool bShowHelp = true;
	bool bPointing = false;   // [info] the pointer out to pick a place in the info panel (M)
	bool bHudLines = false;   // the riding info lines top left (F2); a clean screen to start with (beenster, Nov 12)
	// Weather: 0 sunny, 1 overcast, 2 wet (-TorqueWeather=sunny|overcast|wet; V or D-pad right cycles).
	// ATorqueGameState owns it (the host's, in co-op) and lights the world; the bike takes the grip.
	int32 Weather = 0;
	double HostOnlyNoteFor = 0.0;      // "the host sets the weather", on a joined rider's HUD
	void ApplyWeather();
	// The heat's air, road and wetness from the weather and the time of day (BikeHeat ambient_c,
	// road_c); bSoak: the whole bike at the shed's temperature (a ride starting from the shed).
	void WeatherHeat(bool bSoak);
	double Accum = 0.0;
	FVector PrevPos, CurPos;          // Unreal cm, the sim body origin before and after the last step
	FQuat PrevRot, CurRot;

	// The route, sim metres.
	TArray<FVector> Line;             // (x, y, z) sim
	double RouteLengthM = 3000.0;     // route.json length_m
	double RouteFinishM = 3000.0;     // route.json finish_m: where a planned ride's last pin is (its length where it has none)
	int32 Near = 0;
	int32 StartIndex = 0;             // where the ride starts on Line (-TorqueStartKm)
	double RideTime = 0.0;
	bool bFinished = false;

	// Smoothed rider inputs from keys, pad and wheel.
	double Throttle = 0, FrontBrake = 0, RearBrake = 0, Lean = 0, Shift = 0;
	double CrashedFor = 0.0;
	// The respawn ghost's look (beenster, Nov 11: "only show the green mesh and then fade to solid"):
	// first the bike and rider drawn only as a green wireframe of their own polygons (M_RideGhostMatrix
	// in place of every material; Tools/ue_build_ghost.py), then for the last GHOST_FADE s their own
	// materials under a green fill (M_RideGhostFill, the overlay) clearing to solid. Never blinks.
	// Only meshes with no overlay get the fill, and only it is taken off again.
	UPROPERTY(Transient) UMaterialInstanceDynamic* GhostMid = nullptr;       // the wire
	UPROPERTY(Transient) UMaterialInstanceDynamic* GhostFillMid = nullptr;   // the fade's fill
	bool bGhostTried = false;    // looked for the materials (once)
	int32 GhostMode = 0;         // 0 solid, 1 wire only, 2 fading to solid
	// The meshes given the wire and their own materials (GhostSavedMats[GhostMatStart[i]..] for
	// GhostComps[i]), held here so nothing frees them meanwhile.
	UPROPERTY(Transient) TArray<UMeshComponent*> GhostComps;
	UPROPERTY(Transient) TArray<UMaterialInterface*> GhostSavedMats;
	TArray<int32> GhostMatStart;
	TArray<int32> GhostLodWas;   // each wired mesh's forced LOD before (the wire uses the coarsest)
	TArray<TWeakObjectPtr<USceneComponent>> GhostHairHidden;
	TArray<TWeakObjectPtr<UStaticMeshComponent>> GhostNaniteOff;   // drawn without Nanite for the ghost
	void UpdateGhostLook();
	void GhostRestore();

	// Camera.
	// 0 third person (chase), 1 first person (rider's eyes), 2 chin camera, 3 showroom orbit, 4 drive-by.
	// The Camera key cycles first person, third person, drive-by (beenster); 2 and 3 are the tests'
	// (-TorqueCamera=, TestCamera). Falling off switches to drive-by till you're back on (bCrashCam).
	int32 CameraMode = 0;
	static constexpr int32 CameraModes = 5;
	static constexpr int32 CamChase = 0, CamFirst = 1, CamDriveBy = 4;
	void NextCamera();
	bool bCrashCam = false;           // drive-by because you fell off: back to CrashCamFrom when you're on again
	int32 CrashCamFrom = 0;
	// Third person, set by the player (FTorqueProfile::ChaseDist/Height/Tilt, saved with the character).
	// Pad: R1 held with the right stick (up / down height, left / right distance) and the D-pad (tilt).
	bool AdjustChase(const APlayerController* PC, float Dt, double PadX, double PadY, bool bPadHeld, int32 PadTilt);
	double ChaseSaveIn = -1.0;        // seconds till the changed camera is saved (-1: nothing to save)
	double CamNoteFor = 0.0;          // the view's name on screen after a change
	FString CamNote;
	// Drive-by: a camera standing at the roadside ahead, turning to watch you go past, then moving on
	// down the road ahead of you (or, falling off, watching where you're sliding to).
	void PlaceDriveBy(bool bCrash);
	void UpdateDriveBy(float Dt);
	bool bDriveByPlaced = false;
	// First person on any bike (beenster): how far down the view looks and how wide, set so the
	// grips (and so the gloves on them) sit near the bottom of the picture whatever the bars' height.
	void FirstPersonAim(const FVector& EyeLocal, double& OutPitch, double& OutFovAdd) const;
	// [first person] The near clipping plane pushed out in first person (cm; 0 puts the game's own
	// back), so the collar, neck and chest just under the eyes are cut away and the arms, gloves on
	// the bars and legs stay (build 177, beenster: "I thought you would only delete the torso").
	void SetFirstPersonNear(double Cm);
	void RiderRayTraced(bool bOn);
	double FpNearSet = 0.0;      // the near plane this pawn set (cm), 0 when it's the game's own
	double FpNearDefault = -1.0; // the game's own near plane, kept while ours is in
	double FpPitch = -21.0, FpFovAdd = 0.0;
	bool bFpAimInit = false;
	FVector DriveByPos = FVector::ZeroVector, DriveByLook = FVector::ZeroVector;
	double DriveByFov = 40.0, DriveByBlocked = 0.0, DriveBySide = 1.0;
	double OrbitYaw = 40.0;           // showroom: degrees round from straight ahead, to the right
	double OrbitDist = 270.0, OrbitFov = 40.0, OrbitRise = 0.0;
	int32 OrbitAt = 0;   // TestCamera's: 0 the bike, 1 the left hand, 2 the right   // the showroom's distance (cm) and field of view
	bool bOrbitHeld = false;          // -TorqueOrbitYaw: hold the angle instead of turning
	bool bRiderShown = true;
	FVector CamPos = FVector::ZeroVector;
	FVector CamLookAt = FVector::ZeroVector;
	bool bCamInit = false;
	FVector HeadLocal = FVector(-9.0, 0.0, 128.0);   // the helmet's centre, pawn local cm (UpdateRider)
	bool bHeadShown = true;
	double LookYaw = 0.0, LookPitch = 0.0;   // where the camera looks, degrees: the stick's and the mouse's
	double StickYaw = 0.0, StickPitch = 0.0, MouseYaw = 0.0, MousePitch = 0.0, MouseStill = 0.0;
	// Settings > Gameplay > Telemetry overlay: the last few seconds, ten times a second.
	TArray<FTorqueTelemetry> Telemetry;
	double TelemetryClock = 0.0;

	// Model geometry (Unreal local cm), read from speedtwin.json.
	bool bHaveModel = false;
	FVector SteerPoint = FVector::ZeroVector, SteerDir = FVector::UpVector, SwingPivot = FVector::ZeroVector;
	FVector RearRest = FVector::ZeroVector;
	// A catalogue bike (any of Torque Shed's styles, BuildCatalogueModel): its parts on the same
	// groups as the Speed Twin model's (wheels spinning, bars and fork steering, the fork lowers and
	// the swingarm on the suspension), its geometry above from the layout, and its own riding spec.
	bool bCatalogueModel = false;
	// [foot] Off the bike: where you stand (world cm, at your feet) and look; where the bike's parked
	// (sim frame: the ground under it, its heading, which stand, how far it leans or is lifted); the
	// catalogue bike's stands (their parts, and each stand surface's place as drawn, folded).
	bool bOnFoot = false, bParkedLook = false;
	// [cafes] Sat at a cafe table: FootPos is the seat's top then, SitFrom where we stood to sit (stood back up there).
	bool bSeated = false;
	FVector SitFrom = FVector::ZeroVector;
	FString SitCafe;
	double SeatLookAt = -10.0;   // OnFootFor when the free seat in reach was last looked for (the hint)
	bool bSeatInReach = false;
	bool FreeSeatNear(FVector& Seat, double& Yaw, FString& Cafe) const;
	void SitDown(const FVector& Seat, double Yaw, const FString& Cafe);
	void StandUp();
	FVector FootPos = FVector::ZeroVector;
	double FootYaw = 0.0, FootPitch = 0.0, OnFootFor = 0.0, FootNoteFor = 0.0;
	bool bMouseTaken = false;   // ReadInput has put the game in charge of the mouse (FInputModeGameOnly)
	double FootBlockLogAt = -10.0;   // OnFootFor when a stopped step was last logged
	double FootMouseLogAt = -10.0;   // OnFootFor when the mouse's look was last logged
	FString FootNote;
	TorqueSim::V3 ParkGround;
	double ParkHeading = 0.0, ParkLean = 0.0, ParkLift = 0.0;
	// [build 149] Nose up (+) or down along the slope it's parked on (radians), so both tyres sit on
	// the road on a hill; and finding it from the ground traced under each tyre.
	double ParkPitch = 0.0;
	void PitchToGround();
	int32 ParkStand = 0;   // 0 none, 1 side stand, 2 centre stand
	// [bikes v2] The side stand as fitted to a V2 bike (TorqueShedCatalogue::V2Stand), in place of the catalogue's.
	bool bV2Stand = false;
	FVector V2StandPivot = FVector::ZeroVector, V2StandFolded = FVector::ZeroVector, V2StandDown = FVector::ZeroVector;
	FString SideStandPart, CentreStandPart;
	TArray<TPair<TWeakObjectPtr<UStaticMeshComponent>, FTransform>> StandRest;
	void ChooseStand();
	bool GetOff();
	bool GetOn();
	void HoldParked();
	void StepFoot(APlayerController* PC, double Dt, double MoveX, double MoveY, double PadLookX = 0.0, double PadLookY = 0.0, bool bPadRun = false);
	void PoseStands(int32 Stand);
	// Wheeling it on foot (hold F by it): it follows alongside, upright, the stand up; F lets go.
	bool bPushing = false, bUseArmed = false;
	double UseHeld = 0.0;
	// Riding, Triangle / Y (beenster's pad layout): stopped, a tap gets off; moving, held a moment is
	// back on the road; crashed, a tap is back on the road at once.
	bool bPadUseRideArmed = false;
	double PadUseRideHeld = 0.0;
	// [gestures] When the nod began and the wave last started or stopped (world seconds), and R3's hold.
	static constexpr double NodTime = 0.7, WaveEase = 0.3, WaveHoldPad = 0.3;
	double NodAt = -100.0, WaveAt = -100.0, PadR3Held = 0.0;
	bool bWaving = false, bNetNodWas = false;
	void StartNod();
	void SetWaving(bool bWave);
	double GestureNow() const;
	// The View / Create button: tapped, the next camera; held with the right stick or D-pad up and
	// down, the third-person camera's distance, height and tilt (whether it did, so the let-go isn't a tap).
	bool bPadViewWas = false, bPadViewUsed = false;
	void TakeHoldOfBike();
	void LetGoBike();
	void FollowPusher();
	FString CatalogueSpec;             // the spec, as logged
	int32 GroupParts[6] = {0, 0, 0, 0, 0, 0};   // its meshes on the bike, steering, fork lowers, front wheel, swingarm, rear wheel
	bool bTestAutoRide = false;
	bool bTestStopping = false;   // TestStop: the robot brakes instead of holding its speed
	double TestGripThrottleHold = -1.0;   // TestGripThrottle's roll (below 0: none)
	double TestLeverHold[2] = {-1.0, -1.0};   // TestLever's hold, per side (below 0: none)
	bool bTestClutch = false;   // TestControl's clutch, held
	double StallTestT = -1.0;   // [168 robot] stall:test running (s in), or -1
	int32 StallTestStalls = 0;  // the sim's stall count as it began
	// The pad's starter (LB + RB held): how long both have been held, and whether it has fired this hold.
	double PadStartHeld = 0.0;
	bool bPadStartDone = false;
	void PressIgnition();   // the key (I): off, or the starter
	// TestStartMove's manoeuvre: which (-1 none), its phase (0 getting up to speed, 1 measuring), the
	// speed it's held at (m/s), and what it has measured so far.
	int32 TestMove = -1, TestPhase = 0, TestFromNear = 0;
	double TestMps = 0.0, TestClock = 0.0, TestSteady = 0.0, TestDist = 0.0, TestV0 = 0.0, TestSide = 1.0;
	double TestNose = 0.0, TestLeanSum = 0.0, TestGSum = 0.0, TestLeanPeak = 0.0, TestGPeak = 0.0, TestSlide = 0.0, TestLateLean = 0.0;
	int32 TestSamples = 0, TestLateSamples = 0;
	bool bTestRobotWas = false, bTestTarmac = false, bTestManualWas = false;
	double TestT30 = -1.0, TestT60 = -1.0, TestT100k = -1.0, TestStill = 0.0;
	// The test pad: while set, the wheels see a level tarmac plane at TestPadY (sim metres) and nothing
	// else, so a manoeuvre measures the bike as SimTest/realism_test's flat ground does.
	bool bTestFlat = false, bTestWantFlat = false;
	double TestPadY = 0.0, TestY0 = 0.0, TestAssistWas = 0.6;
	bool bClimbSettled = false;   // [r159] the climb's first half second on its wheels is done (measured from there)
	bool bClimbPlaced = false;    // [r161] found road under both wheels at the foot and put on it
	TorqueSim::V3 ClimbHoldAt = TorqueSim::V3(0.0, -1e9, 0.0);   // where it's held till then
	double ClimbSettleFrom = 0.0;
	FString TestMoveText;
	void TestMoveStep();
	void HoldTestSpeed(double V);   // the robot's throttle and back brake holding TestMps
	// [tests off Buttertubs] The climb (Kind 5): where it ends on Line, the height to gain, its grade and
	// its steepest 20 m, and the slowest it went.
	int32 TestClimbEnd = 0;
	double TestClimbRise = 0.0, TestClimbGrade = 0.0, TestClimbSteepest = 0.0, TestSlowest = 0.0;
	// [tests off Buttertubs] -TorqueSmoke: a hands-off ride's verdict (Hawes to Thwaite on Ride UK): the
	// falls, the knocks, the frames (after the first 20 s) and the time, as one "Torque smoke:" line at
	// the end of the ride, or FAIL when it hasn't got there in -TorqueSmokeMinutes= (25).
	void SmokeWatch(float Dt);
	void SmokeReport(bool bReachedEnd);
	int32 SmokeFalls = 0, SmokeKnockFalls = 0, SmokeHits = 0, SmokeHitsWas = -1, SmokeFrames = 0, SmokeSlow = 0;
	double SmokeClock = 0.0, SmokeFrameSum = 0.0, SmokeWorst = 0.0;
	bool bSmokeDown = false, bSmokeDone = false;
	double TestFirstHit = 0.0, TestPreHit = 0.0;   // the first knock's speed into it, and the speed the step before
	bool TestFirstBike = false;
	// Kind 2 and 3's wall or stopped bike (only these, on the pad), the hits before it, and where it is.
	TorqueSim::ContactWorld TestContacts;
	TUniquePtr<TorqueSim::BikeSim> TestParked;
	int32 TestHitsWas = 0;
	double TestFace = 0.0, TestAfterHit = -1.0;
	FVector2D TestAt = FVector2D::ZeroVector, TestFwd = FVector2D::ZeroVector;
	// Where its rider sits (pawn local cm): the seat's surface under the hips, the pegs (0 left, 1
	// right) and the grips' centres, from the layout (as Torque Shed sits its rider: BikeRig's hip
	// and peg) and the grips as drawn, with geometry mode's offsets. FitRiderToBike turns them into
	// the rig's pose input, once the rig is built: SeatFit, PegFit and GripFit against the Speed
	// Twin the rig was made on, and the back leant so the hands reach the bars.
	bool bRiderOnLayout = false, bRiderFitted = false;
	FVector RiderSeat = FVector::ZeroVector, RiderPeg[2] = {FVector::ZeroVector, FVector::ZeroVector};
	double RiderTankRearX = 1.0e9;   // the drawn tank's back edge along x (pawn cm), for the MetaHuman's seat
	// [rider pose] Where the knees go (BikeRig's knee, 0 left, 1 right), the tank's half-width along
	// x (FBikeFrame::TankHalfW), and how far the feet are down off the pegs (the last pose's).
	FVector RiderKnee[2] = {FVector::ZeroVector, FVector::ZeroVector};
	TArray<FVector2D> RiderTankHalfW;
	double RiderFeetDown = 0.0;
	double RiderFeetGoal = 0.0;   // [build 167] the feet going down once stopped (UpdateRider), 0..1
	// [rider pose] Stopped on a bike too tall to reach the road from (beenster, MX): the bike leant over
	// onto the left foot about its tyres' contact line, deg (left side down), the right foot on its peg.
	double StopLeanDeg = 0.0;
	double RiderKeepOnPeg[2] = {0.0, 0.0};
	double RiderToes[2] = {0.0, 0.0};   // [rider pose] how far each heel is up off the road at a stop (on the toes), cm
	double RiderStyleBackDeg = -100.0;   // [rider pose] the style's back lean (FBikeFrame::BackDeg)
	FVector RiderGrip[2] = {FVector::ZeroVector, FVector::ZeroVector};
	FVector RiderChest = FVector::ZeroVector;   // the top of the back's place against the Speed Twin's
	double RiderBackDeg = 0.0;                  // and the back's lean for it, forward of upright
	double RiderStyleDeg = 0.0;                 // the style's own lean, before the reach moved it
	bool bRiderLaidBack = false;                // cruiser or chopper seating (feet forward)
	FString RiderStyle;                         // Torque Shed's riding style (situp, scratcher...)
	double RiderReach[2] = {0.0, 0.0}, RiderArm = 0.0;        // shoulder to wrist, and the arm's length
	double RiderLegReach[2] = {0.0, 0.0}, RiderLeg = 0.0;     // hip to ankle, and the leg's length
	FTransform RiderSeatFit = FTransform::Identity, RiderPegFit[2], RiderGripFit[2];
	FVector PoseHip = FVector::ZeroVector, PoseWrist[2] = {FVector::ZeroVector, FVector::ZeroVector}, PoseAnkle[2] = {FVector::ZeroVector, FVector::ZeroVector};
	void FitRiderToBike();
	FTransform PartFix;                // the importer's turn of the model's frame
	FVector LeverPivot[2] = {FVector::ZeroVector, FVector::ZeroVector}, LeverAxis[2] = {FVector::UpVector, FVector::UpVector};
	FTransform LeverBase[2];           // each lever's rest placement (the importer's fix, then where its socket put it)
	FTransform GripDelta[2] = {FTransform::Identity, FTransform::Identity};   // fitted grips vs stock, for the rider's hands
	// Geometry mode's fit on the model: the wheels' parts (put back each frame), and the offsets of the
	// levers' and grips' slots (in the steering frame) for the levers as they're pulled and the hands.
	TArray<FTorqueRideFit> RideFit;
	// [shocks] The rear shock's pieces and mounts (the bike's frame, cm), and the swing they were last set for.
	TArray<FTorqueShockPart> ShockParts;
	FVector ShockTop = FVector::ZeroVector, ShockBottom = FVector::ZeroVector;
	double ShockSwing = 1.0e9;
	// [mirrors] The mirrors found on the bike, whether they still want aiming, the eye they were aimed for (pawn
	// local cm) and when to aim them once more (the rider's pose settles over the first moments of a ride).
	TArray<FTorqueMirror> Mirrors;
	bool bMirrorsFound = false, bMirrorsAimed = false;
	FVector MirrorEye = FVector::ZeroVector;
	FVector2D MirrorSetFor = FVector2D::ZeroVector;   // the first person eye setting they were aimed for
	double MirrorAgainAt = -1.0;
	void AimMirrors();
	FTransform LeverFit[2] = {FTransform::Identity, FTransform::Identity};
	FTransform GripFitMove[2] = {FTransform::Identity, FTransform::Identity};
	UStaticMeshComponent* GripParts[2] = {nullptr, nullptr};   // (in ModelParts)
	FTransform SeatFitMove = FTransform::Identity;             // the saddle's offset: the rider's hips
	FTransform PegFitMove = FTransform::Identity;              // the rearsets': the rider's feet
	void ApplyRideFit(const TArray<FName>& PartSlots, const TArray<FName>& PartGroups, const TArray<FTransform>& PartRest);
	double LeverPullRad[2] = {0.0, 0.0};
	double SinceShift = 10.0;          // seconds since the last gear change (the clutch's pull)
	double BrakeFingers = 0.0;         // two fingers over the front brake lever
	// [rider pose] A catalogue bike's drawn clutch and brake levers (they swing to the bar as pulled), as
	// first seen on their groups.
	TWeakObjectPtr<UStaticMeshComponent> CatLever[2];
	FTransform CatLeverRest[2];
	bool bCatLeverRest[2] = {false, false};
	double CatLeverSign[2] = {1.0, 1.0};   // which way about the upright pin takes the blade back
	FVector CatLeverPin[2] = {FVector::ZeroVector, FVector::ZeroVector};   // each lever's pin as drawn (the holder's space, cm)
	FVector CatLeverAxis[2] = {FVector::UpVector, FVector::UpVector};      // and up it
	double PullAwayLogT = -1.0, PullAwayLogNext = 0.0;   // [rider pose] the clutch hand logged for 3 s after pulling away from a stop
	double ClutchFingers = 0.0;        // [rider pose] two fingers over the clutch lever (it's in, being let out, a shift, stopped)
	// What the rider's body follows, smoothed: the bike's lean (degrees, + right) and its speeding up
	// (m/s/s, - braking).
	double BodyLean = 0.0, LongAcc = 0.0, LastSpeed = 0.0;

	// Thrown off in a crash (world cm): the pelvis's path, falling and sliding, and the turn from the
	// riding pose at the moment of the crash to lying on his back.
	bool bThrown = false;
	double ThrownFor = 0.0;
	FVector ThrowPelvis = FVector::ZeroVector, ThrowVel = FVector::ZeroVector;
	FQuat ThrowRot0 = FQuat::Identity, ThrowLie = FQuat::Identity;
	void ThrowRider(float Dt);
	// [ragdoll] The bike's velocity the frame before (world cm/s): thrown off, the rider keeps going
	// as he was when the bike stops dead against a wall. And the MetaHuman falling limp (FTorqueAvatar
	// StartRagdoll) instead of the slide above, when there's one.
	FVector RideVelWas = FVector::ZeroVector;
	bool bRagdollThrow = false;
	void StepRiderRagdoll(float Dt);

	void BuildRider(UMaterialInterface* const* Mats);
	bool BuildRiderRig();
	void UpdateRider();
	void UpdateClock();
	void ShowHead(bool bShow);
	void StartSound();
	void UpdateSound(float Dt);
	// [Ride UK stage 7] The road through the pad: a cattle grid's bars, the knock of an iron cover or a
	// bridge's joint, grit and grass, a tyre sliding. A PlayStation pad over HID (FSonyPad), an Xbox
	// pad through the engine's force feedback.
	void UpdateRumble(float Dt);
	float RumbleKnock = 0.0f;
	int32 RumbleSurfWas[2] = {0, 0};
	uint64 RumbleHandle[2] = {0, 0};
	void LoadRoute();
	void BuildModel();
	bool BuildCatalogueModel();   // true if the bike is all catalogue parts and was drawn so
	// [garage] The model taken down and drawn again from the shed's bay (a part fitted or taken off in a
	// garage), the bike where it stands; only while it's parked. Stale: the shed's parts for RideBay changed.
	void RebuildBikeModel();
	bool bModelStale = false;
	FString BuiltParts;   // the bay's parts as last drawn (LayoutParts, as one line)
	FString PartsKey() const;
	void BindGarage();
	void OnShedChanged(int32 Bay);
	void OnShedTell(int32 Peer, const FString& Text, bool bOk);
	bool bGarageBound = false;
	// [garage] On foot in a garage: what's looked at (a slot of our bike, the computer), the spanner's
	// hold, the computer's page, and what the shed last said back.
	bool TickGarage(APlayerController* PC, float Dt, uint32 SonyDown, uint32 SonyPressed);
	void GarageAim();
	bool GarageRequest(uint8 Kind, FName Slot, FName Part, const FString& Doing);
	void GarageComputerDo(const FTorqueComputerAction& A);
	void OpenGarageComputer(APlayerController* PC);
	void CloseGarageComputer(APlayerController* PC);
	void GarageHudLines();
	TWeakObjectPtr<ATorqueForecourtGarage> GarageHere;
	FName GarageSlot;            // the slot of our bike looked at (none: not looking at it)
	bool bGarageLookComputer = false;
	bool bGarageComputer = false;
	double GarageComputerShut = -100.0;   // world seconds it was last closed
	FTorquePartsComputer* GarageComputer = nullptr;   // (made the first time; deleted with the pawn)
	double GarageHeld = 0.0;     // Work held on the bike (s)
	bool bGarageWorkArmed = false;
	FString GarageSaid;          // the shed's answer to our last garage job
	bool bGarageSaidOk = true;
	double GarageSaidFor = 0.0, GarageAskedAt = -100.0;
	int32 GarageTells = 0;
	// [garage] The spanner in your hand while you're in a garage (beenster, build 155: "spanner in hand for
	// the new garages"): the shed's wrench (TorqueToolModels), held as the shed walker holds it, turning
	// as you work; put away while you carry a part or use the computer.
	UPROPERTY(Transient) USceneComponent* GarageToolHolder = nullptr;
	UPROPERTY(Transient) TArray<UStaticMeshComponent*> GarageToolParts;
	double GarageToolClock = 0.0, GarageWorkBlend = 0.0;
	void UpdateGarageTool(float Dt);       // the shed's answers heard (one came back at once: the host)
	// SideM: metres to the right of the line (co-op start slots).
	void Respawn(int32 LineIndex, double SideM = 0.0);
	void PlaceOnGround(TorqueSim::V3 Pos, double Heading);   // Respawn's second half: upright there, on the ground
	void Remount();                   // the thrown-off rider back on the bike
	void ReadInput(float Dt);
	void StepSim();
	void UpdateVisuals(double Alpha);
	void UpdateCamera(float Dt);
	void ShowRider(bool bShow);
	void UpdateProgress();
	void DrawHud();
};
