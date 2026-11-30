// [AI traffic] The traffic's core (Source/TorqueShedProto/Traffic/TrafficCore.h) on made-up roads: a winding B road
// with a village on it, a single-track lane and a one-way street, ridden by one or two riders. Checks that no vehicle
// ever leaves its lane, overlaps another, turns up or goes in view, or goes the wrong way; that drivers keep a gap
// behind a rider, slow for bends, spread round the limit (some over it, more at the top of the speed slider); that the
// amount slider, the hour, the cap and the switches do what they say; that a brain drives a biker; and that a client
// fed the host's snapshots shows the same vehicles in the same places.
#include "TrafficCore.h"
#include "TrafficLooks.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <random>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

using namespace TorqueTraffic;

static int Fails = 0;
static void Expect(bool Ok, const std::string& What)
{
	std::printf("%s %s\n", Ok ? "PASS" : "FAIL", What.c_str());
	if (!Ok) ++Fails;
}

// A road of Length m: gentle and sharp bends, a hill, a village (30 mph) in the middle.
static Rail MakeRoad(double Length, double Half, bool Village, int OneWay = 0)
{
	Rail R;
	double X = 0.0, Z = 0.0, H = 0.0, Y = 0.0;
	for (double S = 0.0; S <= Length; S += 4.0)
	{
		RailPoint P;
		P.X = X;
		P.Z = Z;
		P.Y = Y;
		P.Half = Half;
		P.Limit = 26.8;
		P.OneWay = (signed char)OneWay;
		if (Village && S > Length * 0.45 && S < Length * 0.55)
		{
			P.Limit = 13.4;
			P.Busy = 1.0;
		}
		R.Pts.push_back(P);
		// bends: a slow wiggle, and a hairpin-ish bend every 1.5 km
		double K = 0.004 * std::sin(S / 300.0);
		if (std::fmod(S, 1500.0) > 1400.0) K = 0.03;
		H += K * 4.0;
		X += 4.0 * std::cos(H);
		Z += 4.0 * std::sin(H);
		Y += 4.0 * 0.06 * std::sin(S / 800.0);   // hills up to 6%
	}
	R.Measure(0.0);
	return R;
}

struct Ride
{
	Stream T;
	std::vector<Rider> Riders;
	std::vector<double> RiderS;
	std::vector<double> RiderV;
	int RailId = 0;
	// overs: how many drivers seen over the limit, of how many judged (on the straight, unhindered)
	int Over = 0, Judged = 0;
	double MinGapBehindRider = 1e9;
};

static void Run(Ride& R, double Seconds, double Dt = 1.0 / 30.0)
{
	const Rail* Ra = R.T.RailOf(R.RailId);
	std::map<uint32_t, bool> Counted;
	for (double Tm = 0.0; Tm < Seconds; Tm += Dt)
	{
		for (size_t I = 0; I < R.Riders.size(); ++I)
		{
			R.RiderS[I] += R.RiderV[I] * Dt;
			const Rail::Sample At = Ra->At(R.RiderS[I]);
			// in the left lane (riding the way S grows)
			const double Left = At.Half * 0.45;
			R.Riders[I].X = At.X + At.Fz * Left;
			R.Riders[I].Z = At.Z - At.Fx * Left;
			R.Riders[I].Y = At.Y;
			R.Riders[I].Vx = At.Fx * R.RiderV[I];
			R.Riders[I].Vz = At.Fz * R.RiderV[I];
		}
		R.T.Step(Dt, R.Riders);
		for (const Vehicle& V : R.T.Vehicles())
		{
			for (size_t I = 0; I < R.Riders.size(); ++I)
				// (a driver coming up behind the rider: the test's rider never slows, so it rides into slow ones itself)
				if (V.Dir == 1 && V.Kind != EKind::Biker && V.V > R.RiderV[I] && V.S < R.RiderS[I] && R.RiderS[I] - V.S < 60.0)
				{
					const double GapNow = R.RiderS[I] - V.S - SpecOf(V.Kind).Length * 0.5 - 1.1;
					if (GapNow < 0.0 && R.MinGapBehindRider >= 0.0 && std::getenv("TRAFFIC_DEBUG"))
						std::printf("  into the rider at t %.1f: %s S %.1f V %.1f rider S %.1f V %.1f\n", Tm, KindName(V.Kind), V.S, V.V, R.RiderS[I], R.RiderV[I]);
					R.MinGapBehindRider = std::min(R.MinGapBehindRider, GapNow);
				}
			// Judge each driver's pace once, cruising on a straight open stretch with nothing near ahead.
			if (Counted[V.Id] || V.Kind == EKind::Biker) continue;
			const Rail::Sample At = Ra->At(V.S);
			if (At.Busy > 0.0 || std::fabs(Ra->Curvature(V.S)) > 0.001 || SpecOf(V.Kind).Heavy) continue;
			bool Clear = true;
			for (const Vehicle& O : R.T.Vehicles())
				if (&O != &V && O.Dir == V.Dir && (O.S - V.S) * V.Dir > 0.0 && (O.S - V.S) * V.Dir < 150.0) Clear = false;
			for (size_t I = 0; I < R.Riders.size(); ++I)
				if (std::fabs(R.RiderS[I] - V.S) < 150.0) Clear = false;
			if (!Clear || V.Accel < -0.1 || V.Accel > 0.1) continue;
			Counted[V.Id] = true;
			++R.Judged;
			if (V.V > At.Limit * 1.01) ++R.Over;
		}
	}
}

