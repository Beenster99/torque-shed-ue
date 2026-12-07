// [AI traffic] Cars, vans, lorries, buses, tractors and other bikers on Ride UK's roads, as plain C++ (no Unreal), so
// SimTest can drive it along the test rides. Plan (beenster approved Nov 30 2026):
// https://claude.ai/code/artifact/bc25348b-c815-43c7-93a5-f8fb4235845d
//
// A port of the Godot game's TrafficStream (scripts/traffic_stream.gd) onto the UE port's roads. Nothing is simulated:
// each vehicle is a place along a Rail (a road as one line of points, metres along it = S) going one way along it (Dir),
// a speed, and a Shift off its own lane's centre (0 in its lane; + towards the crown: an overtaking biker). It keeps to
// its lane on the side of the road the country drives on, at a pace of its own (a share of the road's limit: most a
// little under, some over, the driver speed setting moving the whole spread), slows for the bends ahead and up hills
// when heavy, and hangs back a gap behind whatever is ahead in its lane: another vehicle, or a rider. It never swerves.
//
// Coordinates are the ride's frame (RidePlan's): metres, x east, y up, z south.
//
// Who does what:
//   - TrafficCore (this): rails, vehicles, the driving, spawning out of sight round the riders, the amount and speed
//     settings, the governor's cap, co-op snapshots (Pack / Unpack: the host runs it, clients follow).
//   - TrafficRoads.cpp: rails made from a RidePlan's roads (the road a rider is on, carried on through its junctions).
//   - ATorqueTraffic (TorqueTraffic.h): the Unreal side: drawing, lights, crash capsules, settings, the frame governor.
//   - Bikers (stage 6, its own thread): a Brain for kind Biker (SetBrain), drawn by its own actor from Views().
//   - Vehicle models and sounds (stage 5, its own thread): Data/RideUK/Traffic/traffic.json, keyed by ModelKey().
#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace TorqueTraffic
{
constexpr double NaN = std::numeric_limits<double>::quiet_NaN();

// ------------------------------------------------------------------------------------------------- kinds

enum class EKind : uint8_t
{
	Hatchback, Saloon, Estate, Suv,          // cars: the Fab cars (the parked cars' models)
	VanSmall, VanPanel, VanLuton,            // stage 5's own models (until they come: a Fab van)
	LorryRigid, Artic, Coach, BusSingle, BusDouble, Tractor,
	Supercar,                                // now and then one on the open road, well over the limit
	Biker,                                   // stage 6: driven by its Brain when one is set
	Count
};
const char* KindName(EKind K);           // "hatchback" ... as traffic.json and the logs name them
bool KindFromName(const std::string& Name, EKind& Out);

// How a kind drives (traffic_vehicle.gd TRAITS) and its size (vehicle_model.gd SPECS), in metres and m/s^2.
struct KindSpec
{
	double Pace = 1.0;     // its share of the limit before the driver's own (lorries and coaches slower)
	double Grip = 3.2;     // the sideways pull it will take round a bend (m/s^2)
	double Brake = 3.2;    // how hard it brakes (m/s^2)
	double Accel = 2.2;    // how hard it pulls away (m/s^2)
	double Power = 60.0;   // W/kg: how well it climbs
	double Length = 4.3, HalfWidth = 0.9, Height = 1.5;
	int Town = 0, Open = 0;   // how often it turns up in town and on the open road (weights)
	bool Heavy = false;    // a lorry, coach, bus or tractor: no single-track lanes, holds back down steep hills
};
const KindSpec& SpecOf(EKind K);

// ------------------------------------------------------------------------------------------------- rails

// One point of a rail: the road's middle there, as the road is drawn.
struct RailPoint
{
	double X = 0.0, Y = 0.0, Z = 0.0;   // the road's middle on its surface
	double S = 0.0;                     // metres along the rail
	double Half = 2.5;                  // half the carriageway's width
	double Limit = 26.8;                // the posted limit there, m/s (60 mph)
	double Busy = 0.0;                  // 0 the open road .. 1 a town street
	signed char OneWay = 0;             // 0 both ways; +1 only the way S grows; -1 only against it
	bool Junction = false;              // within a junction's mouth (no overtaking, no spawning)
};

// [stage 4] A place on a rail where a vehicle going Dir may have to stop (TrafficRoads finds them): a give-way line onto
// a greater road, a traffic light (the world's own cycle, so a car stops on the red the rider sees), a roundabout's
// entry (giving way to the ring), or the middle of a junction where it turns right off the through road across the
// oncoming lane. Vehicles on the through road never stop.
enum class EStop : uint8_t { GiveWay, Lights, Ring, TurnAcross, Signal, Crossing, Bus };   // (Bus: [stage 7] a bus stop, only buses call   // (Signal: no stop, it only indicates: a left turn off the
                                                                                     // through road; Crossing: a level crossing, Junction its key;
                                                                                     // Bus: on the kerb side of the way it is for)
struct RailStop
{
	double S = 0.0;            // the stop line along the rail (the vehicle's front stops at it)
	int Dir = 1;               // for vehicles going this way along the rail
	EStop Kind = EStop::GiveWay;
	double X = 0.0, Z = 0.0;   // where it waits to be clear: the junction's middle (a roundabout: where it joins the ring)
	double Clear = 8.0;        // another vehicle (or a rider) within this of (X, Z), or coming to it soon, holds it back
	double Start = 0.0;        // a light: the second its cycle starts at (SignalCycle: red the first 55%, green to 95%)
	uint32_t Junction = 0;     // which junction (the same number on every rail through it: a vehicle waiting at one of
	                           // its lines doesn't hold up the others)
	int Turn = 0;              // where the rail goes on from it: -1 turns left, +1 right, 0 straight on (its indicator)
};
constexpr double SmoothM = 3.0;        // [178] a rail's line as driven: the laid line smoothed over this (twice) either side
constexpr double SignalCycle = 60.0;   // (TorqueWorld::RidePlan::SignalCycle)

// A road as one line: the road a rider is on, carried on through its junctions (TrafficRoads.cpp). S may start below 0
// (a rail extended backwards keeps its points' S). Sampling is between points.
class Rail
{
public:
	int Id = 0;
	std::string Key;                // what it was made from (the same on every co-op machine: TrafficRoads' key)
	bool KeepLeft = true;           // Britain: traffic keeps left
	bool Feeder = false;            // [stage 4] a side road's off a rider's road (FeedersFor): traffic comes out of it
	bool Pair = false;              // [stage 7] (a feeder) the other half of the dual carriageway a rider is on
	std::vector<RailPoint> Pts;
	std::vector<RailStop> Stops;   // [stage 4] by S

	struct Sample
	{
		double X = 0.0, Y = 0.0, Z = 0.0;   // the middle
		double Fx = 1.0, Fz = 0.0;          // unit heading the way S grows
		double Half = 2.5, Limit = 26.8, Busy = 0.0, Grade = 0.0;
		signed char OneWay = 0;
		bool Junction = false;
	};
	double SMin() const { return Pts.empty() ? 0.0 : Pts.front().S; }
	double SMax() const { return Pts.empty() ? 0.0 : Pts.back().S; }
	bool Valid() const { return Pts.size() >= 2; }
	Sample At(double S, bool Laid = false) const;   // (Laid: the points' own straight pieces, unsmoothed: quicker, for widths and flags)
	void Averaged(double S, double W, double& X, double& Z) const;   // [178] the laid line's average place over S +- W
	// The bend at S: 1/m, + bending right the way S grows (seen from above, x east, z south).
	double Curvature(double S) const;
	// The point of the rail nearest (X, Z) within Reach: its S, and how far to the left of the middle (the way S grows)
	// the point is (- the right). False if none so near. With a Hint: only within Window m of S = Hint (a rider's last
	// place, so a road that comes back on itself, or crosses itself on a bridge, doesn't send it to the other part).
	bool Project(double X, double Z, double Reach, double& OutS, double& OutLeft, double Hint = NaN, double Window = 250.0) const;
	// Recomputes S along the points from a start (after points are added).
	void Measure(double FirstS);
	// (an index of the points by S for At: built by Measure)
	size_t Below(double S) const;
};

// ------------------------------------------------------------------------------------------------- vehicles

struct Vehicle
{
	uint32_t Id = 0;          // its id, also the seed its looks come from (colour, model pick)
	EKind Kind = EKind::Hatchback;
	int Rail = 0;             // which rail (Rail::Id)
	double S = 0.0;           // metres along the rail
	int Dir = 1;              // +1 the way S grows, -1 against it
	double V = 0.0;           // m/s along the rail
	double Shift = 0.0;       // m off its lane's centre, + towards the crown (an overtaking biker)
	double Pace = 1.0;        // its driver's share of the limit
	int Ind = 0;              // indicator: -1 left, 0 off, +1 right
	bool Hazards = false;     // hazard lights (after a bump)
	bool Braking = false;     // brake lights (slowing, or stood)
	bool Kerb = false;        // pulled in to the kerb (a bus at its stop)
	bool Out = false;         // out of its lane overtaking: those behind it in its lane don't follow it
	bool Scripted = false;    // taken over (Take): not driven or removed by the stream
	uint8_t Aux = 0;          // a small number passed through co-op as it is (a biker's gesture, a beacon)
	uint32_t Group = 0;       // bikers riding together share one (the first's id), 0 alone
	// (the stream's own)
	double Bend = 1e9, BendT = 0.0, Climb = 1e9, Stopped = 0.0, LastV = 0.0, Accel = 0.0, Target = NaN;
	double ShiftWant = 0.0, EndT = 0.0, ToEnd = 1e9;
	bool Overtaking = false;
	// [stage 4] the junction it is giving way at (0 none), how long it has stood at the line, the stop it was let through
	uint32_t Pending = 0;
	double WaitT = 0.0, ClearedS = NaN, IndUntil = NaN;
	bool Pulled = false;   // [stage 7] pulled over (single track) to let one by
	uint32_t YieldTo = 0;  // [stage 7] the one it is letting by (kept till it is past, so the two never swap)
	double Dwell = NaN;    // [stage 7] a bus stood at a stop: seconds still to stand
	double HeldT = 0.0;    // [178] how long it has stood behind a rider stood in its lane (then it goes round them)
};

// Where a vehicle is drawn: its middle on the road, its heading, how it leans (bikers), what it is doing.
struct VehicleView
{
	uint32_t Id = 0;
	EKind Kind = EKind::Hatchback;
	double X = 0.0, Y = 0.0, Z = 0.0;     // its middle on the road's surface (ride frame)
	double Yaw = 0.0;                     // radians: heading along (cos Yaw, sin Yaw) in (x, z)
	double Pitch = 0.0;                   // radians, nose up
	double Lean = 0.0;                    // radians, + to its right (bikers: v^2 k / g)
	double V = 0.0, Accel = 0.0;          // m/s, m/s^2 (sounds)
	double Steer = 0.0;                   // front wheels' angle, radians, + right
	int Ind = 0;
	bool Hazards = false, Braking = false;
	uint8_t Aux = 0;
};

// A rider on the road (the players' bikes): traffic hangs back behind one in its lane and stops for one stood in it.
struct Rider
{
	int Id = 0;
	double X = 0.0, Y = 0.0, Z = 0.0;
	double Vx = 0.0, Vz = 0.0;   // m/s
	bool Ghost = false;          // passing through (respawning): ignored
	bool Gesture = false;        // nodding or waving now (AI bikers nod back)
};

// ------------------------------------------------------------------------------------------------- brains (bikers)

// What a Brain sees round one vehicle, and what it answers (stage 6's AI bikers; the cars use the stream's own driving).
struct Near
{
	uint32_t Id = 0;
	EKind Kind = EKind::Hatchback;
	double Along = 0.0;    // metres ahead (+) or behind (-) of the vehicle, middle to middle, the way it is going
	double V = 0.0;        // m/s the same way as the vehicle (an oncoming one is negative)
	double Length = 4.3;
	double Shift = 0.0;    // a vehicle: off its own lane's centre (+ towards the crown); a rider: off the BRAIN's vehicle's
	                       // lane centre (+ towards the crown), so 0 is right in its way
	int Dir = 1;           // +1 going the vehicle's way, -1 towards it (a rider: by how it is moving, else its lane)
	bool Player = false;   // a rider (RiderId says which; Kind Biker, Length 2.2)
	int RiderId = -1;
	bool Out = false;      // overtaking
	uint32_t Group = 0;    // a biker's group (Vehicle::Group)
	bool Gesture = false;  // a rider nodding or waving now
	// [stage 6, 178] where its middle is, m across from the BRAIN's vehicle's own lane centre (+ towards the crown), as
	// it really is: lanes sit differently for a bike and a bus (LaneOffset by width), so Shift alone misplaces it
	double Across = 0.0;
};
struct BrainIn
{
	const Vehicle* Me = nullptr;
	const Rail* Road = nullptr;
	double Dt = 0.0;            // this step's seconds
	double Limit = 26.8;        // m/s here
	double LaneHalf = 1.4;      // half its lane's width
	double RoadHalf = 2.5;      // half the carriageway's
	double LaneCentre = 1.4;    // [179] how far its lane's line is from the road's middle
	double BendSpeed = 1e9;     // the most it can take the bends ahead at (as the cars work it out)
	double SightClear = 0.0;    // how far ahead the road is straight enough to see along (m)
	double Grade = 0.0;         // rise per metre the way it is going
	bool Junction = false;      // in or near a junction mouth (no overtaking)
	std::vector<Near> Same;     // going its way (overtaking ones too, Out set), 200 m behind to 200 m ahead
	std::vector<Near> Oncoming; // going the other way, 50 m behind to 400 m ahead
};
struct BrainOut
{
	double TargetV = 0.0;       // the speed it wants now (the stream eases to it at its kind's accel / brake)
	double TargetShift = 0.0;   // m off its lane's centre it wants (eased at ShiftRate)
	bool Overtaking = false;    // out: followers in its lane ignore it
	int Ind = 0;
	uint8_t Aux = 0;            // passed to its view and through co-op unchanged (a biker's gesture and its counter)
};
using Brain = std::function<void(const BrainIn& In, BrainOut& Out)>;

// ------------------------------------------------------------------------------------------------- settings

struct Settings
{
	bool On = false;            // Settings > Gameplay > Traffic (off by default: beenster Nov 30)
	bool Bikers = false;        // Settings > Gameplay > Other bikers (its own switch)
	double Amount = 0.5;        // 0 quiet .. 1 busy (0.5: the Godot game's numbers)
	double Speed = 0.5;         // 0 Sunday drivers .. 1 pressing on: moves the whole spread of paces
	double Hour = 12.0;         // the time of day (quiet at night)
	int Cap = 1000;             // the frame governor's most vehicles (ATorqueTraffic lowers it under pressure)
	int Force = -1;             // (a measurement: exactly this many round each rider group, -1 by the rules)
	double Clock = 0.0;         // [stage 4] the shared clock (s, the server's, as the traffic lights' lamps run by)
	uint32_t Kinds = ~0u;       // the kinds that can be drawn here (bit per EKind): one without a model turns up as a car
	                            // (or not at all, a biker: bikers come only with their brain set)
};

// ------------------------------------------------------------------------------------------------- the stream

class Stream
{
public:
	// Numbers from the Godot game (traffic_stream.gd, adventure_traffic.gd), as starting values.
	static constexpr int OpenCount = 5, TownCount = 11;   // round each group of riders at Amount 0.5
	static constexpr int MaxVehicles = 24;                // ever (2x the original's 12 at the busy end)
	static constexpr double SpawnNear = 460.0, SpawnFar = 820.0, Despawn = 950.0;
	static constexpr double SpawnEvery = 1.2;
	static constexpr double Gap = 3.0, Headway = 1.3, StopBrake = 3.0;
	static constexpr double BendStep = 6.0, BendEvery = 0.3, LaneShare = 0.45;
	static constexpr double ClimbDrag = 0.12;
	static constexpr double ShiftRate = 1.2;              // m/s sideways (a biker pulling out)
	static constexpr double GroupM = 600.0;               // riders this close along a rail count as one group
	static constexpr double BumpStand = 4.0;              // s stood with hazards on after a bump
	static constexpr double UnseenM = 140.0;              // nearer than this a vehicle is never made or removed in view
	static constexpr double FeederShare = 0.3;            // [stage 4] of those made, made on the side roads' rails

	Stream();
	uint32_t SeedRng = 1;   // (set before the first Step for a repeatable run; the host's own otherwise)

	// The rails: added by TrafficRoads (or a test), found by id; removed when nothing is on them and no rider near.
	Rail& AddRail(Rail R);
	const Rail* RailOf(int Id) const;
	Rail* RailOf(int Id);
	const std::vector<std::unique_ptr<Rail>>& Rails() const { return RailList; }
	void RemoveRail(int Id);
	// Which rail each rider's group spawns on (TrafficRoads sets it as riders move from road to road; -1 none).
	void SetRiderRail(int RiderId, int RailId);

	Settings Set;
	bool Host = true;   // runs it (the host or a solo game); a client only moves vehicles on between Unpacks
	// Whether a point (ride frame) is out of every player's sight (ATorqueTraffic: cameras; a test: its own rule).
	std::function<bool(double X, double Y, double Z)> Unseen;
	// [stage 7] Whether level crossing Key (RidePlan::LevelCrossing::Key) is warning of a train now (ATorqueLevelCrossing).
	std::function<bool(uint32_t Key)> CrossingShut;

	// Moves everything on Dt seconds; on the host, makes new ones out of sight and lets far ones go.
	void Step(double Dt, const std::vector<Rider>& Riders);
	const std::vector<Vehicle>& Vehicles() const { return List; }
	// Where each vehicle is drawn (after Step).
	void Views(std::vector<VehicleView>& Out) const;
	VehicleView ViewOf(const Vehicle& V) const;
	// How many should be out now (the settings, the roads, the hour, the cap).
	int Wanted() const { return LastWanted; }
	void Clear();

	// --- for the vehicles' and bikers' threads, and scripted drivers (traffic_stream.gd spawn_at / slot / take) ---
	// Puts a Kind on rail RailId at S going Dir at V m/s (negative: its own pace). Its id, 0 if it can't (host only).
	uint32_t SpawnAt(EKind Kind, int RailId, double S, int Dir, double V = -1.0);
	const Vehicle* Find(uint32_t Id) const;
	Vehicle* Take(uint32_t Id);       // the caller drives it (S, V, Dir, Shift, Ind, Aux); null if gone
	void Release(uint32_t Id);        // back to the stream from where it is
	void Remove(uint32_t Id);
	// A bike hit it (ATorqueTraffic): it stops, hazards on for BumpStand seconds, then drives on.
	void Bump(uint32_t Id);
	// Stage 6: the brain that drives every vehicle of a kind instead of the stream's own driving.
	void SetBrain(EKind Kind, Brain B);
	// What a brain would see round vehicle Id (also for tests).
	bool Look(uint32_t Id, BrainIn& In) const;

	// --- co-op: the host's vehicles as numbers (8 per vehicle), and a client's from them (matched by id) ---
	static constexpr int Packed = 8;
	void Pack(std::vector<float>& Out) const;
	// Late: seconds since the host packed it (each is aimed at where it has driven on to since).
	void Unpack(const std::vector<float>& In, double Late);

	// --- the checks (SimTest's and the game's traffic:check) ---
	struct Check
	{
		int Vehicles = 0, OffLane = 0, Overlaps = 0, SpawnedInView = 0, RemovedInView = 0, WrongWay = 0;
		double WorstOverlap = 0.0;
		// [stage 4] went over on a red (not amber) light; gave way (stood at a line); stopped at a red; vehicles on two
		// rails in each other's space (a junction's crash); the longest anyone stood at a line (s)
		int RanRed = 0, GaveWay = 0, StoppedAtRed = 0, Collisions = 0;
		// [stage 7] two coming towards each other side by side with less than their widths between (single track);
		// pulled over to let one by
		int Squeezed = 0, PulledOver = 0;
		int BusCalls = 0;   // [stage 7] buses that stood at a stop
		double WorstSqueeze = 0.0;
		double LongestWait = 0.0;
		std::function<void(const char* What, const Vehicle& A, const Vehicle& B)> Note;   // (a test's: told of each one)
	};
	Check Checks;   // counted as it runs

	// Lane geometry: how far right of the rail's middle (the way S grows) a vehicle's middle is in its lane.
	double LaneOffset(const Rail& R, double S, int Dir, EKind Kind) const;

private:
	std::vector<std::unique_ptr<Rail>> RailList;
	std::vector<Vehicle> List;
	std::vector<std::pair<int, int>> RiderRails;   // (rider id, rail id)
	std::vector<Rider> RidersNow;
	std::vector<std::pair<long long, double>> LastS;   // (rider id x 4096 + rail id, where it last was along that rail)
	double HintOf(int RiderId, int RailId) const;
	void SetHint(int RiderId, int RailId, double S);
	Brain Brains[size_t(EKind::Count)];
	std::mt19937 Rng;
	bool Seeded = false;
	int NextRail = 1;
	double SpawnTimer = 0.0;
	int LastWanted = 0;

	struct Focus { int Rail = 0; double S = 0.0; double Busy = 0.0; };
	std::vector<Focus> Foci;   // each group of riders, on its rail
	struct Block { int Rail = 0; double S = 0.0; int Dir = 0; double Half = 1.1; double V = 0.0; int RiderId = -1; double Left = 0.0; bool Gesture = false; };
	std::vector<Block> Blocks;   // riders in the lanes

	double Rand(double A, double B);
	double Gauss(double Mean, double Sd);
	uint32_t NewId();
	EKind PickKind(double Busy, double Half);
	double PickPace(EKind K, bool OpenRoad);
	double DriveLimit(const Rail::Sample& At) const;
	void Gather(const std::vector<Rider>& Riders);
	int WantedNow() const;
	double FromFocus(int RailId, double S) const;
	bool SeenAt(const Rail& R, double S, int Dir, EKind K) const;
	bool SpawnOne();
	bool SpawnFeeder(bool PairOnly);
	double FromRiders(double X, double Z) const;
	bool ClearAt(int RailId, double S, int Dir, double Gap) const;
	// How far ahead (m) of S going Dir the rail turns one way against it (or ends), up to Look; Look+1 if not.
	double AgainstAhead(const Rail& R, double S, int Dir, double Look) const;
	void Drive(Vehicle& V, double Dt);
	void DriveBrain(Vehicle& V, double Dt);
	// [stage 4] The most it may do now for the stops ahead (lights, give-ways, roundabouts): its state kept on V.
	double Junctions(Vehicle& V, const Rail& R, double Dt);
	double NextStop(Vehicle& V, const Rail& R, double Dt);
	double StopsBeyond(const Vehicle& V, const Rail& R) const;
	// [stage 7] Meeting one coming the other way (or a rider) where the road is too narrow to pass: one pulls over
	// onto the verge and stops, the other creeps by hugging its own edge. Sets V.ShiftWant.
	double Meet(Vehicle& V, const Rail& R);
	bool Yields(const Vehicle& V, const Vehicle& O, double OS, const Rail& R) const;
	bool Blocked(const Vehicle& V, const Rail& R, const RailStop& St) const;
	// (each vehicle's place and heading this step, by its index in List: for the junctions and the other rails' traffic)
	struct Place { double X = 0.0, Z = 0.0, Hx = 1.0, Hz = 0.0, Y = 0.0; };
	std::vector<Place> Places;
	void PlaceAll();
	bool PlaceAt(const Vehicle& V, double S, Place& P) const;   // (where V would be at S along its rail)
	// Vehicles on other rails over the same road (a side road's rail carries on along the ride's road): followed too.
	void FollowOthers(const Vehicle& V, const Rail& R, double Half, double& Hold) const;
	bool InWayOf(const Vehicle& V, const Vehicle& O) const;   // [178] (one out of its lane still across this one's path)
	void Follow(const Vehicle& V, double OtherS, double OtherHalf, double Half, double OtherV, double& Hold) const;
	void CountChecks();
};

// [178, beenster: "the test rider bot ... is riding down the centre of the road ... and he is not navigating around a
// roundabout - more like over it"] The robot rider's line: its own side of the road, on the lane line traffic keeps
// (a bike's place in it), round a roundabout the way the road goes round it. Plain C++ (SimTest's world_ride checks it).
struct RiderAim
{
	double X = 0.0, Z = 0.0;   // the point to steer for
	double S = NaN;            // where it is along the rail now (pass back as the next call's hint)
	int Dir = 1;               // the way it is going along the rail
	double Right = 0.0;        // how far right of the road's middle it is now (- its left), m
	double Lane = 0.0;         // how far right of the middle its lane line is (- left), m
	double Speed = 1e9;        // the most for the bends ahead (m/s), at Lean radians, braking Brake m/s/s to them
};
// Rail R the ride's road; (X, Z) and heading (Hx, Hz) the bike; Look m ahead along the lane. False if it is off the rail.
bool AimRider(const Rail& R, double X, double Z, double Hx, double Hz, double Look, double Hint, RiderAim& Out, double Lean = 0.42,
	double Brake = 2.0);
// [178] The robot rider's most speed for the traffic ahead of it in its path (going its way, or stood): it hangs back 2 s
// behind one and stops 6 m short of one stood. (X, Z), (Hx, Hz), V the bike's place, heading, m/s.
double RiderHoldFor(const std::vector<VehicleView>& Shown, double X, double Z, double Hx, double Hz, double V, double Brake = 3.0);
// [178] (beenster on 177: "a number of cars without colour, they're just greyish matte. Can we look into this and have
// more colour varieties?") A car's paint from its id (the same on every machine): Britain's mix (greys, black, white
// and blues the most, then silver, reds, greens, oranges, yellows, bronzes), a little brighter than the road's own
// share of grey. Linear base colour, 0 to 1. Its name for the log and tests.
const char* CarPaint(uint32_t Id, float Out[3]);
} // namespace TorqueTraffic
