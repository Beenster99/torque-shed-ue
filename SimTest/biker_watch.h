// [AI traffic, stage 6] A watch kept on the AI bikers as the stream rides them (biker_test, world_ride's traffic run).
// beenster, build 177: "I saw two bikes but they were conjoined and static, revving high". So, every step:
//   - conjoined: a biker drawn over another biker (middles under 1.8 m apart along and 0.7 m across) or inside a car, van or lorry's
//     outline (its length, its width plus 0.1 m: the bike's middle a third of a metre into it), for more than half a second;
//   - frozen: a biker whose speed says it's going (over 3 m/s: its engine revving) but whose drawing hasn't moved
//     a third of that for a second;
//   - stuck: a biker stood still for over 90 s.
// Report prints them (the first few in full) and returns how many kinds failed.
#pragma once

#include "TrafficCore.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

struct BikerWatch
{
	int Conjoined = 0, Frozen = 0, Stuck = 0, Printed = 0;
	double WorstTogether = 0.0, WorstStood = 0.0;
	std::map<uint64_t, double> Together;
	std::map<uint32_t, double> Stood, Still;
	std::map<uint32_t, std::pair<double, double>> Last;
	std::vector<TorqueTraffic::VehicleView> Views;

	const TorqueTraffic::Stream* On = nullptr;
	void Note(const char* What, double Tm, const TorqueTraffic::VehicleView& A, const TorqueTraffic::VehicleView* B, double D)
	{
		if (++Printed > 10) return;
		if (std::getenv("BIKER_DEBUG") && On)
			for (const TorqueTraffic::VehicleView* W : {&A, B})
				if (const TorqueTraffic::Vehicle* V = W ? On->Find(W->Id) : nullptr)
				{
					const TorqueTraffic::Rail* Rl = On->RailOf(V->Rail);
					const TorqueTraffic::Rail::Sample At = Rl ? Rl->At(V->S) : TorqueTraffic::Rail::Sample();
					std::printf("bikers:     %u rail %d S %.1f dir %d v %.1f shift %.2f out %d held %.1f pend %u (road half %.2f, one way %d, drawn at %.2f, %.2f)\n", V->Id, V->Rail, V->S, V->Dir, V->V,
						V->Shift, V->Out ? 1 : 0, V->HeldT, V->Pending, At.Half, int(At.OneWay), W->X, W->Z);
					if (Rl)
						for (double Off = -8.0; Off <= 8.0; Off += 4.0)
						{
							const TorqueTraffic::Rail::Sample P = Rl->At(V->S + Off);
							std::printf("bikers:       rail at S%+.0f: (%.2f, %.2f) heading (%.2f, %.2f) half %.2f junction %d\n", Off, P.X, P.Z, P.Fx, P.Fz, P.Half, int(P.Junction));
						}
				}
		if (B)
			std::printf("bikers:   %s at %.0f s: biker %u (v %.1f) and %s %u (v %.1f), %.2f m apart, at (%.0f, %.0f)\n", What, Tm, A.Id, A.V,
				TorqueTraffic::KindName(B->Kind), B->Id, B->V, D, A.X, A.Z);
		else
			std::printf("bikers:   %s at %.0f s: biker %u (v %.1f) at (%.0f, %.0f)\n", What, Tm, A.Id, A.V, A.X, A.Z);
	}

	void Look(const TorqueTraffic::Stream& T, double Dt, double Tm)
	{
		using namespace TorqueTraffic;
		On = &T;
		Views.clear();
		T.Views(Views);
		std::map<uint64_t, double> Now;
		for (size_t I = 0; I < Views.size(); ++I)
		{
			const VehicleView& A = Views[I];
			if (A.Kind != EKind::Biker) continue;
			for (size_t J = 0; J < Views.size(); ++J)
			{
				const VehicleView& B = Views[J];
				if (J == I || (B.Kind == EKind::Biker && J < I)) continue;
				double D = std::hypot(A.X - B.X, A.Z - B.Z);
				bool Inside = false;
				if (std::fabs(A.Y - B.Y) > 3.0) continue;   // (over or under a bridge)
				if (B.Kind == EKind::Biker)
				{
					// (one bike over the other: along within most of a bike's length and across within a bike's width)
					const double Dx = A.X - B.X, Dz = A.Z - B.Z, C = std::cos(B.Yaw), S = std::sin(B.Yaw);
					Inside = std::fabs(Dx * C + Dz * S) < 1.8 && std::fabs(-Dx * S + Dz * C) < 0.7;
				}
				else
				{
					// (in the other's own frame: along its heading and across it)
					const double Dx = A.X - B.X, Dz = A.Z - B.Z, C = std::cos(B.Yaw), S = std::sin(B.Yaw);
					const double Along = Dx * C + Dz * S, Across = -Dx * S + Dz * C;
					Inside = std::fabs(Along) < SpecOf(B.Kind).Length * 0.5 && std::fabs(Across) < SpecOf(B.Kind).HalfWidth + 0.1;
				}
				if (!Inside) continue;
				const uint64_t K = (uint64_t(A.Id) << 32) | B.Id;
				const double Was = Together.count(K) ? Together[K] : 0.0;
				Now[K] = Was + Dt;
				WorstTogether = std::max(WorstTogether, Was + Dt);
				if (Was <= 0.5 && Was + Dt > 0.5)
				{
					++Conjoined;
					Note("CONJOINED", Tm, A, &B, D);
				}
			}
			if (A.V < 0.3)
			{
				Stood[A.Id] += Dt;
				WorstStood = std::max(WorstStood, Stood[A.Id]);
				if (Stood[A.Id] > 90.0 && Stood[A.Id] - Dt <= 90.0)
				{
					++Stuck;
					Note("STUCK", Tm, A, nullptr, 0.0);
				}
			}
			else
				Stood[A.Id] = 0.0;
			auto L = Last.find(A.Id);
			if (L != Last.end() && A.V > 3.0 && std::hypot(A.X - L->second.first, A.Z - L->second.second) < A.V * Dt / 3.0)
			{
				Still[A.Id] += Dt;
				if (Still[A.Id] > 1.0 && Still[A.Id] - Dt <= 1.0)
				{
					++Frozen;
					Note("FROZEN (revving, not moving)", Tm, A, nullptr, 0.0);
				}
			}
			else
				Still[A.Id] = 0.0;
			Last[A.Id] = {A.X, A.Z};
		}
		Together.swap(Now);
	}

	int Report(const TorqueTraffic::Stream& T) const
	{
		(void)T;
		std::printf("bikers: %zu bikers watched; conjoined %d (longest inside another %.1f s), frozen while revving %d, stuck %d (longest stood %.0f s)\n",
			Last.size(), Conjoined, WorstTogether, Frozen, Stuck, WorstStood);
		return (Conjoined > 0) + (Frozen > 0) + (Stuck > 0);
	}
};