static Ride Setup(double Length, double Half, bool Village, double Speed, double Amount, int Riders = 1, int OneWay = 0)
{
	Ride R;
	R.T.SeedRng = 7;
	R.T.Set.On = true;
	R.T.Set.Speed = Speed;
	R.T.Set.Amount = Amount;
	Rail Ra = MakeRoad(Length, Half, Village, OneWay);
	R.RailId = R.T.AddRail(std::move(Ra)).Id;
	for (int I = 0; I < Riders; ++I)
	{
		Rider Ri;
		Ri.Id = I + 1;
		R.Riders.push_back(Ri);
		R.RiderS.push_back(2000.0 + I * 5000.0);
		R.RiderV.push_back(18.0);
		R.T.SetRiderRail(Ri.Id, R.RailId);
	}
	return R;
}

int main()
{
	// --- a B road with a village, one rider at 40 mph, middle settings, ten minutes ---
	{
		Ride R = Setup(16000.0, 3.0, true, 0.5, 0.5);
		Run(R, 600.0);
		const Stream::Check& C = R.T.Checks;
		std::printf("B road: most out %d, judged %d, over the limit %d\n", C.Vehicles, R.Judged, R.Over);
		Expect(C.Vehicles >= 4 && C.Vehicles <= 14, "B road: a handful of vehicles round the rider");
		Expect(C.OffLane == 0, "B road: none off its lane");
		Expect(C.Overlaps == 0, "B road: none overlapping (worst " + std::to_string(C.WorstOverlap) + " m)");
		Expect(C.RemovedInView == 0, "B road: none removed in view");
		Expect(C.WrongWay == 0, "B road: none the wrong way");
		Expect(R.MinGapBehindRider > 1.5, "B road: drivers keep a gap behind the rider (least " + std::to_string(R.MinGapBehindRider) + " m)");
		Expect(R.Judged >= 5 && R.Over * 2 < R.Judged, "B road: most drivers at or under the limit");
	}
	// --- the speed slider: more over the limit at the top than at the bottom ---
	{
		Ride Lo = Setup(16000.0, 3.5, false, 0.0, 1.0);
		Ride Hi = Setup(16000.0, 3.5, false, 1.0, 1.0);
		Run(Lo, 900.0);
		Run(Hi, 900.0);
		const double LoShare = Lo.Judged ? double(Lo.Over) / Lo.Judged : 0.0;
		const double HiShare = Hi.Judged ? double(Hi.Over) / Hi.Judged : 0.0;
		std::printf("speed slider: over the limit %d/%d at the bottom, %d/%d at the top\n", Lo.Over, Lo.Judged, Hi.Over, Hi.Judged);
		Expect(LoShare > 0.0 && HiShare > LoShare * 1.5, "speed slider: more drivers over the limit at the top");
		Expect(Hi.T.Checks.Overlaps == 0 && Lo.T.Checks.Overlaps == 0, "speed slider: no overlaps");
	}
	// --- the amount slider, the hour, the cap, the switches ---
	{
		Ride Quiet = Setup(16000.0, 3.5, false, 0.5, 0.0);
		Ride Busy = Setup(16000.0, 3.5, false, 0.5, 1.0);
		Run(Quiet, 300.0);
		Run(Busy, 300.0);
		std::printf("amount: wanted %d quiet, %d busy\n", Quiet.T.Wanted(), Busy.T.Wanted());
		Expect(Busy.T.Wanted() >= 3 * Quiet.T.Wanted() && Quiet.T.Wanted() >= 1, "amount slider: busy is several times quiet");
		Ride Night = Setup(16000.0, 3.5, false, 0.5, 0.5);
		Night.T.Set.Hour = 3.0;
		Run(Night, 60.0);
		Ride Rush = Setup(16000.0, 3.5, false, 0.5, 0.5);
		Rush.T.Set.Hour = 17.5;
		Run(Rush, 60.0);
		Expect(Night.T.Wanted() < Rush.T.Wanted(), "hour: quieter at 3 am than at 5:30 pm");
		Ride Capped = Setup(16000.0, 3.5, false, 0.5, 1.0);
		Run(Capped, 200.0);
		const int Before = int(Capped.T.Vehicles().size());
		Capped.T.Set.Cap = 2;
		Run(Capped, 120.0);
		std::printf("cap: %d out, then %d under a cap of 2\n", Before, int(Capped.T.Vehicles().size()));
		Expect(Before > 2 && int(Capped.T.Vehicles().size()) <= 2, "governor cap: thinned to the cap");
		Expect(Capped.T.Checks.RemovedInView == 0, "governor cap: thinned out of sight only");
		Capped.T.Set.On = false;
		Run(Capped, 1.0);
		Expect(Capped.T.Vehicles().empty(), "switch off: every vehicle gone");
		Ride Off = Setup(16000.0, 3.5, false, 0.5, 0.5);
		Off.T.Set.On = false;
		Run(Off, 120.0);
		Expect(Off.T.Vehicles().empty() && Off.T.Checks.Vehicles == 0, "off by default: no traffic");
		Ride Forced = Setup(16000.0, 3.5, false, 0.5, 0.5);
		Forced.T.Set.Force = 20;
		Run(Forced, 400.0);
		std::printf("force 20: %d out\n", int(Forced.T.Vehicles().size()));
		Expect(Forced.T.Wanted() == 20, "measurement: forced to 20 round the rider");
	}
	// --- a single-track lane: quiet, nothing heavy ---
	{
		Ride R = Setup(16000.0, 1.6, false, 0.5, 1.0);
		int Told = 0;
		if (std::getenv("TRAFFIC_DEBUG"))
			R.T.Checks.Note = [&Told](const char* What, const Vehicle& A, const Vehicle& B) {
				if (++Told > 30) return;
				std::printf("  %s: %u %s S %.1f dir %d v %.1f shift %.2f want %.2f | %u %s S %.1f dir %d v %.1f shift %.2f want %.2f\n", What, A.Id, KindName(A.Kind), A.S, A.Dir, A.V,
					A.Shift, A.ShiftWant, B.Id, KindName(B.Kind), B.S, B.Dir, B.V, B.Shift, B.ShiftWant);
			};
		Run(R, 300.0);
		bool Heavy = false;
		for (const Vehicle& V : R.T.Vehicles()) Heavy = Heavy || (SpecOf(V.Kind).Heavy && V.Kind != EKind::Tractor);
		Expect(!Heavy, "single track: no lorries or coaches");
		Expect(R.T.Checks.OffLane == 0, "single track: none off the road");
		std::printf("single track: pulled over %d times, squeezed past %d steps (worst %.2f m short)\n", R.T.Checks.PulledOver, R.T.Checks.Squeezed, R.T.Checks.WorstSqueeze);
		Expect(R.T.Checks.WorstSqueeze < 0.3, "single track: one pulls over, the other gets by (stage 7)");
	}
	// --- a one-way road: all one way ---
	{
		Ride R = Setup(16000.0, 3.5, false, 0.5, 1.0, 1, 1);
		Run(R, 300.0);
		Expect(R.T.Checks.WrongWay == 0 && R.T.Checks.Vehicles > 0, "one way: none the wrong way");
		Expect(R.T.Checks.Overlaps == 0, "one way: no overlaps");
	}
	// --- two riders far apart: traffic round each ---
	{
		Ride R = Setup(16000.0, 3.0, false, 0.5, 0.5, 2);
		Run(R, 240.0);
		int NearA = 0, NearB = 0;
		for (const Vehicle& V : R.T.Vehicles())
		{
			if (std::fabs(V.S - R.RiderS[0]) < 1000.0) ++NearA;
			if (std::fabs(V.S - R.RiderS[1]) < 1000.0) ++NearB;
		}
		std::printf("two groups: %d round the first, %d round the second\n", NearA, NearB);
		Expect(NearA >= 2 && NearB >= 2, "two groups: traffic round each rider");
	}
	// --- a brain drives the bikers ---
	{
		Ride R = Setup(16000.0, 3.0, false, 0.5, 1.0);
		R.T.Set.Bikers = true;
		int Called = 0;
		R.T.SetBrain(EKind::Biker, [&Called](const BrainIn& In, BrainOut& Out) {
			++Called;
			Out.TargetV = std::min(In.BendSpeed, In.Limit * 1.1);
			Out.TargetShift = 0.5;
			Out.Aux = 3;
		});
		Run(R, 400.0);
		int Bikers = 0;
		bool Shifted = true;
		for (const Vehicle& V : R.T.Vehicles())
			if (V.Kind == EKind::Biker)
			{
				++Bikers;
				Shifted = Shifted && std::fabs(V.Shift - 0.5) < 0.01 && V.Aux == 3;
			}
		std::printf("bikers: %d out, brain called %d times\n", Bikers, Called);
		Expect(Called > 0 && Shifted, "bikers: driven by their brain");
	}
	// --- co-op: a client fed the host's snapshots five times a second sees the same ---
	{
		Ride Host = Setup(16000.0, 3.0, true, 0.5, 0.7);
		Stream Client;
		Client.Host = false;
		Rail Copy = *Host.T.RailOf(Host.RailId);
		Client.AddRail(std::move(Copy));
		std::vector<float> Snap;
		double Worst = 0.0;
		const double Dt = 1.0 / 30.0;
		double Since = 0.0;
		for (double Tm = 0.0; Tm < 120.0; Tm += Dt)
		{
			Run(Host, Dt, Dt);
			Client.Step(Dt, Host.Riders);
			Since += Dt;
			if (Since >= 0.2)
			{
				Since = 0.0;
				Host.T.Pack(Snap);
				Client.Unpack(Snap, 0.0);
			}
			if (Tm > 20.0)
				for (const Vehicle& V : Host.T.Vehicles())
					if (const Vehicle* C = Client.Find(V.Id)) Worst = std::max(Worst, std::fabs(C->S - V.S));
		}
		std::printf("co-op: worst gap between host and client %.2f m, %d vs %d vehicles\n", Worst, int(Host.T.Vehicles().size()), int(Client.Vehicles().size()));
		Expect(Worst < 3.0, "co-op: the client's vehicles within 3 m of the host's");
	}
	// --- [stage 4] a crossroads: a through road east-west, a lesser road north-south giving way (then with lights) ---
	for (int Lights = 0; Lights < 2; ++Lights)
	{
		Stream T;
		T.SeedRng = 5;
		T.Set.On = true;
		T.Set.Force = 20;
		auto Straight = [](bool AlongX, bool Feeder) {
			Rail R;
			R.Feeder = Feeder;
			for (double D = -1500.0; D <= 1500.0; D += 4.0)
			{
				RailPoint P;
				P.X = AlongX ? D : 0.0;
				P.Z = AlongX ? 0.0 : D;
				P.Half = 3.5;
				P.Limit = 13.4;
				P.Busy = 1.0;
				P.Junction = std::fabs(D) < 15.0;
				R.Pts.push_back(P);
			}
			R.Measure(-1500.0);
			return R;
		};
		Rail Main = Straight(true, false), Cross = Straight(false, true);
		for (const int Dir : {1, -1})
		{
			RailStop St;
			St.Dir = Dir;
			St.X = 0.0;
			St.Z = 0.0;
			St.Junction = 99;
			St.Clear = 6.0;
			St.Kind = Lights ? EStop::Lights : EStop::GiveWay;
			St.S = -Dir * 6.0;
			St.Start = 0.0;
			Cross.Stops.push_back(St);
			if (Lights)
			{
				St.Start = SignalCycle * 0.5;
				Main.Stops.push_back(St);
			}
		}
		std::sort(Cross.Stops.begin(), Cross.Stops.end(), [](const RailStop& A, const RailStop& B) { return A.S < B.S; });
		std::sort(Main.Stops.begin(), Main.Stops.end(), [](const RailStop& A, const RailStop& B) { return A.S < B.S; });
		const int MainId = T.AddRail(std::move(Main)).Id, CrossId = T.AddRail(std::move(Cross)).Id;
		std::vector<Rider> Riders(1);
		Riders[0].Id = 1;
		Riders[0].X = 40.0;
		Riders[0].Z = 40.0;
		T.SetRiderRail(1, MainId);
		int Notes = 0;
		T.Checks.Note = [&Notes](const char* What, const Vehicle& A, const Vehicle& B) {
			if (getenv("TDBG") && ++Notes <= 12)
				std::printf("  %s: %u %s rail %d S %.1f dir %d v %.1f pend %u | %u %s rail %d S %.1f dir %d v %.1f pend %u\n", What, A.Id, KindName(A.Kind), A.Rail, A.S, A.Dir, A.V,
					A.Pending, B.Id, KindName(B.Kind), B.Rail, B.S, B.Dir, B.V, B.Pending);
		};
		double Clock = 0.0, NextMain = 0.0, NextCross = 0.0;
		int Made = 0;
		std::mt19937 Gaps(3);
		for (double Tm = 0.0; Tm < 900.0; Tm += 1.0 / 30.0)
		{
			// (a busy through road, a vehicle each way every 6 to 20 s; the lesser road one every 10 to 30 s)
			if (Tm >= NextMain)
			{
				NextMain = Tm + std::uniform_real_distribution<double>(6.0, 20.0)(Gaps);
				for (const int Dir : {1, -1}) Made += T.SpawnAt(EKind::Hatchback, MainId, -Dir * 400.0, Dir) != 0;
			}
			if (Tm >= NextCross)
			{
				NextCross = Tm + std::uniform_real_distribution<double>(10.0, 30.0)(Gaps);
				for (const int Dir : {1, -1}) Made += T.SpawnAt(EKind::Hatchback, CrossId, -Dir * 400.0, Dir) != 0;
			}
			Clock += 1.0 / 30.0;
			T.Set.Clock = Clock;
			T.Step(1.0 / 30.0, Riders);
		}
		const Stream::Check& C = T.Checks;
		std::printf("crossroads (%s): %d made, gave way %d, stopped at red %d, over on red %d, crashes %d, overlaps %d, longest wait %.0f s\n", Lights ? "lights" : "give way",
			Made, C.GaveWay, C.StoppedAtRed, C.RanRed, C.Collisions, C.Overlaps, C.LongestWait);
		Expect(C.Collisions == 0 && C.Overlaps == 0, std::string("crossroads (") + (Lights ? "lights" : "give way") + "): no crashes");
		Expect(Made > 150, "crossroads: traffic both ways on both roads");
		if (Lights) Expect(C.StoppedAtRed > 10 && C.RanRed == 0 && C.LongestWait < 40.0, "crossroads: stops at red, never runs one, waits under a cycle");
		else Expect(C.GaveWay > 10 && C.LongestWait < 60.0, "crossroads: the lesser road gives way, and gets out");
	}
	// --- [stage 5] the vehicles' models (traffic.json): their lengths as the stream drives them, poses on a bend ---
	{
		std::string Text;
		{
			std::ifstream F(std::string(TORQUE_SIMTEST) + "/../Data/RideUK/Traffic/traffic.json", std::ios::binary);
			std::stringstream Ss;
			Ss << F.rdbuf();
			Text = Ss.str();
		}
		Looks L;
		std::string Why;
		Expect(L.Load(Text, Why), "looks: traffic.json read (" + Why + ")");
		int Kinds = 0, Sized = 0;
		for (size_t K = 0; K < size_t(EKind::Count); ++K)
		{
			if (!L.Has(EKind(K))) continue;
			++Kinds;
			double Longest = 0.0;
			for (const std::vector<int>& V : L.Kinds[K].Variants) Longest = std::max(Longest, L.LengthOf(V));
			const double Spec = SpecOf(EKind(K)).Length;
			std::printf("looks: %s %zu model(s), %zu liveries, %.2f m long as drawn, %.2f m as driven\n", KindName(EKind(K)), L.Kinds[K].Variants.size(),
				L.Kinds[K].Liveries.size(), Longest, Spec);
			Sized += std::fabs(Longest - Spec) < 0.6 ? 1 : 0;
		}
		Expect(Kinds >= 9 && Sized == Kinds, "looks: every stage 5 kind has a model, driven as long as it is drawn");
		// On a tight bend: the trailer hangs off the joint, and its wheels stay on the road.
		Stream T;
		T.Set.On = true;
		Rail Bend;
		for (double A = 0.0; A < 3.14159; A += 0.02)
		{
			RailPoint P;
			P.X = 30.0 * std::cos(A);
			P.Z = 30.0 * std::sin(A);
			P.Half = 3.5;
			Bend.Pts.push_back(P);
		}
		Bend.Measure(0.0);
		const int Id = T.AddRail(std::move(Bend)).Id;
		double WorstJoint = 0.0, WorstOff = 0.0;
		int Posed = 0;
		for (const EKind K : {EKind::Artic, EKind::Tractor, EKind::BusDouble, EKind::VanSmall})
			for (uint32_t Seed = 0; Seed < 6; ++Seed)
			{
				const uint32_t Vid = T.SpawnAt(K, Id, 45.0, Seed % 2 ? 1 : -1, 8.0);
				const Vehicle* V = T.Find(Vid);
				if (!V) continue;
				Looks::Pose P;
				if (!L.PoseOf(T, *V, T.ViewOf(*V), 10.0, P)) continue;
				++Posed;
				const Rail& R = *T.RailOf(Id);
				for (const Looks::WheelPose& W : P.Wheels)
				{
					const Looks::PartPose& Pp = P.Parts[size_t(W.Part)];
					// (the wheel's hub on the ground: x forward, y left of its part)
					const double Wx = Pp.X + std::cos(Pp.Yaw) * W.X + std::sin(Pp.Yaw) * W.Y, Wz = Pp.Z + std::sin(Pp.Yaw) * W.X - std::cos(Pp.Yaw) * W.Y;
					double S = 0.0, Left = 0.0;
					if (R.Project(Wx, Wz, 20.0, S, Left)) WorstOff = std::max(WorstOff, std::fabs(Left) - R.At(S).Half);
				}
				if (P.Parts.size() == 2)
				{
					const LookPart& A = L.Parts[size_t(P.Parts[0].Part)];
					const LookPart& B = L.Parts[size_t(P.Parts[1].Part)];
					const double Ax = P.Parts[0].X + std::cos(P.Parts[0].Yaw) * A.Joint, Az = P.Parts[0].Z + std::sin(P.Parts[0].Yaw) * A.Joint;
					const double Bx = P.Parts[1].X + std::cos(P.Parts[1].Yaw) * B.Joint, Bz = P.Parts[1].Z + std::sin(P.Parts[1].Yaw) * B.Joint;
					WorstJoint = std::max(WorstJoint, std::hypot(Ax - Bx, Az - Bz));
				}
				T.Remove(Vid);
			}
		std::printf("looks: %d posed on a 30 m bend: joints apart by %.3f m at most, wheels over the road's edge by %.2f m at most\n", Posed, WorstJoint, WorstOff);
		Expect(Posed >= 20 && WorstJoint < 0.01 && WorstOff < 0.3, "looks: trailers hang off their joints, every wheel on the road");
	}
	// --- [stage 7] a level crossing: traffic stands while it warns of a train ---
	{
		Stream T;
		T.SeedRng = 9;
		T.Set.On = true;
		Rail Road;
		for (double D = -1500.0; D <= 1500.0; D += 4.0)
		{
			RailPoint P;
			P.X = D;
			P.Half = 3.0;
			P.Limit = 22.0;
			Road.Pts.push_back(P);
		}
		Road.Measure(-1500.0);
		for (const int Dir : {1, -1})
		{
			RailStop St;
			St.Dir = Dir;
			St.Kind = EStop::Crossing;
			St.S = -Dir * 8.0;
			St.Junction = 4242;
			Road.Stops.push_back(St);
		}
		std::sort(Road.Stops.begin(), Road.Stops.end(), [](const RailStop& A, const RailStop& B) { return A.S < B.S; });
		const int Id = T.AddRail(std::move(Road)).Id;
		double Tm = 0.0;
		bool Shut = false;
		T.CrossingShut = [&Shut](uint32_t Key) { return Key == 4242 && Shut; };
		std::vector<Rider> Riders(1);
		Riders[0].Id = 1;
		Riders[0].X = 30.0;
		Riders[0].Z = 40.0;
		T.SetRiderRail(1, Id);
		int OnWhileShut = 0, Stood = 0, Made = 0;
		double Next = 0.0;
		std::vector<uint32_t> OnWhenShut;
		for (; Tm < 600.0; Tm += 1.0 / 30.0)
		{
			const bool Was = Shut;
			Shut = std::fmod(Tm, 120.0) > 60.0 && std::fmod(Tm, 120.0) < 100.0;
			if (Tm >= Next)
			{
				Next = Tm + 7.0;
				for (const int Dir : {1, -1}) Made += T.SpawnAt(EKind::Hatchback, Id, -Dir * 500.0, Dir) != 0;
			}
			T.Step(1.0 / 30.0, Riders);
			if (Shut && !Was)
			{
				// (those already too close to stop when it starts go over)
				OnWhenShut.clear();
				for (const Vehicle& V : T.Vehicles())
					if ((0.0 - V.S) * V.Dir > -20.0 && (0.0 - V.S) * V.Dir < V.V * V.V / (2.0 * 3.2 * 1.5) + 12.0) OnWhenShut.push_back(V.Id);
			}
			if (Shut)
				for (const Vehicle& V : T.Vehicles())
				{
					if (std::fabs(V.S) < 3.0 && std::find(OnWhenShut.begin(), OnWhenShut.end(), V.Id) == OnWhenShut.end()) ++OnWhileShut;
					if (V.V < 0.3 && std::fabs(V.S) < 40.0) ++Stood;
				}
		}
		std::printf("level crossing: %d made, %d vehicle-steps over the line while it warned, %d stood waiting\n", Made, OnWhileShut, Stood);
		Expect(Made > 60 && OnWhileShut == 0 && Stood > 0, "level crossing: traffic stands while it warns, and goes when it opens");
	}
	// --- [stage 7] a bus stop: buses pull in and stand a while (not at every stop), cars go by ---
	{
		Stream T;
		T.SeedRng = 11;
		T.Set.On = true;
		Rail Road;
		for (double D = -1500.0; D <= 1500.0; D += 4.0)
		{
			RailPoint P;
			P.X = D;
			P.Half = 3.5;
			P.Limit = 13.4;
			Road.Pts.push_back(P);
		}
		Road.Measure(-1500.0);
		for (const int Dir : {1, -1})
		{
			RailStop St;
			St.Dir = Dir;
			St.Kind = EStop::Bus;
			St.S = Dir * 4.0;
			Road.Stops.push_back(St);
		}
		std::sort(Road.Stops.begin(), Road.Stops.end(), [](const RailStop& A, const RailStop& B) { return A.S < B.S; });
		const int Id = T.AddRail(std::move(Road)).Id;
		std::vector<Rider> Riders(1);
		Riders[0].Id = 1;
		Riders[0].X = 30.0;
		Riders[0].Z = 40.0;
		T.SetRiderRail(1, Id);
		std::map<uint32_t, double> StoodFor;
		std::map<uint32_t, bool> IsBus, InToKerb, OutIndicated;
		double Next = 0.0;
		for (double Tm = 0.0; Tm < 900.0; Tm += 1.0 / 30.0)
		{
			if (Tm >= Next)
			{
				Next = Tm + 30.0;
				// (buses one way, cars the other: nothing held up behind a bus here)
				if (const uint32_t B = T.SpawnAt(EKind::BusSingle, Id, 500.0, -1)) IsBus[B] = true;
				if (const uint32_t C = T.SpawnAt(EKind::Hatchback, Id, -500.0, 1)) IsBus[C] = false;
			}
			T.Step(1.0 / 30.0, Riders);
			for (const Vehicle& V : T.Vehicles())
			{
				if (V.V < 0.3 && std::fabs(V.S) < 20.0)
				{
					StoodFor[V.Id] += 1.0 / 30.0;
					if (V.Shift < -0.3) InToKerb[V.Id] = true;
				}
				if (V.V > 2.0 && V.Ind == 1 && (V.S - 4.0 * V.Dir) * V.Dir > 0.0 && (V.S * V.Dir) < 30.0) OutIndicated[V.Id] = true;
			}
		}
		int Buses = 0, Called = 0, CarsStood = 0, BadDwell = 0, NotIn = 0, NoInd = 0;
		for (const auto& Kv : IsBus)
		{
			const double Stood = StoodFor.count(Kv.first) ? StoodFor[Kv.first] : 0.0;
			if (!Kv.second)
			{
				CarsStood += Stood > 0.0;
				continue;
			}
			++Buses;
			if (Stood <= 0.0) continue;
			++Called;
			BadDwell += Stood < 7.0 || Stood > 27.0;
			NotIn += !InToKerb[Kv.first];
			NoInd += !OutIndicated[Kv.first];
		}
		std::printf("bus stop: %d buses, %d called (%d stood too short or long, %d not in to the kerb, %d didn't indicate out), %d cars stood\n",
			Buses, Called, BadDwell, NotIn, NoInd, CarsStood);
		Expect(Buses >= 20 && Called > Buses / 3 && Called < Buses && BadDwell == 0 && NotIn == 0 && NoInd == 0 && CarsStood == 0,
			"bus stop: buses pull in and stand 8-25 s at most stops, indicate out, cars go by");
	}
	// --- [178] a bike stood in the road: traffic waits a moment, then goes round it when nothing is coming (some made far
	// off are let go by the stream unseen: those that come up all get by) ---
	{
		Stream T;
		T.SeedRng = 13;
		T.Set.On = true;
		Rail Road;
		for (double D = -1500.0; D <= 1500.0; D += 4.0)
		{
			RailPoint P;
			P.X = D;
			P.Half = 3.2;
			P.Limit = 26.8;
			Road.Pts.push_back(P);
		}
		Road.Measure(-1500.0);
		const int Id = T.AddRail(std::move(Road)).Id;
		std::vector<Rider> Riders(1);
		Riders[0].Id = 1;
		Riders[0].X = 0.0;
		Riders[0].Z = -1.4;   // (in the +x lane, keeping left: north of the middle)
		T.SetRiderRail(1, Id);
		int Past = 0, Made = 0, Hits = 0, Wrong = 0;
		double Next = 0.0, NextOn = 5.0, Closest = 1e9;
		std::vector<uint32_t> Counted;
		for (double Tm = 0.0; Tm < 600.0; Tm += 1.0 / 30.0)
		{
			if (Tm >= Next)
			{
				Next = Tm + 15.0;
				Made += T.SpawnAt(EKind::Hatchback, Id, -500.0, 1) != 0;
			}
			if (Tm >= NextOn)
			{
				NextOn = Tm + 40.0;
				T.SpawnAt(EKind::VanPanel, Id, 600.0, -1);
			}
			T.Step(1.0 / 30.0, Riders);
			std::vector<VehicleView> Seen;
			T.Views(Seen);
			for (const VehicleView& Vv : Seen)
			{
				const double Dx = std::fabs(Vv.X - Riders[0].X), Dz = std::fabs(Vv.Z - Riders[0].Z);
				const double Len = SpecOf(Vv.Kind).Length * 0.5, W = SpecOf(Vv.Kind).HalfWidth;
				if (Dx < Len + 1.1) Closest = std::min(Closest, Dz - W - 0.4);
				Hits += Dx < Len + 1.1 && Dz < W + 0.4;
			}
			for (const Vehicle& V : T.Vehicles())
				if (V.Dir == 1 && V.S > 40.0 && std::find(Counted.begin(), Counted.end(), V.Id) == Counted.end())
				{
					Counted.push_back(V.Id);
					++Past;
				}
			Wrong += T.Checks.Collisions + T.Checks.Overlaps;
		}
		int Queued = 0;
		for (const Vehicle& V : T.Vehicles()) Queued += V.Dir == 1 && V.S <= 40.0;
		std::printf("bike stood in the road: %d still coming up or waiting at the end\n", Queued);
		std::printf("bike stood in the road: %d cars made, %d went round it, %d steps touching it (closest %.2f m clear), %d crashes\n", Made, Past, Hits, Closest, Wrong);
		Expect(Made > 20 && Past >= 20 && Queued <= 4 && Hits == 0 && Closest > 0.5 && Wrong == 0, "bike stood in the road: traffic goes round it, wide, when clear");
	}
	// --- [178] the cars' paints: Britain's mix, plenty of colour, the same car always the same colour ---
	{
		std::map<std::string, int> Seen;
		int Dull = 0;
		for (uint32_t Id = 1; Id <= 4000; ++Id)
		{
			float Rgb[3];
			const std::string Name = CarPaint(Id * 7919u, Rgb);
			++Seen[Name];
			Dull += Name.find("grey") != std::string::npos || Name == "black" || Name == "silver" || Name.find("white") != std::string::npos;
		}
		float A[3], B[3];
		CarPaint(12345u, A);
		CarPaint(12345u, B);
		std::printf("car paints: %zu colours over 4000 cars, %.0f%% grey, black, white or silver\n", Seen.size(), 100.0 * Dull / 4000.0);
		Expect(Seen.size() >= 15 && Dull < 4000 * 0.6 && A[0] == B[0] && A[1] == B[1] && A[2] == B[2], "car paints: many colours, not mostly grey, the same each time");
	}
	// --- [178] the robot rider hangs back behind traffic in its path, stops short of one stood, ignores the oncoming ---
	{
		std::vector<VehicleView> Shown(3);
		Shown[0].Kind = EKind::Hatchback;   // stood in its path 40 m ahead
		Shown[0].X = 40.0;
		Shown[1].Kind = EKind::LorryRigid;  // coming the other way in the other lane... and one in its path
		Shown[1].X = 30.0;
		Shown[1].Z = -3.0;
		Shown[1].Yaw = 3.14159;
		Shown[1].V = 20.0;
		Shown[2].Kind = EKind::Saloon;      // going its way 80 m ahead at 10 m/s
		Shown[2].X = 80.0;
		Shown[2].V = 10.0;
		const double Stood = RiderHoldFor(Shown, 0.0, 0.0, 1.0, 0.0, 16.0);
		Shown[0].X = -40.0;                  // (behind it now)
		const double Behind = RiderHoldFor(Shown, 0.0, 0.0, 1.0, 0.0, 16.0);
		Shown[2].X = 20.0;
		const double Close = RiderHoldFor(Shown, 0.0, 0.0, 1.0, 0.0, 16.0);
		std::printf("robot rider and traffic: %.1f m/s with one stood 40 m ahead, %.1f with one going at 10 m/s 80 m ahead, %.1f 20 m behind it\n", Stood, Behind, Close);
		Expect(Stood < 14.0 && Stood > 5.0 && Behind > 16.0 && Close < 11.0 && Close > 5.0,
			"robot rider: brakes for one stood in its path, follows one going its way, not the oncoming");
	}
	std::printf("%s (%d failed)\n", Fails ? "FAILED" : "ALL PASSED", Fails);
	return Fails ? 1 : 0;
}
