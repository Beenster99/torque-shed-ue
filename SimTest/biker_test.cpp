// [AI traffic, stage 6] The AI bikers' riding (Source/TorqueShedProto/Traffic/BikerBrain.h) on a test road.
//
// A straight two-lane road: our way along +x in the left lane (y 0 at its centre), the oncoming lane at +LaneWidth.
// Cars follow simple rules (their own pace, a gap behind what's in their lane, the biker included when it's in it);
// a scripted player rides too. Each scene checks what beenster asked for: the biker overtakes slower traffic (the
// player too) only with the road clear for the whole move, filters past a stopped queue at a walking-to-jogging pace,
// never rides along with the player, nods or waves once as it passes a player each way, never overlaps anything.
//
//   cmake -S SimTest -B build && cmake --build build --target biker_test && build/biker_test
#include "../Source/TorqueShedProto/Traffic/BikerBrain.h"
#include "../Source/TorqueShedProto/Traffic/TrafficCore.h"
#include "biker_watch.h"

#include <cstdlib>
#include <map>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace TorqueTraffic::Bikers;

namespace
{
int Failures = 0;
void Check(bool bOk, const std::string& What)
{
	std::printf("  %s  %s\n", bOk ? "ok  " : "FAIL", What.c_str());
	if (!bOk) ++Failures;
}

struct Veh
{
	double X = 0.0;      // front (along +x for our way; for oncoming, its front is its lowest x)
	double V = 0.0;      // m/s along its way (always >= 0)
	double Want = 0.0;
	double Y = 0.0;      // its middle across the road
	double Len = 4.5, Wid = 1.8;
	bool bOncoming = false;
	bool bPlayer = false;
	int Group = -1;
	bool bScripted = false;   // speed set by the scene, not by following
	double Braked = 0.0;      // the hardest it had to brake (m/s/s) because of the biker
};

struct Scene
{
	Road Rd;
	std::vector<Veh> Cars;
	Rider R;
	State S;
	double Bx = 0.0;          // the biker's front
	double MinGap = 1e9;      // the closest anything came to it (m, bumper to bumper, overlapping across)
	bool bOverlap = false;
	double OutOfLaneMinMeet = 1e9;   // while it was over the crown: the least time to meet anything oncoming (s)
	double MaxFilterSpeed = 0.0;
	double TimeOut = 0.0, TimeFilter = 0.0;
	int Passes = 0;
	int Nods = 0, Waves = 0;
	std::vector<int> GreetedFor;
	double AlongsidePlayer = 0.0;    // s it rode within 40 m of the player at within 2 m/s of their speed
	Mode Last = Mode::Cruise;
	std::string Log;

	double BikerBack() const { return Bx - 2.2; }

	std::vector<Other> View() const
	{
		std::vector<Other> Out;
		for (size_t I = 0; I < Cars.size(); ++I)
		{
			const Veh& C = Cars[I];
			Other O;
			O.Length = C.Len;
			O.Width = C.Wid;
			O.Across = C.Y;
			O.bSameWay = !C.bOncoming;
			O.Kind = C.bPlayer ? OtherKind::Player : (C.Group >= 0 ? OtherKind::Bike : (C.Len > 8.0 ? OtherKind::Heavy : OtherKind::Car));
			O.PlayerId = C.bPlayer ? int(I) : -1;
			O.Group = C.Group;
			if (C.bOncoming)
			{
				O.Ahead = C.X - Bx;
				O.Speed = -C.V;
			}
			else
			{
				O.Ahead = (C.X - C.Len) - Bx;
				O.Speed = C.V;
			}
			if (std::fabs(O.Ahead) < 600.0) Out.push_back(O);
		}
		return Out;
	}

