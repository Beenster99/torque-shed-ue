// [AI traffic, stage 5] The stage 5 vehicles' models and poses (TrafficLooks.h).
#include "TrafficLooks.h"

#include "Fit/FitJson.h"

#include <algorithm>
#include <cmath>

namespace TorqueTraffic
{
// (named, not anonymous: Unreal's unity builds put several .cpp files in one)
namespace LooksBits
{
using TorqueFit::Json;

double Num(const Json& J, size_t I) { return I < J.A.size() && J.A[I].IsNumber() ? J.A[I].N : 0.0; }

// A number from an id and a salt, 0 to 1 (the same on every machine).
double Pick(uint32_t Id, uint32_t Salt)
{
	uint32_t H = Id * 2654435761u ^ Salt * 40503u;
	H ^= H >> 15;
	H *= 0x2c1b3c6du;
	H ^= H >> 12;
	H *= 0x297a2d39u;
	H ^= H >> 15;
	return double(H & 0xffffffu) / double(0x1000000);
}
} // namespace LooksBits
using namespace LooksBits;

bool Looks::Load(const std::string& JsonText, std::string& Why)
{
	Json Root;
	std::string Error;
	if (!Json::Parse(JsonText, Root, &Error) || !Root.IsObject())
	{
		Why = "traffic.json unreadable: " + Error;
		return false;
	}
	ContentPath = Root.Str("content_path", "/Game/RideUK/Traffic");
	Parts.clear();
	Wheels.clear();
	for (KindLook& K : Kinds) K = KindLook();
	std::vector<std::string> WheelIds, PartIds;
	if (const Json* Ws = Root.Get("wheels"))
		for (const auto& Kv : Ws->O)
		{
			LookWheelDef D;
			D.Mesh = Kv.second.Str("mesh");
			D.R = std::max(0.1, Kv.second.Num("r", 0.5));
			WheelIds.push_back(Kv.first);
			Wheels.push_back(D);
		}
	if (const Json* Ms = Root.Get("models"))
		for (const auto& Kv : Ms->O)
		{
			const Json& M = Kv.second;
			LookPart P;
			P.Mesh = M.Str("mesh");
			if (const Json* Box = M.Get("box"))
			{
				if (const Json* Lo = Box->Get("min")) P.MinX = Num(*Lo, 0);
				if (const Json* Hi = Box->Get("max")) P.MaxX = Num(*Hi, 0);
			}
			P.HalfWidth = M.Num("width", 2.0) * 0.5;
			P.Height = M.Num("height", 2.0);
			if (M.Get("kingpin_x")) P.Joint = M.Num("kingpin_x");
			else if (M.Get("hitch_x")) P.Joint = M.Num("hitch_x");
			if (const Json* Wl = M.Get("wheels"))
				for (const Json& W : Wl->A)
				{
					LookWheel Lw;
					Lw.X = W.Num("x");
					Lw.Y = W.Num("y");
					Lw.Z = W.Num("z");
					Lw.Steer = W.Flag("steer");
					const std::string Id = W.Str("wheel");
					const auto It = std::find(WheelIds.begin(), WheelIds.end(), Id);
					if (It == WheelIds.end()) continue;
					Lw.Wheel = int(It - WheelIds.begin());
					P.Wheels.push_back(Lw);
				}
			PartIds.push_back(Kv.first);
			Parts.push_back(P);
		}
	if (const Json* Names = Root.Get("names"))
		if (const Json* D = Names->Get("destinations")) Destinations = int(D->Size());
	int Made = 0;
	if (const Json* Ks = Root.Get("kinds"))
		for (const auto& Kv : Ks->O)
		{
			EKind Kind;
			if (!KindFromName(Kv.first, Kind)) continue;
			KindLook& L = Kinds[size_t(Kind)];
			if (const Json* Vs = Kv.second.Get("models"))
				for (const Json& V : Vs->A)
				{
					std::vector<int> Variant;
					if (const Json* Ps = V.Get("parts"))
						for (const Json& P : Ps->A)
						{
							const auto It = std::find(PartIds.begin(), PartIds.end(), P.S);
							if (It != PartIds.end()) Variant.push_back(int(It - PartIds.begin()));
						}
					// (a joined one: each part after the first needs a joint, and so does the one it hangs off)
					bool Ok = !Variant.empty();
					for (size_t I = 1; I < Variant.size(); ++I)
						Ok = Ok && !std::isnan(Parts[size_t(Variant[I])].Joint) && !std::isnan(Parts[size_t(Variant[I - 1])].Joint);
					if (Ok && Variant.size() <= 2) L.Variants.push_back(Variant);
				}
			if (const Json* Lv = Kv.second.Get("liveries"))
				for (const Json& J : Lv->A)
				{
					Livery Li;
					for (int C = 0; C < 3; ++C)
					{
						if (const Json* A = J.Get("a")) Li.A[C] = float(Num(*A, size_t(C)));
						if (const Json* B = J.Get("b")) Li.B[C] = float(Num(*B, size_t(C)));
					}
					Li.Operator = int(J.Num("operator", -1.0));
					Li.Weight = std::max(0.0, J.Num("weight", 1.0));
					L.WeightSum += Li.Weight;
					L.Liveries.push_back(Li);
				}
			Made += L.Variants.empty() ? 0 : 1;
		}
	if (Made == 0)
	{
		Why = "traffic.json has no kinds with models";
		return false;
	}
	return true;
}

const std::vector<int>* Looks::VariantOf(EKind K, uint32_t Id) const
{
	const KindLook& L = Kinds[size_t(K)];
	if (L.Variants.empty()) return nullptr;
	return &L.Variants[std::min(L.Variants.size() - 1, size_t(Pick(Id, 1) * double(L.Variants.size())))];
}

const Livery* Looks::LiveryOf(EKind K, uint32_t Id) const
{
	const KindLook& L = Kinds[size_t(K)];
	if (L.Liveries.empty()) return nullptr;
	double At = Pick(Id, 2) * L.WeightSum;
	for (const Livery& Li : L.Liveries)
	{
		At -= Li.Weight;
		if (At < 0.0) return &Li;
	}
	return &L.Liveries.back();
}

float Looks::NameCode(EKind K, uint32_t Id) const
{
	const Livery* Li = LiveryOf(K, Id);
	if (!Li || Li->Operator < 0) return -1.0f;
	const bool Bus = K == EKind::BusSingle || K == EKind::BusDouble;
	const int Dest = Bus && Destinations > 0 ? std::min(Destinations - 1, int(Pick(Id, 3) * Destinations)) : 0;
	return float(Li->Operator) + float(Dest) / 10.0f;
}

double Looks::LengthOf(const std::vector<int>& Variant, double* MidX) const
{
	if (Variant.empty()) return 0.0;
	const LookPart& First = Parts[size_t(Variant[0])];
	const double Front = First.MaxX;
	double Rear = First.MinX;
	if (Variant.size() == 2)
	{
		const LookPart& Trailer = Parts[size_t(Variant[1])];
		Rear = First.Joint - Trailer.Joint + Trailer.MinX;
	}
	if (MidX) *MidX = (Front + Rear) * 0.5;
	return Front - Rear;
}

bool Looks::PoseOf(const Stream& S, const Vehicle& V, const VehicleView& View, double Rolled, Pose& Out) const
{
	Out.Parts.clear();
	Out.Wheels.clear();
	const std::vector<int>* Variant = VariantOf(V.Kind, V.Id);
	const Rail* R = S.RailOf(V.Rail);
	if (!Variant || !R || !R->Valid()) return false;
	// Its place across the road (its lane, its shift) as its view has it, kept along its length.
	const Rail::Sample Mid = R->At(V.S);
	const double Right = (View.X - Mid.X) * -Mid.Fz + (View.Z - Mid.Z) * Mid.Fx;
	struct Spot { double X, Y, Z; };
	auto On = [&](double At) {
		const Rail::Sample A = R->At(At);
		return Spot{A.X - A.Fz * Right, A.Y, A.Z + A.Fx * Right};
	};
	// A rigid part with its axles on the road: its origin at S0 along the rail, its front and rear axles x Fa and Ra.
	auto Rigid = [&](const LookPart& P, double S0, PartPose& Pp) {
		double Fa = 0.0, Ra = 0.0;
		for (const LookWheel& W : P.Wheels)
		{
			Fa = std::max(Fa, W.X);
			Ra = std::min(Ra, W.X);
		}
		if (Fa - Ra < 0.5)
		{
			Fa = P.MaxX * 0.6;
			Ra = P.MinX * 0.6;
		}
		const Spot F = On(S0 + V.Dir * Fa), B = On(S0 + V.Dir * Ra);
		const double Hx = F.X - B.X, Hz = F.Z - B.Z, L = std::max(std::hypot(Hx, Hz), 1e-6);
		Pp.Yaw = std::atan2(Hz, Hx);
		Pp.X = B.X - Hx / L * Ra;
		Pp.Z = B.Z - Hz / L * Ra;
		Pp.Y = (F.Y * -Ra + B.Y * Fa) / std::max(Fa - Ra, 1e-6);
	};
	double MidX = 0.0;
	LengthOf(*Variant, &MidX);
	const LookPart& First = Parts[size_t((*Variant)[0])];
	PartPose Head;
	Head.Part = (*Variant)[0];
	const double S0 = V.S - V.Dir * MidX;
	Rigid(First, S0, Head);
	Out.Parts.push_back(Head);
	if (Variant->size() == 2)
	{
		// The trailer: hung from the joint, its axles drawn along the road behind (it cuts the corner, as one does).
		const LookPart& Trailer = Parts[size_t((*Variant)[1])];
		const double Jx = Head.X + std::cos(Head.Yaw) * First.Joint, Jz = Head.Z + std::sin(Head.Yaw) * First.Joint;
		double Axle = 0.0;
		for (const LookWheel& W : Trailer.Wheels) Axle += W.X;
		Axle = Trailer.Wheels.empty() ? Trailer.MinX * 0.5 : Axle / double(Trailer.Wheels.size());
		const double Reach = std::max(1.0, Trailer.Joint - Axle);
		double Sa = S0 + V.Dir * (First.Joint - Reach);
		Spot A = On(Sa);
		for (int It = 0; It < 4; ++It)
		{
			const double D = std::hypot(A.X - Jx, A.Z - Jz);
			Sa -= V.Dir * (Reach - D);
			A = On(Sa);
		}
		const double Hx = Jx - A.X, Hz = Jz - A.Z, L = std::max(std::hypot(Hx, Hz), 1e-6);
		PartPose Tail;
		Tail.Part = (*Variant)[1];
		Tail.Yaw = std::atan2(Hz, Hx);
		Tail.X = Jx - Hx / L * Trailer.Joint;
		Tail.Z = Jz - Hz / L * Trailer.Joint;
		const double Jy = On(S0 + V.Dir * First.Joint).Y;
		Tail.Y = (Jy * -Axle + A.Y * Trailer.Joint) / std::max(Trailer.Joint - Axle, 1e-6);
		Out.Parts.push_back(Tail);
	}
	for (size_t Pi = 0; Pi < Out.Parts.size(); ++Pi)
		for (const LookWheel& W : Parts[size_t(Out.Parts[Pi].Part)].Wheels)
		{
			WheelPose Wp;
			Wp.Part = int(Pi);
			Wp.Wheel = W.Wheel;
			Wp.X = W.X;
			Wp.Y = W.Y;
			Wp.Z = W.Z;
			Wp.Steer = W.Steer ? View.Steer : 0.0;
			Wp.Spin = Rolled / Wheels[size_t(W.Wheel)].R;
			Wp.Flip = W.Y < 0.0;
			Out.Wheels.push_back(Wp);
		}
	return true;
}
} // namespace TorqueTraffic
