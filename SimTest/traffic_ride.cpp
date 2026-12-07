// [AI traffic] WORLD_RIDE_TRAFFIC=1 (world_ride): the traffic run along the ride as the game runs it, a rider riding
// the ride's road end to end at a brisk pace, with rails made from the ride's roads (Traffic/TrafficRoads.h). Prints
// the stream's checks: none off its lane, overlapping another, the wrong way, or removed in view. Then rails made from
// the roads beside the ride (a rider roaming off it), carried on through their junctions.
#include "TrafficCore.h"
#include "BikerBrain.h"
#include "biker_watch.h"
#include "TrafficRoads.h"
#include "WorldRide.h"

#include <algorithm>
#include <chrono>
#define _USE_MATH_DEFINES
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace TorqueWorld;

int TrafficRide(const RidePlan& Plan)
{
	using namespace TorqueTraffic;
	TorqueTraffic::Stream T;
	T.SeedRng = 11;
	if (const char* Sd = std::getenv("WORLD_RIDE_TRAFFIC_SEED")) T.SeedRng = uint32_t(std::atoi(Sd));   // [stage 8] soak runs
	T.Set.On = true;
	T.Set.Bikers = true;
	Bikers::Install(T);   // [stage 6] the AI bikers ridden by their own brain, as the game installs it
	if (const char* A = std::getenv("WORLD_RIDE_TRAFFIC_AMOUNT")) T.Set.Amount = std::atof(A);
	Rail Road;
	if (!RailFor(Plan, Plan.Road.front().At.X, Plan.Road.front().At.Z, Road))
	{
		std::printf("traffic: FAIL no rail at the start\n");
		return 1;
	}
	const int RoadId = T.AddRail(Road).Id;
	const Rail& R = *T.RailOf(RoadId);
	int OneWay = 0, Junction = 0, Busy = 0;
	for (const RailPoint& P : R.Pts)
	{
		OneWay += P.OneWay != 0;
		Junction += P.Junction;
		Busy += P.Busy > 0.5;
	}
	std::printf("traffic: the ride's rail %.1f km, %d points (%d one way, %d in junctions, %d built up)\n", (R.SMax() - R.SMin()) / 1000.0, int(R.Pts.size()), OneWay,
		Junction, Busy);
	// [stage 4] its stops
	int Kinds[7] = {0, 0, 0, 0, 0, 0, 0}, Turns = 0;
	for (const RailStop& St : R.Stops)
	{
		++Kinds[int(St.Kind)];
		Turns += St.Turn != 0;
	}
	std::printf("traffic: the ride's rail's stops: %d give way, %d lights, %d roundabout entries, %d right turns across, %d left turns off (%d indicated), %d level crossing lines, %d bus stops\n",
		Kinds[0], Kinds[1], Kinds[2], Kinds[3], Kinds[4], Turns, Kinds[5], Kinds[6]);
	int Notes = 0;
	T.Checks.Note = [&](const char* What, const Vehicle& A, const Vehicle& B) {
		if (++Notes > 12 && std::string(What) != "crash") return;   // (every crash shown, though: they matter most)
		const VehicleView Va = T.ViewOf(A), Vb = T.ViewOf(B);
		const Rail* Ra = T.RailOf(A.Rail);
		const Rail* Rb = T.RailOf(B.Rail);
		std::printf("traffic:   %s: %u %s rail %d%s S %.0f dir %d v %.1f pend %u at (%.1f, %.1f) | %u %s rail %d%s S %.0f dir %d v %.1f pend %u at (%.1f, %.1f)\n", What,
			A.Id, KindName(A.Kind), A.Rail, Ra && Ra->Feeder ? "f" : "", A.S, A.Dir, A.V, A.Pending, Va.X, Va.Z, B.Id, KindName(B.Kind), B.Rail, Rb && Rb->Feeder ? "f" : "", B.S,
			B.Dir, B.V, B.Pending, Vb.X, Vb.Z);
		if (std::getenv("TDBG"))
			for (const Vehicle* Vx : {&A, &B})
				if (const Rail* Rx = T.RailOf(Vx->Rail))
				{
					const Rail::Sample L = Rx->At(Vx->S, true), Sm = Rx->At(Vx->S);
					std::printf("DBG   rail %d S %.1f..%.1f: at S %.1f laid (%.2f, %.2f) smooth (%.2f, %.2f) moved %.2f; head laid %.3f,%.3f smooth %.3f,%.3f half %.2f oneway %d junction %d\n",
						Rx->Id, Rx->SMin(), Rx->SMax(), Vx->S, L.X, L.Z, Sm.X, Sm.Z, std::hypot(L.X - Sm.X, L.Z - Sm.Z), L.Fx, L.Fz, Sm.Fx, Sm.Fz, Sm.Half, int(Sm.OneWay), int(Sm.Junction));
					if (std::getenv("TDBG_PTS"))
						for (const RailPoint& Pt : Rx->Pts)
							if (std::fabs(Pt.S - Vx->S) < 40.0) std::printf("DBG     pt S %.1f (%.2f, %.2f) half %.2f junction %d\n", Pt.S, Pt.X, Pt.Z, Pt.Half, int(Pt.Junction));
					for (const RailStop& Sx : Rx->Stops)
						if (std::fabs(Sx.S - Vx->S) < 60.0)
							std::printf("DBG     stop S %.1f dir %d kind %d at (%.1f, %.1f) clear %.1f junction %u turn %d; cleared %.1f\n", Sx.S, Sx.Dir, int(Sx.Kind), Sx.X, Sx.Z, Sx.Clear,
								Sx.Junction, Sx.Turn, Vx->ClearedS);
				}
	};
	std::map<uint32_t, int> SeenKind;
	int BikerSteps = 0, BikerOver = 0;
	double WorstBikerEdge = 1e9;
	std::vector<Rider> Riders(1);
	Riders[0].Id = 1;
	T.SetRiderRail(1, RoadId);
	double S = R.SMin() + 5.0, Tm = 0.0, MostOut = 0.0, SumOut = 0.0;
	BikerWatch Watch;
	const bool bStand = std::getenv("WORLD_RIDE_TRAFFIC_STAND") && std::string(std::getenv("WORLD_RIDE_TRAFFIC_STAND")) != "0";
	double StoodAt = R.SMin(), StandFor = 0.0;
	std::vector<uint32_t> Buses;
	std::vector<VehicleView> LastViews;
	std::vector<std::pair<uint32_t, double>> LastRate, NewRate;
	std::vector<double> Jolts;
	double Sideways = 0.0;
	int Steps = 0, FeedersMade = 0, OnFeeders = 0, FeederStops = 0, DualHalves = 0;
	double FedAt = -1e9, FeedMs = 0.0;
	const double Dt = 0.1;
	while (S < R.SMax() - 5.0)
	{
		// [stage 4] the side roads' rails round the rider, as the game keeps them (every 200 m ridden)
		if (std::fabs(S - FedAt) > 200.0)
		{
			FedAt = S;
			std::vector<std::string> Have;
			for (const auto& Ra : T.Rails()) Have.push_back(Ra->Key);
			std::vector<Rail> Made;
			const auto T0 = std::chrono::steady_clock::now();
			FeedersFor(Plan, R, S, 800.0, 6, Have, Made);
			FeedMs = std::max(FeedMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count());
			for (Rail& F : Made)
			{
				int Ow = 0;
				for (const RailPoint& P : F.Pts) Ow += P.OneWay != 0;
				DualHalves += Ow * 2 > int(F.Pts.size()) ? 1 : 0;
				FeederStops += int(F.Stops.size());
				T.AddRail(std::move(F));
				++FeedersMade;
			}
			// (let go: feeders nobody is near and nothing is on)
			std::vector<int> Gone;
			for (const auto& Ra : T.Rails())
			{
				if (!Ra->Feeder) continue;
				bool Used = false;
				for (const Vehicle& V : T.Vehicles()) Used = Used || V.Rail == Ra->Id;
				double Ps = 0.0, Pl = 0.0;
				if (!Used && !Ra->Project(Riders[0].X, Riders[0].Z, 1500.0, Ps, Pl)) Gone.push_back(Ra->Id);
			}
			for (int Id : Gone) T.RemoveRail(Id);
		}
		T.Set.Clock = Tm;
		// The rider: at the limit or the bend's speed (a bike's 5 m/s^2 sideways), in its lane.
		const Rail::Sample At = R.At(S);
		double V = std::min(At.Limit, std::sqrt(5.0 / std::max(std::fabs(R.Curvature(S)), 0.0005)));
		// [stage 6] WORLD_RIDE_TRAFFIC_STAND=1: the rider stops in its lane for a minute every 2 km (looking at the view,
		// as beenster was when two bikers were seen stuck together in 177), so traffic and bikers come by a stood rider
		if (bStand && !At.Junction && S - StoodAt > 2000.0)
		{
			StandFor += Dt;
			V = 0.0;
			if (StandFor > 60.0)
			{
				StoodAt = S;
				StandFor = 0.0;
			}
		}
		S += V * Dt;
		const double Left = (R.KeepLeft ? 1.0 : -1.0) * At.Half * 0.45;
		Riders[0].X = At.X + At.Fz * Left;
		Riders[0].Z = At.Z - At.Fx * Left;
		Riders[0].Y = At.Y;
		Riders[0].Vx = At.Fx * V;
		Riders[0].Vz = At.Fz * V;
		T.Step(Dt, Riders);
		Tm += Dt;
		Watch.Look(T, Dt, Tm);
		MostOut = std::max(MostOut, double(T.Vehicles().size()));
		// [178] (beenster: "the AI have a tendency to 'jolt' around a corner, turning a small amount instantly") How
		// smoothly each one turns: its turn rate's sudden changes from one step to the next (deg/s per step), and how far
		// its drawn place jumps sideways off where its last step's heading would have put it.
		{
			std::vector<VehicleView> Now;
			T.Views(Now);
			for (const VehicleView& Vv : Now)
			{
				auto It = std::find_if(LastViews.begin(), LastViews.end(), [&Vv](const VehicleView& L) { return L.Id == Vv.Id; });
				if (It == LastViews.end() || Vv.V < 2.0) continue;
				double Turn = Vv.Yaw - It->Yaw;
				while (Turn > M_PI) Turn -= 2.0 * M_PI;
				while (Turn < -M_PI) Turn += 2.0 * M_PI;
				const double Rate = Turn / Dt * 180.0 / M_PI;
				for (const auto& Lr : LastRate)
					if (Lr.first == Vv.Id)
					{
						const double Jolt = std::fabs(Rate - Lr.second);
						Jolts.push_back(Jolt);
						if (Jolt > 150.0 && std::getenv("TDBG"))
							if (const Vehicle* Vh = T.Find(Vv.Id))
							{
								const Rail* Vr = T.RailOf(Vh->Rail);
								size_t K = 0;
								if (Vr) while (K + 1 < Vr->Pts.size() && Vr->Pts[K + 1].S < Vh->S) ++K;
								std::printf("DBG jolt %.0f %s rail %d%s S %.1f v %.1f shift %.2f out %d kerb %d seg %.2f m (pt %zu of %zu)\n", Jolt, KindName(Vh->Kind),
									Vh->Rail, Vr && Vr->Feeder ? "f" : "", Vh->S, Vh->V, Vh->Shift, int(Vh->Out), int(Vh->Kerb),
									Vr && K + 1 < Vr->Pts.size() ? Vr->Pts[K + 1].S - Vr->Pts[K].S : -1.0, K, Vr ? Vr->Pts.size() : 0);
							}
					}
				NewRate.emplace_back(Vv.Id, Rate);
				// (sideways off its last heading's line: how much it steps across)
				const double Dx = Vv.X - It->X, Dz = Vv.Z - It->Z;
				const double Side = std::fabs(-Dx * std::sin(It->Yaw) + Dz * std::cos(It->Yaw)) - std::fabs(Turn) * std::hypot(Dx, Dz);
				if (Side > 0.15 && std::getenv("TDBG"))
					if (const Vehicle* Vh = T.Find(Vv.Id))
						if (const Rail* Vr = T.RailOf(Vh->Rail))
							std::printf("DBG side %.2f %s S %.1f v %.1f shift %.2f half %.2f -> %.2f oneway %d kerb %d\n", Side, KindName(Vh->Kind), Vh->S, Vh->V, Vh->Shift,
								Vr->At(Vh->S - Vh->Dir * Vh->V * Dt).Half, Vr->At(Vh->S).Half, int(Vr->At(Vh->S).OneWay), int(Vh->Kerb));
				Sideways = std::max(Sideways, Side);
			}
			LastViews = Now;
			LastRate.swap(NewRate);
			NewRate.clear();
		}
		for (const Vehicle& Ve : T.Vehicles())
			if (const Rail* Vr = T.RailOf(Ve.Rail)) OnFeeders += Vr->Feeder ? 1 : 0;
		SumOut += double(T.Vehicles().size());
		for (const Vehicle& Ve : T.Vehicles())
			if ((Ve.Kind == EKind::BusSingle || Ve.Kind == EKind::BusDouble) && std::find(Buses.begin(), Buses.end(), Ve.Id) == Buses.end()) Buses.push_back(Ve.Id);
		// [179] Which kinds came out (beenster, 177 co-op ride: "We didnt see any trucks or buses on our 50mile ride"), and
		// bikers on the oncoming side of the middle when not passing or filtering ("riders coming in the opposite
		// direction need to stay in lane unless they are overtaking").
		for (const Vehicle& Ve : T.Vehicles())
		{
			SeenKind[Ve.Id] = int(Ve.Kind);
			if (Ve.Kind != EKind::Biker || Ve.Out || Ve.V < 2.0) continue;
			const Rail* Vr = T.RailOf(Ve.Rail);
			if (!Vr) continue;
			const Rail::Sample Va = Vr->At(Ve.S);
			if (Va.OneWay != 0 || Va.Half < 2.3 || Va.Junction) continue;
			++BikerSteps;
			const double Edge = std::fabs(T.LaneOffset(*Vr, Ve.S, Ve.Dir, Ve.Kind)) - Ve.Shift - 0.45;
			if (Edge < 0.0) ++BikerOver;
			WorstBikerEdge = std::min(WorstBikerEdge, Edge);
		}
		++Steps;
	}
	const TorqueTraffic::Stream::Check& C = T.Checks;
	std::printf("traffic: ridden in %.0f min, %.1f vehicles out on average, %d at most; off lane %d, overlaps %d (worst %.2f m), wrong way %d, removed in view %d\n",
		Tm / 60.0, SumOut / std::max(Steps, 1), int(MostOut), C.OffLane, C.Overlaps, C.WorstOverlap, C.WrongWay, C.RemovedInView);
	int Fails = (C.OffLane > 0) + (C.Overlaps > 0) + (C.WrongWay > 0) + (C.RemovedInView > 0) + (MostOut < 1.0);
	std::printf("traffic: junctions: %d side roads' rails made (slowest %.1f ms, %d stops on them), %.1f%% of vehicle time on them; gave way %d times, stopped at red %d, "
		"went over on red %d, crashes between rails %d, longest wait %.0f s\n", FeedersMade, FeedMs, FeederStops, 100.0 * OnFeeders / std::max(1.0, SumOut), C.GaveWay,
		C.StoppedAtRed, C.RanRed, C.Collisions, C.LongestWait);
	Fails += (C.RanRed > 0) + (C.Collisions > 0) + (C.LongestWait > 120.0);
	std::printf("traffic: %d of the side roads' rails are mostly one way (a dual's other half, or one-way streets)\n", DualHalves);
	std::printf("traffic: single track: pulled over %d times, squeezed %d steps (worst %.2f m short)\n", C.PulledOver, C.Squeezed, C.WorstSqueeze);
	Fails += Watch.Report(T);
	{
		int ByKind[int(EKind::Count)] = {};
		for (const auto& Kv : SeenKind) ++ByKind[Kv.second];
		std::printf("traffic: kinds out:");
		for (int K = 0; K < int(EKind::Count); ++K) std::printf(" %s %d", KindName(EKind(K)), ByKind[K]);
		std::printf("\n");
		const int Heavy = ByKind[int(EKind::LorryRigid)] + ByKind[int(EKind::Artic)] + ByKind[int(EKind::BusSingle)] + ByKind[int(EKind::BusDouble)] + ByKind[int(EKind::Coach)];
		std::printf("traffic: lorries, buses and coaches: %d of %zu (%.1f%%)\n", Heavy, SeenKind.size(), 100.0 * Heavy / std::max<size_t>(SeenKind.size(), 1));
		std::printf("traffic: bikers over the middle while not passing: %d of %d steps (worst edge %.2f m)\n", BikerOver, BikerSteps, WorstBikerEdge);
		Fails += BikerOver > BikerSteps / 100;   // (1%: moments easing back in after a pass; 4.2% before 179)
	}
	if (!Jolts.empty())
	{
		std::sort(Jolts.begin(), Jolts.end());
		const double P99 = Jolts[size_t(double(Jolts.size() - 1) * 0.99)], P999 = Jolts[size_t(double(Jolts.size() - 1) * 0.999)];
		std::printf("traffic: smooth turning: turn rate's change from step to step %.1f deg/s (99%%), %.1f (99.9%%), worst %.1f; sideways step worst %.3f m\n",
			P99, P999, Jolts.back(), Sideways);
		Fails += P999 > 25.0 || Sideways > 0.15;
	}
	std::printf("traffic: towns: %d buses out, called at stops %d times\n", int(Buses.size()), C.BusCalls);
	Fails += C.WorstSqueeze > 0.3;
	// [178] The robot rider (TorqueBikePawn's -TorqueAutoRide) on its own side, round the roundabouts: a bike as a point
	// steered by pure pursuit at AimRider's point, its turn limited to 0.55 rad of lean, at 36 mph or the bends' speed.
	{
		double X = 0.0, Z = 0.0, Hx = 1.0, Hz = 0.0, V = 0.0, Hint = NaN;
		int WayDir = 1;
		{
			const double S0 = R.SMin() + 5.0;
			const Rail::Sample A = R.At(S0);
			const double Lane = (R.KeepLeft ? -1.0 : 1.0) * std::max(0.6, A.Half * 0.5);
			X = A.X - A.Fz * Lane;
			Z = A.Z + A.Fx * Lane;
			Hx = A.Fx;
			Hz = A.Fz;
		}
		const double Want = 36.0 / 2.23694, RDt = 1.0 / 30.0;
		int RSteps = 0, WrongSide = 0, Lost = 0, RingSteps = 0, Island = 0, OffRing = 0, Anti = 0;
		double SumErr = 0.0, WorstErr = 0.0, Ridden = 0.0;
		std::vector<int> RingsSeen;
		for (double RTm = 0.0; RTm < 3.0 * 3600.0; RTm += RDt)
		{
			RiderAim Aim;
			// (the look ahead: as the bike's robot, no further than a tight bend's own radius or so)
			double Look = 6.0 + 0.6 * V;
			if (!std::isnan(Hint))
			{
				double Tight = 0.0;
				for (double D = 0.0; D <= 20.0; D += 2.0) Tight = std::max(Tight, std::fabs(R.Curvature(Hint + D * WayDir)));
				if (Tight > 1e-3) Look = std::max(4.0, std::min(Look, 0.9 / Tight));
			}
			if (!AimRider(R, X, Z, Hx, Hz, Look, Hint, Aim))
			{
				++Lost;
				break;
			}
			Hint = Aim.S;
			WayDir = Aim.Dir;
			if ((Aim.Dir > 0 && Aim.S > R.SMax() - 20.0) || (Aim.Dir < 0 && Aim.S < R.SMin() + 20.0)) break;
			const Rail::Sample Here = R.At(Aim.S);
			// (its place: how far off its lane line, and on the wrong side of the middle, away from junctions and rings)
			bool OnRing = false;
			for (size_t Ri = 0; Ri < Plan.RoadRings.size(); ++Ri)
			{
				const auto& Rg = Plan.RoadRings[Ri];
				if (std::hypot(X - Rg.Mid.X, Z - Rg.Mid.Z) > Rg.Radius + Rg.Half + 2.0) continue;
				const double Off = Rg.OffOf(TorqueWorld::P2(X, Z));
				if (Off > Rg.Half + 0.5) continue;   // (outside it: on an arm)
				OnRing = true;
				++RingSteps;
				if (std::find(RingsSeen.begin(), RingsSeen.end(), int(Ri)) == RingsSeen.end()) RingsSeen.push_back(int(Ri));
				Island += Off < -Rg.Half;
				OffRing += std::fabs(Off) > Rg.Half;
				// (clockwise seen from above, x east and z south: (X - Mid) x heading > 0)
				if (V > 1.0) Anti += (X - Rg.Mid.X) * Hz - (Z - Rg.Mid.Z) * Hx < 0.0;
			}
			if (!OnRing && !Here.Junction)
			{
				++RSteps;
				const double Err = std::fabs(Aim.Right - Aim.Lane);
				SumErr += Err;
				WorstErr = std::max(WorstErr, Err);
				WrongSide += Here.Half >= 2.5 && Here.OneWay == 0 && (R.KeepLeft ? Aim.Right > 0.0 : Aim.Right < 0.0);
			}
			// The bike: speed to the bends', and turned towards the point as far as 0.55 rad of lean lets it.
			const double Go = std::min(Want, Aim.Speed);
			V = Go > V ? std::min(Go, V + 3.0 * RDt) : std::max(Go, V - 5.0 * RDt);
			const double Tx = Aim.X - X, Tz = Aim.Z - Z, D = std::max(std::hypot(Tx, Tz), 1.0);
			const double Err = std::atan2(Hx * Tz - Hz * Tx, Hx * Tx + Hz * Tz);   // (+ to the right: x east, z south)
			double Curv = 2.0 * std::sin(Err) / D;
			const double Most = 9.81 * std::tan(0.55) / std::max(V * V, 1.0);
			Curv = std::max(-Most, std::min(Most, Curv));
			const double Turn = Curv * V * RDt;
			const double Nx = Hx * std::cos(Turn) - Hz * std::sin(Turn), Nz = Hx * std::sin(Turn) + Hz * std::cos(Turn);
			Hx = Nx;
			Hz = Nz;
			X += Hx * V * RDt;
			Z += Hz * V * RDt;
			Ridden += V * RDt;
		}
		std::printf("traffic: robot rider: %.1f km ridden, off its lane line %.2f m on average (worst %.2f m), wrong side of the middle %d of %d steps; "
			"%zu roundabouts, %d steps on a ring (%d over the island, %d off the ring, %d going anticlockwise)%s\n",
			Ridden / 1000.0, SumErr / std::max(RSteps, 1), WorstErr, WrongSide, RSteps, RingsSeen.size(), RingSteps, Island, OffRing, Anti, Lost ? ", LOST the road" : "");
		Fails += Lost > 0 || Island > 0 || Anti > RingSteps / 20 || WrongSide > RSteps / 200 || SumErr / std::max(RSteps, 1) > 0.5;
	}
	// Rails for riders roaming off the ride: the middle of some of the roads beside it.
	int Made = 0, Tried = 0;
	double Longest = 0.0;
	for (int Which : Plan.PlanSides())
	{
		const std::vector<RoadPoint>& Pts = Plan.RoadOf(Which);
		if (Pts.size() < 10 || Tried >= 40) continue;
		++Tried;
		const RoadPoint& Mid = Pts[Pts.size() / 2];
		Rail Side;
		if (!RailFor(Plan, Mid.At.X, Mid.At.Z, Side)) continue;
		++Made;
		Longest = std::max(Longest, Side.SMax() - Side.SMin());
		Rail Again;
		if (!RailFromKey(Plan, Side.Key, Again) || Again.Pts.size() != Side.Pts.size())
		{
			std::printf("traffic: FAIL a side road's rail not made again from its key %s\n", Side.Key.c_str());
			++Fails;
		}
	}
	std::printf("traffic: %d of %d roads beside the ride made rails, the longest %.1f km\n", Made, Tried, Longest / 1000.0);
	if (Tried > 0 && Made * 2 < Tried) ++Fails;
	std::printf("traffic: %s\n", Fails ? "FAIL" : "PASS");
	return Fails ? 1 : 0;
}