	void Tick(double Dt)
	{
		const std::vector<Other> Near = View();
		const Out O = Step(R, S, Rd, Near, Dt);
		if (O.StartGesture == Gesture::Nod) ++Nods;
		if (O.StartGesture == Gesture::Wave) ++Waves;
		if (O.StartGesture != Gesture::None) GreetedFor.push_back(O.GestureFor);
		if (S.M == Mode::Pass && Last != Mode::Pass) ++Passes;
		if (S.M != Last) Log += std::string(ModeName(S.M)) + " ";
		Last = S.M;
		Bx += O.Speed * Dt;
		if (O.bOutOfLane) TimeOut += Dt;
		if (S.M == Mode::Filter) { TimeFilter += Dt; if (S.ModeTime > 2.5) MaxFilterSpeed = std::max(MaxFilterSpeed, O.Speed); }
		// (the cars: each follows what's in its lane ahead of it, the biker included when it's in the lane)
		for (Veh& C : Cars)
		{
			if (C.bScripted) { C.X += (C.bOncoming ? -C.V : C.V) * Dt; continue; }
			double Gap = 1e9, Lv = 0.0;
			bool bBiker = false;
			for (const Veh& D : Cars)
			{
				if (&D == &C || D.bOncoming != C.bOncoming || std::fabs(D.Y - C.Y) > 1.6) continue;
				const double G = C.bOncoming ? (C.X - (D.X + D.Len)) : ((D.X - D.Len) - C.X);
				if (G > -0.5 && G < Gap) { Gap = G; Lv = D.V; }
			}
			// (the biker in its lane: oncoming see it out on their side)
			if (std::fabs(S.Across - C.Y) < 1.6)
			{
				const double G = C.bOncoming ? (C.X - Bx) : (BikerBack() - C.X);
				const double Vb = C.bOncoming ? -O.Speed : O.Speed;
				if (G > -0.5 && G < Gap) { Gap = G; Lv = Vb; bBiker = true; }
			}
			const double Star = 2.0 + C.V * 1.5 + C.V * (C.V - Lv) / (2.0 * std::sqrt(2.0 * 4.0));
			double A = 2.0 * (1.0 - std::pow(C.V / std::max(C.Want, 0.5), 4.0));
			if (Gap < 1e8) A -= 2.0 * (std::max(Star, 0.0) / std::max(Gap, 0.1)) * (std::max(Star, 0.0) / std::max(Gap, 0.1));
			A = std::max(A, -9.0);
			if (bBiker && A < -0.5 && Gap < 150.0) C.Braked = std::max(C.Braked, -A);   // (an oncoming driver seeing a far-off overtaker eases a touch: not braking)
			C.V = std::max(0.0, C.V + A * Dt);
			C.X += (C.bOncoming ? -C.V : C.V) * Dt;
		}
		// (what the biker came close to)
		for (const Veh& C : Cars)
		{
			const bool bAcross = std::fabs(C.Y - S.Across) < C.Wid * 0.5 + 0.45;
			const double Lo = C.bOncoming ? C.X : C.X - C.Len, Hi = C.bOncoming ? C.X + C.Len : C.X;
			const double Gap = std::max(Lo - Bx, BikerBack() - Hi);
			if (bAcross) MinGap = std::min(MinGap, Gap);
			if (bAcross && Gap < 0.0 && !bOverlap) { bOverlap = true; Log += "[touch " + std::string(ModeName(S.M)) + " gap " + std::to_string(Gap) + " across " + std::to_string(S.Across) + " car y " + std::to_string(C.Y) + (C.bOncoming ? " oncoming" : "") + "] "; }
			if (C.bOncoming && bAcross && C.X > Bx) OutOfLaneMinMeet = std::min(OutOfLaneMinMeet, (C.X - Bx) / std::max(O.Speed + C.V, 1.0));
			if (C.bPlayer && !C.bOncoming && std::fabs(C.X - Bx) < 40.0 && std::fabs(C.V - O.Speed) < 2.0) AlongsidePlayer += Dt;
		}
	}
	void Run(double Seconds, double Dt = 1.0 / 30.0)
	{
		for (double T = 0.0; T < Seconds; T += Dt) Tick(Dt);
	}
};

Veh Car(double X, double V, bool bOncoming, double Y)
{
	Veh C;
	C.X = X;
	C.V = V;
	C.Want = V;
	C.bOncoming = bOncoming;
	C.Y = Y;
	return C;
}

Scene Base(uint64_t Seed = 7, double Pace = 1.08)
{
	Scene Sc;
	Sc.Rd.Limit = 26.8;
	Sc.Rd.SightClear = 600.0;   // (an open straight)
	Sc.R = MakeRider(Seed, 0.0, Sc.Rd.Limit, 0.0);
	Sc.R.Pace = Pace;
	Sc.S.Speed = 25.0;
	Sc.S.Across = Sc.R.RidePos;
	return Sc;
}
}

