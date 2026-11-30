// [AI traffic] The traffic's core (Source/TorqueShedProto/Traffic/TrafficCore.h) on made-up roads: a winding B road
// with a village on it, a single-track lane and a one-way street, ridden by one or two riders. Checks that no vehicle
// ever leaves its lane, overlaps another, turns up or goes in view, or goes the wrong way; that drivers keep a gap
// behind a rider, slow for bends, spread round the limit (some over it, more at the top of the speed slider); that the
// amount slider, the hour, the cap and the switches do what they say; that a brain drives a biker; and that a client
// fed the host's snapshots shows the same vehicles in the same places.
#include "TrafficCore.h"

#include <cmath>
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
		Run(R, 300.0);
		bool Heavy = false;
		for (const Vehicle& V : R.T.Vehicles()) Heavy = Heavy || (SpecOf(V.Kind).Heavy && V.Kind != EKind::Tractor);
		Expect(!Heavy, "single track: no lorries or coaches");
		Expect(R.T.Checks.OffLane == 0, "single track: none off the road");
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
	std::printf("%s (%d failed)\n", Fails ? "FAILED" : "ALL PASSED", Fails);
	return Fails ? 1 : 0;
}