int main()
{
	{
		// [179] Engines by bike type (beenster: "appropriate sounds for their bike type"), and a four revs higher than a twin
		using TorqueTraffic::Bikers::Engine;
		using TorqueTraffic::Bikers::EngineFor;
		using TorqueTraffic::Bikers::RevsOf;
		Check(EngineFor("", "Sport", 34.0, 1) == Engine::Inline4, "a sports bike has a four");
		Check(EngineFor("", "Cruiser", -4.0, 3) == Engine::VTwin, "a cruiser has a V twin");
		Check(EngineFor("", "Cafe", 26.0, 4) == Engine::Twin360, "a cafe racer has a twin");
		Check(EngineFor("single", "Sport", 34.0, 1) == Engine::Single, "the json's engine wins");
		Check(EngineFor("", "", -4.0, 14) == Engine::VTwin && EngineFor("", "", 34.0, 9) == Engine::Inline4, "unknown family: by how its rider sits");
		Check(RevsOf(Engine::Inline4).High > RevsOf(Engine::VTwin).High + 0.4, "a four rings out higher than a V twin");
	}
	const double Mph = 0.44704;
	std::printf("AI bikers: riding, overtaking, filtering and greetings\n");

	{
		std::printf("1. A car at 40 mph on an open road\n");
		Scene Sc = Base();
		Sc.Cars.push_back(Car(120.0, 40 * Mph, false, 0.0));
		Sc.Run(40.0);
		Check(Sc.Passes == 1, "overtakes it once (" + std::to_string(Sc.Passes) + "): " + Sc.Log);
		Check(Sc.Bx > Sc.Cars[0].X + 30.0, "ends well ahead of it");
		Check(!Sc.bOverlap && Sc.MinGap > 1.0, "never touches it (closest " + std::to_string(Sc.MinGap) + " m)");
		Check(std::fabs(Sc.S.Across - Sc.R.RidePos) < 0.2, "back in its lane");
	}
	{
		std::printf("2. A car at 40 mph, oncoming traffic every 600 m\n");
		Scene Sc = Base();
		Sc.Cars.push_back(Car(80.0, 40 * Mph, false, 0.0));
		for (int K = 0; K < 30; ++K) Sc.Cars.push_back(Car(250.0 + 600.0 * K, 50 * Mph, true, 3.2));
		Sc.Run(90.0);
		Check(Sc.Passes >= 1, "still finds a gap and goes (" + std::to_string(Sc.Passes) + ")");
		Check(Sc.OutOfLaneMinMeet > 2.5, "never out with anything oncoming close (least " + std::to_string(Sc.OutOfLaneMinMeet) + " s to meet)");
		double Braked = 0.0;
		for (const Veh& C : Sc.Cars) if (C.bOncoming) Braked = std::max(Braked, C.Braked);
		Check(Braked < 0.5, "no oncoming driver has to brake for it");
		Check(!Sc.bOverlap, "never touches anything");
	}
	{
		std::printf("3. A car at 40 mph, oncoming every 120 m (no gap)\n");
		Scene Sc = Base();
		Sc.Cars.push_back(Car(80.0, 40 * Mph, false, 0.0));
		for (int K = 0; K < 60; ++K) Sc.Cars.push_back(Car(150.0 + 120.0 * K, 50 * Mph, true, 3.2));
		Sc.Run(40.0);
		Check(Sc.Passes == 0, "waits behind (" + std::to_string(Sc.Passes) + " passes)");
		Check(!Sc.bOverlap && Sc.MinGap > 2.0, "keeps a gap behind (closest " + std::to_string(Sc.MinGap) + " m)");
	}
	{
		std::printf("4. A car at 40 mph on a bendy lane (can see 140 m)\n");
		Scene Sc = Base();
		Sc.Rd.SightClear = 140.0;
		Sc.Cars.push_back(Car(80.0, 40 * Mph, false, 0.0));
		Sc.Run(30.0);
		Check(Sc.Passes == 0, "never goes where it can't see (" + std::to_string(Sc.Passes) + ")");
	}
	{
		std::printf("5. A junction 120 m ahead\n");
		Scene Sc = Base();
		Sc.Rd.NoPassAhead = 120.0;
		Sc.Cars.push_back(Car(60.0, 40 * Mph, false, 0.0));
		Sc.Tick(1.0 / 30.0);
		Sc.Run(3.0);
		Check(Sc.Passes == 0, "doesn't start a pass it can't finish before it");
	}
	{
		std::printf("6. Three cars together at 35 mph\n");
		Scene Sc = Base(11, 1.1);
		for (int K = 0; K < 3; ++K) Sc.Cars.push_back(Car(100.0 + 9.0 + 14.0 * K, 35 * Mph, false, 0.0));
		Sc.Run(45.0);
		bool bAhead = true;
		for (const Veh& C : Sc.Cars) bAhead = bAhead && Sc.BikerBack() > C.X;
		Check(bAhead, "gets past the lot: " + Sc.Log);
		Check(!Sc.bOverlap, "never touches any of them");
	}
	{
		std::printf("7. A queue stopped at lights (10 cars), nothing oncoming\n");
		Scene Sc = Base();
		Sc.S.Speed = 13.0;
		for (int K = 0; K < 10; ++K)
		{
			Veh C = Car(60.0 + 4.5 + 7.0 * K, 0.0, false, 0.0);
			C.bScripted = true;
			Sc.Cars.push_back(C);
		}
		Sc.Rd.NoPassAhead = 60.0 + 7.0 * 10 + 6.0;
		Sc.Run(40.0);
		Check(Sc.TimeFilter > 5.0, "filters along the queue (" + std::to_string(Sc.TimeFilter) + " s): " + Sc.Log);
		Check(Sc.MaxFilterSpeed <= 9.05, "no faster than 20 mph doing it (" + std::to_string(Sc.MaxFilterSpeed / Mph) + " mph)");
		Check(!Sc.bOverlap, "never touches a car");
		Check(Sc.Bx > 60.0 + 7.0 * 5, "gets well up the queue (" + std::to_string(Sc.Bx) + " m)");
	}
	{
		std::printf("8. A queue crawling at 5 mph on a narrow lane (2.6 m lanes)\n");
		Scene Sc = Base();
		Sc.S.Speed = 10.0;
		Sc.Rd.LaneWidth = Sc.Rd.OtherLaneWidth = 2.6;
		Sc.Rd.SightClear = 90.0;
		for (int K = 0; K < 6; ++K)
		{
			Veh C = Car(60.0 + 4.5 + 8.0 * K, 5 * Mph, false, 0.0);
			C.bScripted = true;
			Sc.Cars.push_back(C);
		}
		for (int K = 0; K < 30; ++K) Sc.Cars.push_back(Car(120.0 + 60.0 * K, 30 * Mph, true, 2.6));
		Sc.Run(20.0);
		Check(Sc.TimeFilter == 0.0, "doesn't filter where there's no room");
		Check(!Sc.bOverlap, "never touches anything");
	}
	{
		std::printf("9. The player ahead at the biker's own pace\n");
		Scene Sc = Base(5, 1.0);
		Veh P = Car(60.0, 26.8, false, 0.5);
		P.Len = 2.2; P.Wid = 0.9; P.bPlayer = true; P.bScripted = true;
		Sc.Cars.push_back(P);
		Sc.S.Speed = 26.8;
		Sc.Run(90.0);
		Check(Sc.AlongsidePlayer < 12.0, "doesn't ride along with them (" + std::to_string(Sc.AlongsidePlayer) + " s near at their pace): " + Sc.Log);
	}
	{
		std::printf("10. The player overtakes the biker\n");
		Scene Sc = Base(9, 0.9);
		Sc.S.Speed = 24.0;
		Veh P = Car(-60.0, 33.0, false, 3.0);
		P.Len = 2.2; P.Wid = 0.9; P.bPlayer = true; P.bScripted = true;
		Sc.Cars.push_back(P);
		Sc.Run(10.0);
		// (the player back in after passing, at a quick pace: the biker lets them go)
		Sc.Cars[0].Y = 0.5;
		Sc.Cars[0].V = 26.0;
		Sc.Run(40.0);
		Check(Sc.Nods + Sc.Waves == 1, "greets them once (" + std::to_string(Sc.Nods) + " nods, " + std::to_string(Sc.Waves) + " waves)");
		Check(Sc.Cars[0].X - Sc.Bx > 150.0, "and lets them go (" + std::to_string(Sc.Cars[0].X - Sc.Bx) + " m apart)");
	}
	{
		std::printf("11. The player coming the other way\n");
		Scene Sc = Base();
		Veh P = Car(400.0, 22.0, true, 3.0);
		P.Len = 2.2; P.Wid = 0.9; P.bPlayer = true; P.bScripted = true;
		Sc.Cars.push_back(P);
		Sc.Run(20.0);
		Check(Sc.Nods + Sc.Waves == 1, "greets them once (" + std::to_string(Sc.Nods) + " nods, " + std::to_string(Sc.Waves) + " waves)");
	}
	{
		std::printf("12. The biker overtakes a slow player\n");
		Scene Sc = Base();
		Veh P = Car(100.0, 18.0, false, 0.5);
		P.Len = 2.2; P.Wid = 0.9; P.bPlayer = true; P.bScripted = true;
		Sc.Cars.push_back(P);
		Sc.Run(30.0);
		Check(Sc.Passes == 1, "goes past them");
		Check(Sc.Nods + Sc.Waves == 1, "greets them as it goes by (" + std::to_string(Sc.Nods) + " nods, " + std::to_string(Sc.Waves) + " waves)");
		Check(!Sc.bOverlap && Sc.MinGap > 0.5, "never touches them");
	}
	{
		std::printf("13. Two bikers in a group\n");
		Scene Sc = Base(21, 1.05);
		Sc.R.Group = 3;
		Sc.R.GroupSlot = 1;
		Veh G = Car(40.0, 25.0, false, 0.5);
		G.Len = 2.2; G.Wid = 0.9; G.Group = 3; G.bScripted = true;
		Sc.Cars.push_back(G);
		Sc.Run(30.0);
		Check(Sc.Passes == 0, "doesn't overtake its own group's leader");
	}
	{
		std::printf("14. Many seeds, mixed traffic\n");
		int Touches = 0, Close = 0, Total = 0, Greetings = 0, Players = 0;
		for (uint64_t Seed = 1; Seed <= 200; ++Seed)
		{
			Scene Sc;
			Sc.Rd.Limit = 26.8;
			uint64_t X = Seed * 77;
			auto U = [&]() { X = X * 6364136223846793005ull + 1442695040888963407ull; return double(X >> 11) / 9007199254740992.0; };
			Sc.Rd.SightClear = 120.0 + 400.0 * U();
			Sc.Rd.LaneWidth = Sc.Rd.OtherLaneWidth = 2.8 + 0.8 * U();
			Sc.R = MakeRider(Seed, U() * 2.0 - 1.0, Sc.Rd.Limit, 0.0);
			Sc.S.Speed = 22.0;
			Sc.S.Across = Sc.R.RidePos;
			double At = 40.0;
			for (int K = 0; K < 8; ++K)
			{
				At += 40.0 + 200.0 * U();
				Veh C = Car(At, (30.0 + 25.0 * U()) * Mph, false, 0.0);
				if (U() < 0.2) C.Len = 12.0;
				if (K == 3) { C.Len = 2.2; C.Wid = 0.9; C.bPlayer = true; C.Y = 0.5; }
				Sc.Cars.push_back(C);
			}
			double On = 150.0;
			for (int K = 0; K < 40; ++K)
			{
				On += 60.0 + 500.0 * U();
				Sc.Cars.push_back(Car(On, (40.0 + 20.0 * U()) * Mph, true, 0.5 * (Sc.Rd.LaneWidth + Sc.Rd.OtherLaneWidth)));
			}
			Sc.Run(120.0);
			++Total;
			Touches += Sc.bOverlap ? 1 : 0;
			Close += Sc.OutOfLaneMinMeet < 1.2 ? 1 : 0;
			for (const Veh& C : Sc.Cars) if (C.bPlayer && Sc.BikerBack() > C.X + 5.0) { ++Players; Greetings += Sc.Nods + Sc.Waves > 0 ? 1 : 0; }
			if (Sc.bOverlap || Sc.OutOfLaneMinMeet < 1.2) std::printf("    seed %d: %s meet %.2f\n", int(Seed), Sc.Log.c_str(), Sc.OutOfLaneMinMeet);
		}
		Check(Touches == 0, "never touches anything in " + std::to_string(Total) + " rides (" + std::to_string(Touches) + ")");
		Check(Close == 0, "never out with anything oncoming under 1.2 s away (" + std::to_string(Close) + ")");
		Check(Greetings >= Players * 7 / 10, "greets the player on most rides (" + std::to_string(Greetings) + " of " + std::to_string(Players) + ")");
	}
	{
		std::printf("15. The same seed rides the same\n");
		Scene A = Base(42), B = Base(42);
		for (Scene* Sc : {&A, &B})
		{
			Sc->Cars.push_back(Car(80.0, 40 * Mph, false, 0.0));
			for (int K = 0; K < 30; ++K) Sc->Cars.push_back(Car(250.0 + 300.0 * K, 50 * Mph, true, 3.2));
			Sc->Run(60.0);
		}
		Check(A.Bx == B.Bx && A.Log == B.Log, "identical");
	}
	{
		std::printf("16. Gesture poses\n");
		const Pose N = GesturePose(Gesture::Nod, 0.3);
		const Pose W = GesturePose(Gesture::Wave, 0.9);
		const Pose E = GesturePose(Gesture::Wave, GestureLength(Gesture::Wave));
		Check(N.NodDeg > 10.0 && N.Wave == 0.0, "a nod dips the head");
		Check(W.Wave > 0.95, "a wave puts the arm out");
		Check(E.Wave < 0.01 && E.NodDeg < 0.1, "and both end back on the bar");
	}
	{
		std::printf("17. Paces\n");
		int Clash = 0;
		for (uint64_t Seed = 1; Seed <= 500; ++Seed)
		{
			const Rider R = MakeRider(Seed, 0.0, 26.8, 26.0);
			if (std::fabs(R.Pace * 26.8 - 26.0) < 0.1 * 26.0) ++Clash;
		}
		Check(Clash == 0, "none is made at the player's pace (" + std::to_string(Clash) + ")");
	}

	{
		std::printf("18. In the traffic stream: a winding B road, busy, the player riding it at 40 mph\n");
		int AllSeen = 0, AllMet = 0, AllGreeters = 0, AllOut = 0, AllOverlaps = 0;
		double AllWorst = 0.0;
		for (uint32_t Seed = 11; Seed <= 13; ++Seed)
		{
			using namespace TorqueTraffic;
			Stream T;
			T.SeedRng = Seed;
			T.Set.On = true;
			T.Set.Bikers = true;
			T.Set.Amount = 1.0;
			T.Set.Speed = 0.6;
			Rail Ra;
			double X = 0.0, Z = 0.0, Hd = 0.0;
			for (double S = 0.0; S <= 20000.0; S += 4.0)
			{
				RailPoint P;
				P.X = X;
				P.Z = Z;
				P.Half = 3.1;
				P.Limit = 26.8;
				Ra.Pts.push_back(P);
				const double K = std::fmod(S, 1800.0) > 1700.0 ? 0.02 : 0.0015 * std::sin(S / 400.0);
				Hd += K * 4.0;
				X += 4.0 * std::cos(Hd);
				Z += 4.0 * std::sin(Hd);
			}
			Ra.Measure(0.0);
			const int RailId = T.AddRail(std::move(Ra)).Id;
			const Rail* R = T.RailOf(RailId);
			Bikers::Install(T);
			std::vector<TorqueTraffic::Rider> Riders(1);
			Riders[0].Id = 1;
			T.SetRiderRail(1, RailId);
			double PS = 1500.0, PV = 17.9;
			const double Dt = 1.0 / 30.0;
			std::map<uint32_t, double> Alongside;
			std::map<uint32_t, int> Gestures;
			std::map<uint32_t, uint8_t> LastAux;
			int BikersSeen = 0, Out = 0;
			std::map<uint32_t, bool> Known, Met;
			for (double Tm = 0.0; Tm < 1000.0; Tm += Dt)
			{
				PS += PV * Dt;
				const Rail::Sample At = R->At(PS);
				const double Left = At.Half * 0.45;
				Riders[0].X = At.X + At.Fz * Left;
				Riders[0].Z = At.Z - At.Fx * Left;
				Riders[0].Vx = At.Fx * PV;
				Riders[0].Vz = At.Fz * PV;
				T.Step(Dt, Riders);
				for (const Vehicle& V : T.Vehicles())
				{
					if (V.Kind != EKind::Biker) continue;
					if (!Known[V.Id]) { Known[V.Id] = true; ++BikersSeen; }
					if (V.Out) ++Out;
					if (std::getenv("BIKER_DEBUG") && std::fmod(Tm, 5.0) < Dt)
					{
						BrainIn In;
						if (T.Look(V.Id, In))
						{
							double Lead = 1e9, LeadV = 0.0;
							for (const Near& N : In.Same) if (N.Along > 0.0 && N.Along < Lead) { Lead = N.Along; LeadV = N.V; }
							std::printf("  t %.0f biker %u dir %d S %.0f V %.1f pace %.2f sight %.0f lane %.1f road %.1f junction %d bend %.1f lead %.0f at %.1f, %d oncoming\n",
								Tm, V.Id, V.Dir, V.S, V.V, V.Pace, In.SightClear, In.LaneHalf, In.RoadHalf, In.Junction ? 1 : 0, In.BendSpeed, Lead, LeadV, int(In.Oncoming.size()));
						}
					}
					if (V.Dir == 1 && std::fabs(V.S - PS) < 30.0 && std::fabs(V.V - PV) < 2.0) Alongside[V.Id] += Dt;
				if (std::fabs(V.S - PS) < 15.0) Met[V.Id] = true;   // (passed by the player, or passing them, either way)
					if (Bikers::AuxCount(V.Aux) != Bikers::AuxCount(LastAux[V.Id])) ++Gestures[V.Id];
					LastAux[V.Id] = V.Aux;
				}
			}
			double Worst = 0.0;
			int Greeters = 0;
			for (const auto& A : Alongside) Worst = std::max(Worst, A.second);
			for (const auto& G : Gestures) Greeters += G.second > 0 && Met.count(G.first) ? 1 : 0;
			std::printf("    seed %u: %d bikers came by, %zu met the player, %d of them greeted, out overtaking %.0f s in all; overlaps %d, off lane %d\n",
				Seed, BikersSeen, Met.size(), Greeters, Out * Dt, T.Checks.Overlaps, T.Checks.OffLane);
			AllSeen += BikersSeen;
			AllGreeters += Greeters;
			AllMet += int(Met.size());
			AllOut += Out;
			AllWorst = std::max(AllWorst, Worst);
			AllOverlaps += T.Checks.Overlaps;
		}
		// (over three seeds: one alone is a few dozen bikers, too few to say "most")
		Check(AllSeen >= 12, "bikers on the road (" + std::to_string(AllSeen) + ")");
		Check(AllMet >= 6 && AllGreeters * 2 >= AllMet, "most that meet the player nod or wave (" + std::to_string(AllGreeters) + " of " + std::to_string(AllMet) + ")");
		Check(AllOut > 0, "they overtake");
		Check(AllWorst < 15.0, "none rides along with the player (longest " + std::to_string(AllWorst) + " s)");
		Check(AllOverlaps == 0, "nothing overlaps (" + std::to_string(AllOverlaps) + ")");
	}

	{
		// [178] beenster on 177: "I saw two bikes but they were conjoined and static, revving high". The same B road,
		// busy, the player stopping in its lane for a minute every 2 km (as when looking at the view), a few seeds:
		// no biker drawn inside another bike or a car, none revving without moving, none stood for good.
		std::printf("19. In the traffic stream with the player stopping now and then: none conjoined, frozen or stuck\n");
		using namespace TorqueTraffic;
		int Bad = 0, Watched = 0;
		for (uint32_t Seed = 21; Seed <= 26; ++Seed)
		{
			Stream T;
			T.SeedRng = Seed;
			T.Set.On = true;
			T.Set.Bikers = true;
			T.Set.Amount = 1.0;
			T.Set.Speed = 0.6;
			Rail Ra;
			double X = 0.0, Z = 0.0, Hd = 0.0;
			for (double S = 0.0; S <= 20000.0; S += 4.0)
			{
				RailPoint P;
				P.X = X;
				P.Z = Z;
				P.Half = Seed % 2 ? 3.1 : 2.6;   // (and a narrower one)
				P.Limit = 26.8;
				Ra.Pts.push_back(P);
				const double K = std::fmod(S, 1800.0) > 1700.0 ? 0.02 : 0.0015 * std::sin(S / 400.0);
				Hd += K * 4.0;
				X += 4.0 * std::cos(Hd);
				Z += 4.0 * std::sin(Hd);
			}
			Ra.Measure(0.0);
			const int RailId = T.AddRail(std::move(Ra)).Id;
			const Rail* R = T.RailOf(RailId);
			Bikers::Install(T);
			std::vector<TorqueTraffic::Rider> Riders(1);
			Riders[0].Id = 1;
			T.SetRiderRail(1, RailId);
			double PS = 1500.0, StoodAt = 0.0, StandFor = 0.0;
			const double Dt = 1.0 / 30.0;
			BikerWatch W;
			for (double Tm = 0.0; Tm < 900.0; Tm += Dt)
			{
				double PV = 17.9;
				if (PS - StoodAt > 2000.0)
				{
					PV = 0.0;
					StandFor += Dt;
					if (StandFor > 60.0) { StoodAt = PS; StandFor = 0.0; }
				}
				PS += PV * Dt;
				const Rail::Sample At = R->At(PS);
				const double Left = At.Half * 0.45;
				Riders[0].X = At.X + At.Fz * Left;
				Riders[0].Z = At.Z - At.Fx * Left;
				Riders[0].Vx = At.Fx * PV;
				Riders[0].Vz = At.Fz * PV;
				T.Step(Dt, Riders);
				W.Look(T, Dt, Tm);
			}
			Bad += W.Report(T);
			Watched += int(W.Last.size());
		}
		Check(Watched >= 20, "bikers on the road (" + std::to_string(Watched) + ")");
		Check(Bad == 0, "none conjoined, frozen or stuck (" + std::to_string(Bad) + " failed)");
	}

	std::printf("%s (%d failures)\n", Failures ? "FAILED" : "all passed", Failures);
	return Failures ? 1 : 0;
}
