#include "EngineSynth.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>

namespace TorqueEngine
{
namespace
{
constexpr double Pi = 3.14159265358979323846;
constexpr double Tau = 2.0 * Pi;
constexpr double LoopSeconds = 0.6;
constexpr int Warmup = 2400;
constexpr int WarmupTwoStroke = 9600;
constexpr double BucketStep = 1.13;
constexpr double SoundSpeedHot = 520.0;
constexpr double SoundSpeedAir = 343.0;
constexpr double PortDegrees = 180.0;
constexpr double PortShare = 0.5;
constexpr double TwoStrokeCrackle = 0.3;
constexpr double RingGain = 6.0;
constexpr double ValveTick = 0.02;

struct FVoiceDef
{
	double Hdr, Hdr2, Open, Sharp;
	double F1[3], F2[3];
	double Body, Intake, Runner, Airbox, Howl[2], RaspHz, Imbalance, Tail;
};
const FVoiceDef& VoiceOf(const std::string& Layout)
{
	static const std::map<std::string, FVoiceDef> Voices = {
		{"single", {0.95, 1.0, 240.0, 0.45, {380.0, 2.0, 0.5}, {1100.0, 3.0, 0.2}, 85.0, 0.5, 0.32, 140.0, {700.0, 3.0}, 1500.0, 0.0, 0.6}},
		{"twin", {0.85, 1.0, 235.0, 0.55, {480.0, 2.0, 0.45}, {1300.0, 3.0, 0.2}, 90.0, 0.45, 0.3, 150.0, {750.0, 3.0}, 1600.0, 0.06, 0.55}},
		{"parallel", {0.8, 1.0, 235.0, 0.5, {520.0, 2.0, 0.45}, {1450.0, 3.0, 0.25}, 85.0, 0.5, 0.28, 155.0, {820.0, 3.0}, 1700.0, 0.08, 0.55}},
		{"vtwin", {0.95, 0.7, 245.0, 0.42, {340.0, 1.8, 0.6}, {950.0, 3.0, 0.2}, 72.0, 0.5, 0.3, 130.0, {680.0, 3.0}, 1400.0, 0.12, 0.6}},
		{"boxer", {0.85, 1.07, 235.0, 0.55, {600.0, 2.5, 0.5}, {1500.0, 3.0, 0.2}, 95.0, 0.5, 0.3, 160.0, {900.0, 3.0}, 1700.0, 0.14, 0.5}},
		{"triple", {0.7, 1.0, 230.0, 0.5, {900.0, 2.5, 0.45}, {2100.0, 3.0, 0.3}, 100.0, 1.0, 0.24, 190.0, {1150.0, 3.5}, 2200.0, 0.18, 0.5}},
		// (voiced against beenster's own recordings of two fours, a 636 and a 1,084: their weight's in the firing note
		// and its next two or three harmonics, up to 1,400 Hz, with little hiss over 3 kHz)
		{"inline", {0.5, 1.0, 225.0, 0.55, {560.0, 1.1, 0.6}, {1700.0, 1.8, 0.12}, 110.0, 0.75, 0.2, 210.0, {700.0, 1.6}, 1700.0, 0.07, 0.45}},
		{"2stroke", {0.0, 1.0, 190.0, 0.3, {2100.0, 3.0, 0.5}, {3400.0, 4.0, 0.35}, 120.0, 0.35, 0.18, 220.0, {1300.0, 3.0}, 3000.0, 0.05, 0.4}},
	};
	auto It = Voices.find(Layout);
	return It != Voices.end() ? It->second : Voices.at("parallel");
}

struct FExhaustDef
{
	double Lp, Body, Rasp, Ring, Gain, Pops;
};
bool HasExhaust(const std::string& Style)
{
	return Style == "stock" || Style == "slip" || Style == "full" || Style == "race" || Style == "straight";
}
const FExhaustDef& ExhaustOf(const std::string& Style)
{
	static const std::map<std::string, FExhaustDef> Styles = {
		{"stock", {1400.0, 0.9, 0.06, 0.25, 0.55, 0.25}},
		{"slip", {2400.0, 0.6, 0.16, 0.35, 0.75, 0.9}},
		{"full", {3300.0, 0.5, 0.24, 0.4, 0.9, 1.3}},
		{"race", {5000.0, 0.35, 0.36, 0.45, 1.05, 2.0}},
		{"straight", {8500.0, 0.2, 0.55, 0.55, 1.2, 2.8}},
	};
	auto It = Styles.find(Style);
	return It != Styles.end() ? It->second : Styles.at("slip");
}

double Clamp(double V, double A, double B) { return std::min(std::max(V, A), B); }
double Clamp01(double V) { return Clamp(V, 0.0, 1.0); }
double Lerp(double A, double B, double T) { return A + (B - A) * T; }
double SmoothStep(double A, double B, double X)
{
	if (A == B) return X < A ? 0.0 : 1.0;
	const double T = Clamp01((X - A) / (B - A));
	return T * T * (3.0 - 2.0 * T);
}
int CeilI(double V) { return (int)std::ceil(V); }
int RoundI(double V) { return (int)std::lround(V); }
int PosMod(int A, int N) { const int M = A % N; return M < 0 ? M + N : M; }
double FPosMod(double A, double N) { const double M = std::fmod(A, N); return M < 0.0 ? M + N : M; }

// FNV-1a: the same seed for the same recipe on every platform (the game and SimTest agree).
uint32_t Hash(const std::string& S)
{
	uint32_t H = 2166136261u;
	for (unsigned char C : S) { H ^= C; H *= 16777619u; }
	return H;
}

// Godot's RandomNumberGenerator calls, on a Mersenne Twister.
struct FRng
{
	std::mt19937 G;
	explicit FRng(uint32_t Seed) : G(Seed) {}
	double Randf() { return std::uniform_real_distribution<double>(0.0, 1.0)(G); }
	double Range(double A, double B) { return A + (B - A) * Randf(); }
	double Gauss(double Mean, double Sd) { return std::normal_distribution<double>(Mean, Sd)(G); }
	int IRange(int A, int B) { return std::uniform_int_distribution<int>(A, B)(G); }
	uint32_t Randi() { return G(); }
};

// A two-pole resonator's coefficients {b0, a1, a2} at Hz with quality Q; peak gain about 1.
struct FRes
{
	double B0, A1, A2;
};
FRes Res(double Hz, double Q)
{
	const double F = std::min(Hz, Rate * 0.45);
	const double Bw = F / std::max(Q, 0.3);
	const double R = std::exp(-Pi * Bw / Rate);
	return {(1.0 - R * R) * 0.5, 2.0 * R * std::cos(Tau * F / Rate), R * R};
}

struct FFiring
{
	double T = 0.0, A = 1.0;
	int Group = 0, Cyl = 0;
	double CrackW = 0.0;   // > 0: a crackle, its pulse this much shorter
};

struct FLoopInfo
{
	double Rpm;
	int N, Cycles;
};
FLoopInfo LoopInfo(const FSpec& S, double Rpm)
{
	const double CycleS = 60.0 / Rpm * CycleDegrees(S) / 360.0;
	const int Cycles = std::max(CeilI(LoopSeconds / CycleS), 2);
	const int N = RoundI(Cycles * CycleS * Rate);
	const double Exact = Cycles * CycleDegrees(S) / 360.0 * 60.0 * Rate / N;
	return {Exact, N, Cycles};
}

double PipeOn(const FSpec& S, double Rpm)
{
	return SmoothStep(S.Peak * 0.7, S.Peak * 0.95, Rpm) * (1.0 - 0.5 * SmoothStep(S.Peak * 1.12, S.Peak * 1.4, Rpm));
}

std::vector<FFiring> CycleEvents(const FSpec& S, const FLoopInfo& Info, bool bOn, FRng& Rng)
{
	const auto Fires = FiringEvents(S);
	const double CycleLen = (double)Info.N / Info.Cycles;
	const double Imbalance = VoiceOf(S.Layout).Imbalance;
	const double Rpm = Info.Rpm;
	const bool bTwo = IsTwoStroke(S);
	double Skip = S.Misfire * (bOn ? 0.5 : 1.0);
	double Crackle = 0.0;
	if (!bOn)
	{
		Skip += 0.08;
		if (bTwo)
		{
			Skip += 0.3 * Clamp01(1.0 - (Rpm - S.Idle) / (S.Peak * 0.5));
			Crackle = TwoStrokeCrackle * Clamp01((Rpm - S.Idle * 1.5) / (S.Peak * 0.5));
		}
	}
	else if (bTwo)
	{
		Skip += 0.08 * Clamp01(1.0 - Rpm / (S.Peak * 0.6));
	}
	double Jitter = 0.004 + (bTwo ? 0.02 * Clamp01(1.0 - (Rpm - S.Idle) / 2000.0) : 0.0);
	if (S.Crank == "45v") Jitter += 0.008 * Clamp01(1.0 - (Rpm - S.Idle) / 1500.0);
	std::vector<FFiring> Out;
	for (int C = 0; C < Info.Cycles; ++C)
	{
		for (int I = 0; I < (int)Fires.size(); ++I)
		{
			if (Rng.Randf() < Skip) continue;
			double A = 1.0 + Imbalance * (I == 0 ? 0.9 : (I == 1 ? -0.6 : 0.3));
			A *= bOn ? (1.0 + Rng.Gauss(0.0, 0.07)) : Rng.Range(0.35, 1.3);
			const double T = (C + Fires[I].first / CycleDegrees(S)) * CycleLen + Rng.Gauss(0.0, Jitter) * CycleLen;
			FFiring E;
			E.T = T;
			E.A = A;
			E.Group = Fires[I].second;
			E.Cyl = I;
			Out.push_back(E);
		}
		if (Crackle > 0.0 && Rng.Randf() < Crackle)
		{
			FFiring E;
			E.T = (C + Rng.Randf()) * CycleLen;
			E.A = Rng.Range(2.0, 4.0);
			E.Group = Rng.IRange(0, (int)Fires.size() - 1);
			E.Cyl = -1;
			E.CrackW = Rng.Range(0.08, 0.2);
			Out.push_back(E);
		}
	}
	return Out;
}

// The exhaust side: pulses down the headers, into the collector and silencer, out of the tail pipe.
std::vector<float> ExhaustSide(const FSpec& S, double Rpm, double LoadIn, const std::vector<FFiring>& Events, int N, int Warm,
	FRng& Rng, double Bright = 0.0)
{
	const FVoiceDef& Vo = VoiceOf(S.Layout);
	const FExhaustDef& Style = ExhaustOf(S.Exhaust);
	const bool bTwo = IsTwoStroke(S);
	const double PerCyl = S.Cc / S.Cylinders;
	const double DegSamples = 60.0 / Rpm / 360.0 * Rate;
	const double Tp = std::max(Vo.Open * 0.32 * DegSamples, 4.0);
	double Sharp = Vo.Sharp * (LoadIn > 0.5 ? 1.0 : 1.9);
	double Amp = std::pow(PerCyl / 250.0, 0.35) * (LoadIn > 0.5 ? 1.0 : 0.32);
	double Pipe = 0.0, Low = 0.0;
	if (bTwo)
	{
		Pipe = LoadIn > 0.5 ? PipeOn(S, Rpm) : 0.0;
		const double Power = LoadIn > 0.5 ? 0.5 + 0.85 * Pipe : 0.6;
		Sharp *= Lerp(1.0, 0.6, Pipe);
		Amp *= Power;
		Low = Clamp01(1.0 - (Rpm - S.Idle) / (S.Peak * 0.45));
	}
	std::vector<float> RingX;
	double Ding = 0.0;
	if (bTwo)
	{
		Ding = (LoadIn > 0.5 ? 0.45 : 1.0) * Low;
		if (Ding > 0.01) RingX.assign(N, 0.0f);
	}
	int Groups = 1;
	for (const FFiring& E : Events) Groups = std::max(Groups, E.Group + 1);
	const int Total = N + Warm;
	std::vector<float> Coll(Total, 0.0f), Env(N, 0.0f);
	const double Att = 0.5 + Sharp;
	const double Xpk = Att / (Att + 3.0);
	const double Norm = 1.0 / (std::pow(Xpk, Att) * std::pow(1.0 - Xpk, 3.0));
	for (int G = 0; G < Groups; ++G)
	{
		std::vector<float> Ex(N, 0.0f);
		for (const FFiring& E : Events)
		{
			if (E.Group != G) continue;
			const double T0 = E.T;
			const double A = E.A * Amp;
			const bool bCrack = E.CrackW > 0.0;
			const double Wid = bCrack ? std::max(Tp * E.CrackW, 3.0) : Tp;
			for (int Sx = CeilI(T0), End = CeilI(T0 + Wid); Sx < End; ++Sx)
			{
				const double X = (Sx - T0) / Wid;
				Ex[PosMod(Sx, N)] += (float)(A * Norm * std::pow(X, Att) * std::pow(1.0 - X, 3.0));
			}
			if (bTwo && !bCrack)
			{
				// The port open for half a turn: a broad slug of gas behind the spike.
				const double Pw = PortDegrees * DegSamples;
				const double Edge = std::max(20.0 * DegSamples, 3.0);
				const double Pa = A * PortShare;
				for (int Sx = CeilI(T0), End = CeilI(T0 + Pw); Sx < End; ++Sx)
				{
					const double U = Sx - T0;
					const double K = Clamp01(std::min(U, Pw - U) / Edge);
					Ex[PosMod(Sx, N)] += (float)(Pa * K * K * (3.0 - 2.0 * K));
				}
			}
			if (Ding > 0.01 && !bCrack) RingX[PosMod(CeilI(T0), N)] += (float)(A * Ding);
			// Blowdown turbulence: a burst of rasp at each pulse's front.
			const double TauS = std::max(Wid * 0.12, 8.0);
			const double Decay = std::exp(-1.0 / TauS);
			double K = 1.0;
			const int S0 = CeilI(T0);
			for (int J = 0, Len = (int)(TauS * 5.0); J < Len; ++J)
			{
				Env[PosMod(S0 + J, N)] += (float)(A * K);
				K *= Decay;
			}
		}
		double Length = Vo.Hdr * (G == 1 ? Vo.Hdr2 : 1.0);
		double Fb = -0.55;
		if (bTwo)
		{
			Length = SoundSpeedHot * 60.0 / S.Peak * 0.5 * (1.0 + 0.025 * G);
			Fb = 0.64 + 0.2 * Pipe;
		}
		const int D = (int)Clamp(RoundI(2.0 * Length / SoundSpeedHot * Rate), 2, 8000);
		std::vector<float> Line(D, 0.0f);
		int W = 0;
		double Lp = 0.0;
		int M = PosMod(-Warm, N);
		for (int I = 0; I < Total; ++I)
		{
			Lp += (Line[W] - Lp) * 0.55;
			const double Y = Ex[M] + Fb * Lp;
			Line[W] = (float)Y;
			if (++W >= D) W = 0;
			Coll[I] += (float)Y;
			if (++M >= N) M = 0;
		}
	}
	const int TailD = (int)Clamp(RoundI(2.0 * Vo.Tail / SoundSpeedHot * Rate), 2, 4000);
	std::vector<float> Tail(TailD, 0.0f);
	const double Ring = -Style.Ring;
	const double Rust = S.Rust;
	double LpHz = Style.Lp * (LoadIn > 0.5 ? 1.0 : 0.6) * (1.0 + Rust * 0.8) * (1.0 + Bright);
	if (bTwo) LpHz *= 1.5 + 0.8 * Pipe;
	const double Lpa = 1.0 - std::exp(-Tau * std::min(LpHz, Rate * 0.45) / Rate);
	const FRes R1 = Res(Vo.F1[0], Vo.F1[1]), R2 = Res(Vo.F2[0], Vo.F2[1]);
	const double G1 = Vo.F1[2] * 2.5, G2 = Vo.F2[2] * 2.5;
	const FRes Rb = Res(Vo.Body, 1.6);
	const double BodyG = Style.Body * 1.4;
	const FRes Rr = Res(Vo.RaspHz * (1.0 + 0.4 * Bright), 0.9);
	const double Gas = Clamp(Rpm / (S.Redline * 0.6), 0.35, 1.3);
	double RaspG = (Style.Rasp + Rust * 0.4) * (LoadIn > 0.5 ? 1.0 : 0.45) * 6.0 * Gas * (1.0 + Bright);
	if (bTwo) RaspG *= 1.0 + 2.5 * Low;
	const double RingHz = Lerp(2300.0, 1500.0, Clamp01((PerCyl - 50.0) / 450.0));
	const FRes RingR[3] = {Res(RingHz * 1.0, 70.0), Res(RingHz * 1.71, 70.0), Res(RingHz * 2.37, 70.0)};
	double RingS[6] = {0, 0, 0, 0, 0, 0};
	double RxA = 0.0, RxB = 0.0;
	std::vector<float> Noise(N);
	for (int I = 0; I < N; ++I) Noise[I] = (float)Rng.Range(-1.0, 1.0);
	std::vector<float> Out(N, 0.0f);
	int Tw = 0;
	double Tlp = 0.0, A1 = 0.0, A2 = 0.0, X1 = 0.0, X2 = 0.0, F1y1 = 0.0, F1y2 = 0.0, F2y1 = 0.0, F2y2 = 0.0;
	double By1 = 0.0, By2 = 0.0, Ry1 = 0.0, Ry2 = 0.0, Rx1 = 0.0, Rx2 = 0.0, Prev = 0.0, Dc = 0.0;
	const double Gain = Style.Gain * 0.55;
	const double Drive = 1.0 + Style.Ring;
	int M2 = PosMod(-Warm, N);
	for (int I = 0; I < Total; ++I)
	{
		Tlp += (Tail[Tw] - Tlp) * 0.5;
		const double Rn = Noise[M2] * Env[M2];
		const double Ra = Rr.B0 * (Rn - Rx2) + Rr.A1 * Ry1 - Rr.A2 * Ry2;
		Ry2 = Ry1;
		Ry1 = Ra;
		Rx2 = Rx1;
		Rx1 = Rn;
		if (++M2 >= N) M2 = 0;
		double Z = Coll[I] + Ring * Tlp;
		Tail[Tw] = (float)Z;
		Z += Ra * RaspG;
		if (++Tw >= TailD) Tw = 0;
		A1 += (Z - A1) * Lpa;
		A2 += (A1 - A2) * Lpa;
		const double F1 = R1.B0 * (Z - X2) + R1.A1 * F1y1 - R1.A2 * F1y2;
		F1y2 = F1y1;
		F1y1 = F1;
		const double F2 = R2.B0 * (Z - X2) + R2.A1 * F2y1 - R2.A2 * F2y2;
		F2y2 = F2y1;
		F2y1 = F2;
		const double Bo = Rb.B0 * (Z - X2) + Rb.A1 * By1 - Rb.A2 * By2;
		By2 = By1;
		By1 = Bo;
		X2 = X1;
		X1 = Z;
		double Flow = A2 + F1 * G1 + F2 * G2 + Bo * BodyG;
		if (!RingX.empty())
		{
			const double Rk = RingX[PosMod(I - Warm, N)];
			double Rsum = 0.0;
			for (int Q = 0; Q < 3; ++Q)
			{
				const double Yq = RingR[Q].B0 * (Rk - RxB) + RingR[Q].A1 * RingS[Q * 2] - RingR[Q].A2 * RingS[Q * 2 + 1];
				RingS[Q * 2 + 1] = RingS[Q * 2];
				RingS[Q * 2] = Yq;
				Rsum += Yq * (Q == 0 ? 1.0 : (Q == 1 ? 0.7 : 0.5));
			}
			RxB = RxA;
			RxA = Rk;
			Flow += Rsum * RingGain;
		}
		const double P = Flow - Prev * 0.8;
		Prev = Flow;
		Dc += (P - Dc) * 0.004;
		if (I >= Warm)
		{
			const double V = (P - Dc) * Gain * Drive;
			Out[I - Warm] = (float)(V / (1.0 + std::fabs(V)) / Drive * 1.6);
		}
	}
	return Out;
}

// The engine side: intake pulses through the runners and airbox, and the mechanical layer.
std::vector<float> IntakeSide(const FSpec& S, double Rpm, double LoadIn, const std::vector<FFiring>& Events, int N, int Warm, FRng& Rng)
{
	const FVoiceDef& Vo = VoiceOf(S.Layout);
	const bool bTwo = IsTwoStroke(S);
	const bool bCone = S.Intake != "airbox";
	const double PerCyl = S.Cc / S.Cylinders;
	const double DegSamples = 60.0 / Rpm / 360.0 * Rate;
	const double Tp = std::max(200.0 * DegSamples, 8.0);
	const bool bOn = LoadIn > 0.5;
	const double Amp = std::pow(PerCyl / 250.0, 0.3) * (bOn ? 1.0 : 0.3);
	const double CycleLen = 60.0 / Rpm * CycleDegrees(S) / 360.0 * Rate;
	const double IdleNess = Clamp01(1.0 - (Rpm - S.Idle) / 2500.0);
	std::vector<float> Ex(N, 0.0f), Env(N, 0.0f), Tick(N, 0.0f), Rattle(N, 0.0f);
	for (const FFiring& E : Events)
	{
		const double T0 = E.T + (bTwo ? 180.0 : 380.0) * DegSamples;
		const double A = std::fabs(E.A) * Amp * (bOn ? 1.0 : 0.6);
		for (int Sx = CeilI(T0), End = CeilI(T0 + Tp); Sx < End; ++Sx)
		{
			const double X = (Sx - T0) / Tp;
			const double Sv = std::sin(Pi * X);
			Ex[PosMod(Sx, N)] -= (float)(A * Sv * Sv);
		}
		const double TauS = std::max(Tp * 0.25, 10.0);
		const double Decay = std::exp(-1.0 / TauS);
		double K = 1.0;
		const int S0 = CeilI(T0);
		for (int J = 0, Len = (int)(TauS * 4.0); J < Len; ++J)
		{
			Env[PosMod(S0 + J, N)] += (float)(A * K);
			K *= Decay;
		}
		if (!bTwo)
		{
			const double Ticks[2] = {360.0 + 15.0, 540.0 + 45.0};
			const int Count = S.Valves <= 1 ? 1 : 2;
			for (int Q = 0; Q < Count; ++Q)
				Tick[PosMod(RoundI(E.T + Ticks[Q] * DegSamples), N)] += (float)(ValveTick * Rng.Range(0.7, 1.2));
		}
		if (S.DryClutch && IdleNess > 0.0)
			for (int J = 0; J < 3; ++J)
			{
				const int Tt = RoundI(E.T + Rng.Range(0.0, 0.8) * CycleLen / Events.size() * 2.0);
				Rattle[PosMod(Tt, N)] += (float)(Rng.Range(0.4, 1.0) * IdleNess * (!bOn ? 1.4 : 0.8));
			}
		if (bTwo)
		{
			const int Tt = RoundI(E.T + 20.0 * DegSamples);
			Rattle[PosMod(Tt, N)] += (float)(Rng.Range(0.3, 0.8) * (0.6 + 0.4 * IdleNess));
		}
	}
	const double Ding = bTwo ? (!bOn ? 0.9 : 0.35) * Clamp01(1.0 - (Rpm - S.Idle) / (S.Peak * 0.55)) : 0.0;
	const int RunnerD = (int)Clamp(RoundI(2.0 * Vo.Runner / SoundSpeedAir * Rate), 2, 4000);
	std::vector<float> Line(RunnerD, 0.0f);
	const FRes Rbox = Res(Vo.Airbox, 4.0), Rh = Res(Vo.Howl[0], Vo.Howl[1]), Rr = Res(Vo.RaspHz * (bCone ? 1.3 : 1.0), 1.1);
	const FRes Rt = Res(3300.0, 9.0), Rc = Res(2700.0, 5.0);
	const FRes D1 = Res(1870.0, 40.0), D2 = Res(3150.0, 45.0), D3 = Res(4420.0, 50.0);
	const double BoxG = bCone ? 0.25 : 1.0;
	const double Gas = Clamp(Rpm / (S.Redline * 0.6), 0.1, 1.3);
	// (the rush of air's a breath under the honk, not a hiss over the engine: under half what it was, and duller)
	const double RaspG = (bCone ? 1.4 : 1.0) * (bOn ? 1.0 : 0.35) * 0.4 * Gas;
	const double HowlG = bOn ? 1.2 : 0.4;
	const double MechG = 0.12 * Clamp(PerCyl / 300.0, 0.5, 1.4);
	std::vector<float> Noise(N);
	for (int I = 0; I < N; ++I) Noise[I] = (float)Rng.Range(-1.0, 1.0);
	const int Total = N + Warm;
	std::vector<float> Out(N, 0.0f);
	int W = 0;
	double Lp = 0.0, Bx1 = 0, Bx2 = 0, By1 = 0, By2 = 0, Hy1 = 0, Hy2 = 0, Rx1 = 0, Rx2 = 0, Ry1 = 0, Ry2 = 0;
	double Tx1 = 0, Tx2 = 0, Ty1 = 0, Ty2 = 0, Cx1 = 0, Cx2 = 0, Cy1 = 0, Cy2 = 0, Dx1 = 0, Dx2 = 0;
	double E1a = 0, E1b = 0, E2a = 0, E2b = 0, E3a = 0, E3b = 0, Prev = 0, Dc = 0;
	const double Gain = Vo.Intake * (bCone ? 1.5 : 1.0) * 0.62;   // (0.5 until its hiss was turned down: as loud as it was)
	const double Ila = 1.0 - std::exp(-Tau * (bCone ? 3800.0 : 2700.0) / Rate);
	double Il1 = 0.0, Il2 = 0.0;
	int M = PosMod(-Warm, N);
	for (int I = 0; I < Total; ++I)
	{
		Lp += (Line[W] - Lp) * 0.6;
		const double Y = Ex[M] - 0.5 * Lp;
		Line[W] = (float)Y;
		if (++W >= RunnerD) W = 0;
		const double Bo = Rbox.B0 * (Y - Bx2) + Rbox.A1 * By1 - Rbox.A2 * By2;
		By2 = By1;
		By1 = Bo;
		const double Ho = Rh.B0 * (Y - Bx2) + Rh.A1 * Hy1 - Rh.A2 * Hy2;
		Hy2 = Hy1;
		Hy1 = Ho;
		Bx2 = Bx1;
		Bx1 = Y;
		const double Rn = Noise[M] * Env[M];
		const double Ra = Rr.B0 * (Rn - Rx2) + Rr.A1 * Ry1 - Rr.A2 * Ry2;
		Ry2 = Ry1;
		Ry1 = Ra;
		Rx2 = Rx1;
		Rx1 = Rn;
		const double Flow = Y * 0.15 + Bo * BoxG + Ho * HowlG * 2.5 + Ra * RaspG;
		const double P0 = Flow - Prev * 0.75;
		Prev = Flow;
		Il1 += (P0 - Il1) * Ila;
		Il2 += (Il1 - Il2) * Ila;
		const double P = Il2;
		Dc += (P - Dc) * 0.004;
		const double Tk = Tick[M];
		const double To = Rt.B0 * (Tk - Tx2) + Rt.A1 * Ty1 - Rt.A2 * Ty2;
		Ty2 = Ty1;
		Ty1 = To;
		Tx2 = Tx1;
		Tx1 = Tk;
		const double Rk = Rattle[M] * (Noise[M] * 0.5 + 0.5);
		const double Co = Rc.B0 * (Rk - Cx2) + Rc.A1 * Cy1 - Rc.A2 * Cy2;
		Cy2 = Cy1;
		Cy1 = Co;
		Cx2 = Cx1;
		Cx1 = Rk;
		double Mech = (To * 0.6 + Co * 0.9) * MechG;
		if (Ding > 0.0)
		{
			const double Dk = Rattle[M];
			const double O1 = D1.B0 * (Dk - Dx2) + D1.A1 * E1a - D1.A2 * E1b;
			E1b = E1a;
			E1a = O1;
			const double O2 = D2.B0 * (Dk - Dx2) + D2.A1 * E2a - D2.A2 * E2b;
			E2b = E2a;
			E2a = O2;
			const double O3 = D3.B0 * (Dk - Dx2) + D3.A1 * E3a - D3.A2 * E3b;
			E3b = E3a;
			E3a = O3;
			Dx2 = Dx1;
			Dx1 = Dk;
			Mech += (O1 + O2 * 0.7 + O3 * 0.5) * Ding * 1.6;
		}
		if (++M >= N) M = 0;
		if (I >= Warm)
		{
			const double V = (P - Dc) * Gain + Mech;
			Out[I - Warm] = (float)(V / (1.0 + std::fabs(V)) * 1.4);
		}
	}
	return Out;
}

// A ringing metallic ping, a dull thud, a band of noise dying away; soft-limit.
void Ping(std::vector<float>& Out, int At, double Hz, double DecayS, double Amp, FRng& Rng)
{
	const double W = Tau * Hz / Rate, K = std::exp(-1.0 / (DecayS * Rate));
	double A = Amp, Ph = Rng.Randf() * Tau;
	for (int I = std::max(At, 0); I < (int)Out.size() && A > 0.0005; ++I)
	{
		Out[I] += (float)(std::sin(Ph) * A);
		Ph += W;
		A *= K;
	}
}
void Thump(std::vector<float>& Out, int At, double Hz, double DecayS, double Amp)
{
	const double K = std::exp(-1.0 / (DecayS * Rate));
	double A = Amp, Ph = 0.0, F = Hz * 1.3;
	for (int I = std::max(At, 0); I < (int)Out.size() && A > 0.0005; ++I)
	{
		Out[I] += (float)(std::sin(Ph) * A);
		F += (Hz - F) * 0.002;
		Ph += Tau * F / Rate;
		A *= K;
	}
}
void NoiseBurst(std::vector<float>& Out, int At, double DecayS, double Hz, double Amp, FRng& Rng)
{
	const FRes R = Res(Hz, 2.0);
	const double K = std::exp(-1.0 / (DecayS * Rate));
	double A = Amp, Y1 = 0, Y2 = 0, X1 = 0, X2 = 0;
	for (int I = std::max(At, 0); I < (int)Out.size() && A > 0.0005; ++I)
	{
		const double X = Rng.Range(-1.0, 1.0) * A * (Rng.Randf() < 0.4 ? 1.0 : 0.2);
		const double Y = R.B0 * (X - X2) + R.A1 * Y1 - R.A2 * Y2;
		Y2 = Y1;
		Y1 = Y;
		X2 = X1;
		X1 = X;
		Out[I] += (float)(Y * 3.0);
		A *= K;
	}
}
void Limit(std::vector<float>& Out)
{
	for (float& V : Out) V = (float)(V / (1.0 + std::fabs(V) * 0.5));
}

struct FStarterStyle
{
	double CrankRpm, Drag, MotorHz, Whine;
	bool bBendix;
};
FStarterStyle StarterStyle(const FSpec& S)
{
	const double Size = Clamp01((S.Cc - 50.0) / 1300.0);
	static const std::map<std::string, double> Crank = {{"single", 430.0}, {"twin", 340.0}, {"parallel", 350.0}, {"vtwin", 300.0},
		{"boxer", 320.0}, {"triple", 380.0}, {"inline", 400.0}, {"2stroke", 460.0}};
	static const std::map<std::string, double> Drag = {{"single", 0.55}, {"twin", 0.35}, {"parallel", 0.35}, {"vtwin", 0.5},
		{"boxer", 0.4}, {"triple", 0.25}, {"inline", 0.14}, {"2stroke", 0.3}};
	const double C = Crank.count(S.Layout) ? Crank.at(S.Layout) : 360.0;
	const double D = Drag.count(S.Layout) ? Drag.at(S.Layout) : 0.3;
	FStarterStyle Out;
	Out.CrankRpm = C * Lerp(1.1, 0.75, Size);
	Out.Drag = Clamp(D * Clamp(0.6 + S.Cc / S.Cylinders / 600.0, 0.6, 1.4), 0.05, 0.8);
	Out.MotorHz = Lerp(520.0, 230.0, Size);
	Out.Whine = (S.Layout == "inline" || S.Layout == "triple") ? 0.05 : 0.03;
	Out.bBendix = S.Shift == "clunk" || (S.Layout == "vtwin" && S.Cc >= 1000.0);
	return Out;
}

double CompressionLoad(const std::vector<std::pair<double, int>>& Fires, double Angle, double Cyc)
{
	double L = 0.0;
	for (const auto& F : Fires)
	{
		const double D = FPosMod(Angle - F.first, Cyc);
		if (D > Cyc - 90.0)
		{
			const double X = (D - (Cyc - 90.0)) / 90.0;
			L += X * X;
		}
		else if (D < 45.0)
		{
			L -= 0.4 * (1.0 - D / 45.0);
		}
	}
	return Clamp(L, -0.5, 1.0);
}

void ChuffsBetween(const std::vector<std::pair<double, int>>& Fires, double PrevAngle, double Angle, double Cyc, int At, double Amp, std::vector<FFiring>& Out)
{
	for (int C = 0; C < (int)Fires.size(); ++C)
	{
		const double Mark = FPosMod(Fires[C].first + 140.0, Cyc);
		if (FPosMod(PrevAngle - Mark, Cyc) > FPosMod(Angle - Mark, Cyc))
		{
			FFiring E;
			E.T = At;
			E.A = Amp;
			E.Group = Fires[C].second;
			E.Cyl = C;
			Out.push_back(E);
		}
	}
}

void CrankOver(std::vector<float>& Out, const FSpec& S, const FStarterStyle& Style, FRng& Rng, std::vector<FFiring>& Chuffs)
{
	const int N = (int)Out.size();
	const auto Fires = FiringEvents(S);
	const double Cyc = CycleDegrees(S);
	const double Battery = Rng.Range(0.9, 1.08);
	const double CrankRpm = Style.CrankRpm * Battery;
	const double Drag = Style.Drag * Rng.Range(0.9, 1.1);
	const double MotorHz = Style.MotorHz * Rng.Range(0.96, 1.04) * std::sqrt(Battery);
	Ping(Out, 0, Rng.Range(2300.0, 2800.0), 0.008, 0.35, Rng);
	Thump(Out, 0, 180.0, 0.012, 0.25);
	const int Start = (int)(Rate * Rng.Range(0.02, 0.04));
	if (Style.bBendix)
	{
		Ping(Out, Start, Rng.Range(1600.0, 1800.0), 0.02, 0.3, Rng);
		Ping(Out, Start, Rng.Range(780.0, 860.0), 0.04, 0.25, Rng);
		NoiseBurst(Out, Start, 0.02, 2000.0, 0.15, Rng);
	}
	static std::vector<float> Table;
	static std::once_flag TableOnce;
	std::call_once(TableOnce, [] {
		Table.assign(512, 0.0f);
		for (int J = 0; J < 512; ++J)
			for (int K = 1; K < 6; ++K) Table[J] += (float)(std::sin(Tau * J / 512.0 * K) / K);
	});
	double Angle = Rng.Randf() * Cyc, Speed = 0.0, Phase = 0.0, GearPh = 0.0, Hiss = 0.0;
	const int Step = 8;
	for (int I = Start; I < N; I += Step)
	{
		const double T = double(I - Start) / Rate;
		const double L = CompressionLoad(Fires, Angle, Cyc);
		const double Target = CrankRpm * Clamp01(T / 0.12) * (1.0 - Drag * L);
		Speed += (Target - Speed) * (1.0 - std::pow(0.996, Step));
		const double Was = Angle;
		Angle = std::fmod(Angle + Speed / 60.0 * 360.0 * Step / Rate, Cyc);
		ChuffsBetween(Fires, Was, Angle, Cyc, I, 0.35 * Clamp(Speed / CrankRpm, 0.2, 1.2), Chuffs);
		const double Hz = MotorHz * std::max(Speed / CrankRpm, 0.05);
		const double Strain = 0.85 + 0.35 * std::max(L, 0.0);
		const double FadeIn = Clamp01(T / 0.04);
		for (int J = 0; J < std::min(Step, N - I); ++J)
		{
			Phase = std::fmod(Phase + Hz / Rate, 1.0);
			GearPh = std::fmod(GearPh + Hz * 4.3 / Rate, 1.0);
			Hiss += (Rng.Range(-1.0, 1.0) - Hiss) * 0.35;
			Out[I + J] += (float)((Table[(int)(Phase * 512.0) & 511] * 0.08 * Strain + std::sin(Tau * GearPh) * Style.Whine + Hiss * 0.03 * Strain) * FadeIn);
		}
	}
}

void KickOver(std::vector<float>& Out, const FSpec& S, FRng& Rng, std::vector<FFiring>& Chuffs)
{
	const int N = (int)Out.size();
	const auto Fires = FiringEvents(S);
	const double Cyc = CycleDegrees(S);
	const double Size = Clamp01((S.Cc - 50.0) / 1300.0);
	Ping(Out, 0, Rng.Range(1150.0, 1350.0), 0.03, 0.4, Rng);
	Ping(Out, 0, Rng.Range(2900.0, 3300.0), 0.015, 0.25, Rng);
	NoiseBurst(Out, (int)(Rate * 0.01), 0.1, 900.0, 0.1, Rng);
	const double Push = Rng.Range(0.24, 0.32);
	const double PeakRpm = Rng.Range(850.0, 1200.0) * Lerp(1.1, 0.8, Size);
	double Angle = Rng.Randf() * Cyc, Speed = 0.0;
	const int Spin = std::min(N, (int)(Rate * (Push + 0.3)));
	for (int I = 0; I < Spin; ++I)
	{
		const double T = double(I) / Rate;
		const double L = CompressionLoad(Fires, Angle, Cyc);
		if (T < Push) Speed += (PeakRpm * (1.0 - 0.5 * L) - Speed) * 0.0015;
		else Speed = std::max(Speed - (40.0 + 260.0 * std::max(L, 0.0)) * 60.0 / Rate, 0.0);
		const double Was = Angle;
		Angle = std::fmod(Angle + Speed / 60.0 * 360.0 / Rate, Cyc);
		ChuffsBetween(Fires, Was, Angle, Cyc, I, 0.55 * Clamp01(Speed / PeakRpm), Chuffs);
	}
	const int Back = (int)(Rate * (Push + Rng.Range(0.06, 0.1)));
	for (int K = 0; K < 5; ++K)
		Ping(Out, Back + (int)(Rate * 0.012 * K), Rng.Range(2400.0, 2800.0), 0.004, 0.16 * (1.0 - K * 0.12), Rng);
	const int Top = Back + (int)(Rate * 0.075);
	Ping(Out, Top, Rng.Range(1300.0, 1500.0), 0.025, 0.35, Rng);
	Thump(Out, Top, 300.0, 0.015, 0.2);
}

uint16_t U16(const uint8_t* P) { return (uint16_t)(P[0] | (P[1] << 8)); }
uint32_t U32(const uint8_t* P) { return P[0] | (P[1] << 8) | (P[2] << 16) | ((uint32_t)P[3] << 24); }

// [Bike V3 Sounds] How much of the made engine side goes into the exhaust for a bike with its own recording.
constexpr double OwnInFold = 0.7;

double Rms(const std::vector<float>& S)
{
	double E = 0.0;
	for (float V : S) E += (double)V * V;
	return S.empty() ? 0.0 : std::sqrt(E / S.size());
}

bool IsNumber(const std::string& S)
{
	if (S.empty()) return false;
	char* End = nullptr;
	std::strtod(S.c_str(), &End);
	return End && *End == '\0';
}
} // namespace

// ---------------------------------------------------------------------------- the recipe

FSpec MakeSpec(FSpec S)
{
	static const char* Known[] = {"single", "twin", "parallel", "vtwin", "boxer", "triple", "inline", "2stroke"};
	bool bKnown = false;
	for (const char* K : Known) bKnown = bKnown || S.Layout == K;
	if (!bKnown) S.Layout = S.Cylinders >= 4 ? "inline" : (S.Cylinders == 3 ? "triple" : (S.Cylinders == 2 ? "parallel" : "single"));
	if (S.Crank.empty())
	{
		static const std::map<std::string, std::string> Usual = {{"inline", "flat"}, {"parallel", "270"}, {"twin", "360"},
			{"vtwin", "90v"}, {"boxer", "boxer"}, {"triple", "240"}};
		auto It = Usual.find(S.Layout);
		S.Crank = It != Usual.end() ? It->second : S.Layout;
	}
	if (S.Peak <= 0.0) S.Peak = S.Redline * 0.75;
	if (!HasExhaust(S.Exhaust)) S.Exhaust = "slip";
	S.Cylinders = std::max(S.Cylinders, 1);
	S.Cc = std::max(S.Cc, 20.0);
	S.Redline = std::max(S.Redline, S.Idle * 2.0);
	return S;
}

std::string Signature(const FSpec& S)
{
	char Buf[512];
	std::snprintf(Buf, sizeof(Buf), "%s|%d|%d|%s|%d|%d|%d|%s|%s|%s|%d|%d|%s|%s|%s%s", S.Layout.c_str(), S.Cylinders, RoundI(S.Cc / 25.0),
		S.Crank.c_str(), RoundI(S.Idle / 50.0), RoundI(S.Redline / 100.0), RoundI(S.Peak / 100.0), S.Exhaust.c_str(), S.Intake.c_str(),
		S.DryClutch ? "true" : "false", RoundI(S.Rust * 4.0), RoundI(S.Misfire * 10.0), S.Kick ? "true" : "false", S.Shift.c_str(),
		S.Quickshifter ? "true" : "false", S.Valves <= 1 ? "|1v" : "");
	// (only a bike with its own recording says so: every other bike's signature, and so its made sound, stays as it was)
	std::string Out = S.Own.empty() ? std::string(Buf) : std::string(Buf) + "|own:" + S.Own;
	if (S.ToneHigh != 0.0 || S.ToneMid != 0.0)
	{
		char Tone[64];
		std::snprintf(Tone, sizeof(Tone), "|tone:%d:%d", RoundI(S.ToneHigh * 2.0), RoundI(S.ToneMid * 2.0));
		Out += Tone;
	}
	return Out;
}

bool IsTwoStroke(const FSpec& S) { return S.Layout == "2stroke"; }
double CycleDegrees(const FSpec& S) { return IsTwoStroke(S) ? 360.0 : 720.0; }

std::vector<std::pair<double, int>> FiringEvents(const FSpec& S)
{
	const std::string& C = S.Crank;
	if (C == "single") return {{0.0, 0}};
	if (C == "360") return {{0.0, 0}, {360.0, 0}};
	if (C == "270") return {{0.0, 0}, {270.0, 0}};
	if (C == "90v") return {{0.0, 0}, {270.0, 1}};
	if (C == "45v") return {{0.0, 0}, {315.0, 1}};
	if (C == "60v") return {{0.0, 0}, {300.0, 1}};
	if (C == "boxer") return {{0.0, 0}, {360.0, 1}};
	if (C == "240") return {{0.0, 0}, {240.0, 0}, {480.0, 0}};
	if (C == "flat") return {{0.0, 0}, {180.0, 0}, {360.0, 0}, {540.0, 0}};
	if (C == "crossplane") return {{0.0, 0}, {270.0, 0}, {450.0, 0}, {540.0, 0}};
	if (C == "bigbang") return {{0.0, 0}, {90.0, 0}, {360.0, 0}, {450.0, 0}};
	// [bought bikes] Ducati's V4 "twin pulse": its two banks fire close together, 0, 90, 290 and 380 degrees (the Multistrada).
	if (C == "twinpulse") return {{0.0, 0}, {90.0, 1}, {290.0, 0}, {380.0, 1}};
	// [bought bikes, second batch] Kawasaki's 180-degree parallel twins (Eliminator, KLE, Ninja 7, Z650) and KTM's 75-degree V-twin.
	if (C == "180") return {{0.0, 0}, {180.0, 0}};
	if (C == "75v") return {{0.0, 0}, {285.0, 1}};
	std::vector<std::pair<double, int>> Out;
	if (C == "2stroke")
	{
		for (int I = 0; I < S.Cylinders; ++I) Out.push_back({360.0 * I / S.Cylinders, I});
		return Out;
	}
	for (int I = 0; I < S.Cylinders; ++I) Out.push_back({CycleDegrees(S) * I / S.Cylinders, 0});
	return Out;
}

double FiringHz(const FSpec& S, double Rpm)
{
	return Rpm / 60.0 * FiringEvents(S).size() * (IsTwoStroke(S) ? 1.0 : 0.5);
}

double LoopRpm(const FSpec& S, double Rpm) { return LoopInfo(S, Rpm).Rpm; }

std::vector<double> BucketRpms(const FSpec& S)
{
	const double Lo = S.Idle * 0.85, Hi = S.Redline * 1.05;
	const int Count = (int)Clamp(CeilI(std::log(Hi / Lo) / std::log(BucketStep)) + 1, 5, 32);
	std::vector<double> Out;
	for (int I = 0; I < Count; ++I) Out.push_back(LoopRpm(S, Lo * std::pow(Hi / Lo, double(I) / (Count - 1))));
	return Out;
}

// [Bike V3 Sounds] A bike's tone (FSpec ToneHigh, ToneMid) over a seamless loop: two biquads (a high shelf at
// 2 kHz, a bell at 800 Hz), run round the loop twice so the second lap, the one kept, starts settled and
// still meets its own start.
static void ApplyTone(std::vector<float>& L, double HighDb, double MidDb)
{
	if (L.empty()) return;
	struct FBq { double B0, B1, B2, A1, A2, X1 = 0, X2 = 0, Y1 = 0, Y2 = 0; double Run(double X) {
		const double Y = B0 * X + B1 * X1 + B2 * X2 - A1 * Y1 - A2 * Y2; X2 = X1; X1 = X; Y2 = Y1; Y1 = Y; return Y; } };
	auto Shelf = [](double F, double Db) {
		const double A = std::pow(10.0, Db / 40.0), W = 2.0 * Pi * F / Rate, Cw = std::cos(W), Al = std::sin(W) / 2.0 * std::sqrt(2.0);
		const double Sq = 2.0 * std::sqrt(A) * Al, A0 = (A + 1) - (A - 1) * Cw + Sq;
		return FBq{A * ((A + 1) + (A - 1) * Cw + Sq) / A0, -2 * A * ((A - 1) + (A + 1) * Cw) / A0, A * ((A + 1) + (A - 1) * Cw - Sq) / A0,
			2 * ((A - 1) - (A + 1) * Cw) / A0, ((A + 1) - (A - 1) * Cw - Sq) / A0};
	};
	auto Bell = [](double F, double Db, double Q) {
		const double A = std::pow(10.0, Db / 40.0), W = 2.0 * Pi * F / Rate, Al = std::sin(W) / (2.0 * Q), Cw = std::cos(W);
		const double A0 = 1 + Al / A;
		return FBq{(1 + Al * A) / A0, -2 * Cw / A0, (1 - Al * A) / A0, -2 * Cw / A0, (1 - Al / A) / A0};
	};
	FBq Hi = Shelf(2000.0, HighDb), Mid = Bell(800.0, MidDb, 0.8);
	for (int Lap = 0; Lap < 2; ++Lap)
		for (float& V : L)
		{
			const double Y = Mid.Run(Hi.Run(V));
			if (Lap == 1) V = (float)Y;
		}
}

std::vector<float> RenderLoop(const FSpec& S, int Layer, double Rpm, int Seed)
{
	const FLoopInfo Info = LoopInfo(S, Rpm);
	const bool bOn = Layer == ExOn || Layer == InOn;
	const bool bEx = Layer == ExOn || Layer == ExOff;
	FRng Rng(Hash(Signature(S)) + Seed * 7919u + (bOn ? 0u : 31u) + (bEx ? 0u : 101u));
	const std::vector<FFiring> Events = CycleEvents(S, Info, bOn, Rng);
	const int Warm = IsTwoStroke(S) ? WarmupTwoStroke : Warmup;
	std::vector<float> Out = bEx ? ExhaustSide(S, Info.Rpm, bOn ? 1.0 : 0.0, Events, Info.N, Warm, Rng)
		: IntakeSide(S, Info.Rpm, bOn ? 1.0 : 0.0, Events, Info.N, Warm, Rng);
	// (a four's short headers ring on 800 Hz; the recorded fours don't, so its pipe side is eased down there)
	const double Mid = S.ToneMid + (bEx && S.Layout == "inline" ? -6.0 : 0.0);
	if (S.ToneHigh != 0.0 || Mid != 0.0) ApplyTone(Out, S.ToneHigh, Mid);
	return Out;
}

std::vector<float> RenderPop(const FSpec& S, double Strength, int Seed)
{
	FRng Rng(Hash(Signature(S)) + Seed * 131u);
	const int N = (int)(Rate * (0.3 + 0.12 * Strength));
	std::vector<FFiring> Events;
	FFiring First;
	First.T = 4.0;
	First.A = 2.2 * Strength;
	Events.push_back(First);
	const bool bTwo = IsTwoStroke(S);
	const int Crackles = Rng.IRange(1, 2) + (int)(Strength * 1.5) + (bTwo ? 3 : 0);
	double T = 4.0;
	for (int I = 0; I < Crackles; ++I)
	{
		T += bTwo ? Rng.Range(0.005, 0.028) * Rate : Rng.Range(0.012, 0.05) * Rate;
		if (T > N * 0.7) break;
		FFiring E;
		E.T = T;
		E.A = Rng.Range(0.4, 1.0) * Strength * 1.2 / (1.0 + I * 0.4);
		Events.push_back(E);
	}
	const double Rpm = 9000.0 / std::max(Strength, 1.0);
	std::vector<float> Out = ExhaustSide(S, Rpm, 1.0, Events, N, 0, Rng, 0.6);
	const int Fade = (int)(Rate * 0.04);
	for (int I = 0; I < Fade && I < N; ++I) Out[N - 1 - I] *= (float)I / Fade;
	return Out;
}

std::vector<float> RenderStarter(const FSpec& S, bool bKick, double Seconds, int Seed)
{
	FRng Rng(Hash(Signature(S)) + Seed * 7717u + (bKick ? 5u : 3u));
	const int N = (int)(Rate * Seconds);
	std::vector<float> Out(N, 0.0f);
	std::vector<FFiring> Chuffs;
	if (bKick) KickOver(Out, S, Rng, Chuffs);
	else CrankOver(Out, S, StarterStyle(S), Rng, Chuffs);
	if (!Chuffs.empty())
	{
		const std::vector<float> Puffs = ExhaustSide(S, 900.0, 0.0, Chuffs, N, 0, Rng);
		for (int I = 0; I < N; ++I) Out[I] += Puffs[I] * 1.6f;
	}
	const int Fade = (int)(Rate * 0.03);
	for (int I = 0; I < Fade && I < N; ++I) Out[N - 1 - I] *= (float)I / Fade;
	Limit(Out);
	return Out;
}

std::vector<float> RenderCatch(const FSpec& S, bool bKick, int Seed)
{
	FRng Rng(Hash(Signature(S)) + Seed * 3331u + (bKick ? 9u : 1u));
	const int N = (int)(Rate * 0.5);
	const FStarterStyle Style = StarterStyle(S);
	const auto Fires = FiringEvents(S);
	const double Cyc = CycleDegrees(S);
	const bool bLumpy = S.Layout == "single" || S.Layout == "vtwin" || S.Layout == "boxer" || S.Layout == "twin" || S.Layout == "2stroke";
	const double Flare = S.Idle * (bLumpy ? Rng.Range(1.7, 2.3) : Rng.Range(1.4, 1.8));
	const double Rise = Rng.Range(0.1, 0.16);
	const double From = Style.CrankRpm * 1.2;
	std::vector<FFiring> Events;
	double Angle = 0.0;
	for (int I = 0; I < N; ++I)
	{
		const double T = double(I) / Rate;
		const double Rpm = T < Rise ? Lerp(From, Flare, SmoothStep(0.0, Rise, T)) : Lerp(Flare, S.Idle * 1.15, 1.0 - std::exp(-(T - Rise) / 0.12));
		const double Was = Angle;
		Angle = std::fmod(Angle + Rpm / 60.0 * 360.0 / Rate, Cyc);
		for (int C = 0; C < (int)Fires.size(); ++C)
		{
			const double At = Fires[C].first;
			if (FPosMod(Was - At, Cyc) > FPosMod(Angle - At, Cyc))
			{
				const double Miss = (bLumpy ? 0.35 : 0.2) * Clamp01(1.0 - T / 0.2);
				if (Rng.Randf() >= Miss)
				{
					FFiring E;
					E.T = I;
					E.A = Rng.Range(0.7, 1.2);
					E.Group = Fires[C].second;
					E.Cyl = C;
					Events.push_back(E);
				}
			}
		}
	}
	std::vector<float> Out = ExhaustSide(S, Flare, 1.0, Events, N, 0, Rng);
	for (int I = 0; I < N; ++I)
	{
		const double T = double(I) / Rate;
		Out[I] *= (float)(0.8 * (T < 0.15 ? 1.0 : std::cos(Clamp01((T - 0.15) / 0.35) * Pi * 0.5)));
	}
	Limit(Out);
	return Out;
}

FStarter StarterFor(const FSpec& S)
{
	const std::string Dir = "Audio/Starters/starter_";
	if (S.Own == "monster") return {Dir + "vtwin.wav", 1.0};
	if (S.Layout == "triple") return {Dir + "triple.wav", 1.0};
	if (S.Cylinders >= 4) return {Dir + "v4.wav", S.Cc < 800.0 ? 1.06 : 1.0};
	if (S.Layout == "vtwin") return {Dir + "vtwin_big.wav", S.Cc >= 1500.0 ? 0.86 : (S.Cc < 1000.0 ? 1.05 : 1.0)};
	if (S.Layout == "single") return {Dir + "vtwin_big.wav", 1.08};
	return {Dir + "vtwin.wav", S.Cc >= 1000.0 ? 0.92 : 1.0};   // (the parallel twins, the boxer)
}

double PopRate(const FSpec& S, double Rpm, double OverrunS)
{
	const FExhaustDef& Style = ExhaustOf(S.Exhaust);
	const double Lo = std::max(S.Idle * 2.2, 3000.0);
	if (Rpm <= Lo) return 0.0;
	const double Revs = Clamp01((Rpm - Lo) / (S.Redline * 0.5));
	const double Settle = 0.3 + 0.7 * std::exp(-OverrunS / 1.2);
	const double Two = IsTwoStroke(S) ? 1.6 : 1.0;
	return Style.Pops * 3.0 * Revs * Settle * (1.0 + S.Rust) * Two;
}

bool Sporty(const FSpec& S)
{
	// (a four-stroke of two cylinders or more: not the MX singles and the two-strokes, revvy as they are)
	if (IsTwoStroke(S) || S.Cylinders < 2) return false;
	return S.Redline >= 10000.0 || S.Exhaust == "race";
}

double BangShare(const FSpec& S)
{
	if (!Sporty(S)) return 0.0;
	if (S.Exhaust == "race" || S.Exhaust == "straight") return 0.3;
	if (S.Exhaust == "full") return 0.18;
	if (S.Exhaust == "slip") return 0.1;
	return 0.04;
}

double FlameShare(const FSpec& S)
{
	if (!Sporty(S)) return 0.0;
	if (S.Exhaust == "race" || S.Exhaust == "straight") return 0.85;
	if (S.Exhaust == "full") return 0.6;
	if (S.Exhaust == "slip") return 0.45;
	return 0.2;
}

std::vector<float> ReadWav(const std::vector<uint8_t>& B, int& SampleRate)
{
	std::vector<float> Out;
	if (B.size() < 44 || std::memcmp(B.data(), "RIFF", 4) != 0 || std::memcmp(B.data() + 8, "WAVE", 4) != 0) return Out;
	int Channels = 0, Bits = 0;
	size_t P = 12;
	while (P + 8 <= B.size())
	{
		const uint32_t Len = U32(&B[P + 4]);
		const uint8_t* Body = &B[P + 8];
		if (std::memcmp(&B[P], "fmt ", 4) == 0 && Len >= 16)
		{
			Channels = U16(Body + 2);
			SampleRate = (int)U32(Body + 4);
			Bits = U16(Body + 14);
		}
		else if (std::memcmp(&B[P], "data", 4) == 0 && Bits == 16 && Channels > 0)
		{
			const size_t Frames = std::min<size_t>(Len, B.size() - P - 8) / (2 * Channels);
			Out.resize(Frames);
			for (size_t I = 0; I < Frames; ++I) Out[I] = (int16_t)U16(Body + I * 2 * Channels) / 32768.0f;
			return Out;
		}
		P += 8 + Len + (Len & 1);
	}
	return Out;
}

// ---------------------------------------------------------------------------- the bank

std::shared_ptr<FBank> FBank::For(const FSpec& S, const FReader& Read, const FLister& List)
{
	static std::mutex Lock;
	static std::map<std::string, std::shared_ptr<FBank>> Banks;
	const FSpec Full = MakeSpec(S);
	const std::string Key = Signature(Full);
	std::lock_guard<std::mutex> Guard(Lock);
	auto It = Banks.find(Key);
	if (It != Banks.end()) return It->second;
	if (Banks.size() >= 10)
	{
		// Forget a finished bank nobody's playing.
		for (auto Old = Banks.begin(); Old != Banks.end(); ++Old)
			if (Old->second.use_count() == 1 && Old->second->Finished()) { Banks.erase(Old); break; }
	}
	auto Bank = std::make_shared<FBank>(Full);
	// A folder of recorded loops: the most specific of <layout>_<cylinders>_<exhaust>,
	// <layout>_<cylinders>, <layout>_<exhaust>, <layout>.
	const std::string Keys[4] = {Full.Layout + "_" + std::to_string(Full.Cylinders) + "_" + Full.Exhaust,
		Full.Layout + "_" + std::to_string(Full.Cylinders), Full.Layout + "_" + Full.Exhaust, Full.Layout};
	if (List && !Full.Own.empty() && !List("Audio/Bikes/" + Full.Own).empty()) Bank->LoadOwn("Audio/Bikes/" + Full.Own, Read, List);
	if (List && !Bank->bOwn)
		for (const std::string& K : Keys)
		{
			const std::string Dir = "Audio/TS/engines/" + K;
			if (!List(Dir).empty())
			{
				Bank->LoadRecorded(Dir, Read, List);
				break;
			}
		}
	// (a bike's own recording without a tickover of its own keeps its kind's recorded idle below it)
	if (!Bank->bRecorded && Bank->IdleRec.empty()) Bank->LoadIdle(Read, List);
	if (!Full.Kick)
	{
		const FStarter Motor = StarterFor(Full);
		Bank->StarterRec = ReadWav(Read(Motor.File), Bank->StarterRate);
		Bank->StarterSpeed = Motor.Speed;
	}
	Banks[Key] = Bank;
	return Bank;
}

FBank::FBank(const FSpec& S) : Spec(MakeSpec(S))
{
	Sig = Signature(Spec);
	Rpms = BucketRpms(Spec);
	for (size_t I = 0; I < Rpms.size(); ++I) Buckets.push_back(std::make_unique<FBucket>());
}

std::vector<int> FBank::BakeOrder() const
{
	std::vector<int> Order;
	for (int I = 0; I < (int)Rpms.size(); ++I) Order.push_back(I);
	const double Idle = Spec.Idle;
	std::stable_sort(Order.begin(), Order.end(), [this, Idle](int A, int B) {
		return std::fabs(std::log(Rpms[A] / Idle)) < std::fabs(std::log(Rpms[B] / Idle));
	});
	return Order;
}

std::map<double, std::array<std::vector<float>, Layers>> FBank::ReadLoops(const std::string& Dir, const FReader& Read,
	const FLister& List, bool bStandIn)
{
	static const char* LayerNames[Layers] = {"ex_on", "ex_off", "in_on", "in_off"};
	std::map<double, std::array<std::vector<float>, Layers>> Found;
	for (const std::string& File : List(Dir))
	{
		if (File.size() < 5 || File.substr(File.size() - 4) != ".wav") continue;
		const std::string Base = File.substr(0, File.size() - 4);
		for (int L = 0; L < Layers; ++L)
		{
			const std::string Prefix = std::string(LayerNames[L]) + "_";
			if (Base.compare(0, Prefix.size(), Prefix) != 0 || !IsNumber(Base.substr(Prefix.size()))) continue;
			int R = Rate;
			std::vector<float> S = ReadWav(Read(Dir + "/" + File), R);
			if (S.empty()) continue;
			LoopRate = R;
			Found[std::atof(Base.substr(Prefix.size()).c_str())][L] = std::move(S);
		}
	}
	if (!bStandIn) return Found;
	for (auto& KV : Found)
	{
		auto& Lay = KV.second;
		for (int Side = 0; Side < 2; ++Side)
		{
			std::vector<float>& On = Lay[Side * 2];
			std::vector<float>& Off = Lay[Side * 2 + 1];
			if (On.empty() && !Off.empty()) On = Off;
			else if (Off.empty() && !On.empty()) Off = On;
		}
	}
	return Found;
}

void FBank::LoadRecorded(const std::string& Dir, const FReader& Read, const FLister& List)
{
	auto Found = ReadLoops(Dir, Read, List);
	if (Found.empty()) return;
	Rpms.clear();
	Buckets.clear();
	bExhaustOnly = true;
	for (auto& KV : Found)
	{
		if (!KV.second[InOn].empty()) bExhaustOnly = false;
		Rpms.push_back(KV.first);
		auto B = std::make_unique<FBucket>();
		B->Loop = KV.second;
		B->bReady = true;
		Buckets.push_back(std::move(B));
	}
	bRecorded = true;
	PhaseLoops();
}

void FBank::LoadOwn(const std::string& Dir, const FReader& Read, const FLister& List)
{
	// Its own tickover (idle_<rpm>.wav), played at tickover over the made sound as the kinds' recorded idles are.
	for (const std::string& File : List(Dir))
	{
		if (File.size() < 10 || File.compare(0, 5, "idle_") != 0 || File.substr(File.size() - 4) != ".wav") continue;
		const std::string Num = File.substr(5, File.size() - 9);
		if (!IsNumber(Num)) continue;
		int R = 44100;
		std::vector<float> S = ReadWav(Read(Dir + "/" + File), R);
		if (S.size() < 500) continue;
		IdleRec = std::move(S);
		IdleRecRate = R;
		IdleRecRpm = std::atof(Num.c_str());
		IdleRecRms = Rms(IdleRec);
		IdleBucket = BakeOrder()[0];
		break;
	}
	std::map<double, std::array<bool, 2>> Got;
	auto Found = ReadLoops(Dir, Read, List, false);
	for (const auto& KV : Found) Got[KV.first] = {!KV.second[ExOn].empty(), !KV.second[ExOff].empty()};
	// A loop recorded only on the throttle, or only off it, isn't the other: the voice takes that from the
	// recorded revs either side. It stands in for it only where there's none near (or at the recording's ends).
	for (auto It = Found.begin(); It != Found.end(); ++It)
		for (int L = ExOn; L <= ExOff; ++L)
		{
			if (!It->second[L].empty()) continue;
			bool bNear = false;
			for (const auto& KV : Got) bNear = bNear || (KV.second[L] && std::fabs(std::log(KV.first / It->first)) < std::log(1.2));
			if (!bNear || It == Found.begin() || std::next(It) == Found.end()) It->second[L] = It->second[L == ExOn ? ExOff : ExOn];
		}
	// (only loops at the made sound's rate: the voice plays every bucket at the one LoopRate)
	if (Found.empty() || LoopRate != Rate)
	{
		LoopRate = Rate;
		return;
	}
	const std::vector<double> Made = Rpms;
	OwnLo = Found.begin()->first;
	OwnTop = Found.rbegin()->first;
	Rpms.clear();
	Buckets.clear();
	// The made buckets well clear of the recording at both ends (the end recorded ones carry the revs a way on).
	for (double R : Made)
		if (R < OwnLo / 1.12)
		{
			Rpms.push_back(R);
			Buckets.push_back(std::make_unique<FBucket>());
		}
	for (auto& KV : Found)
	{
		Rpms.push_back(KV.first);
		auto B = std::make_unique<FBucket>();
		B->Loop = KV.second;
		B->bReady = true;
		Buckets.push_back(std::move(B));
	}
	for (double R : Made)
		if (R > OwnTop * 1.12)
		{
			Rpms.push_back(R);
			Buckets.push_back(std::make_unique<FBucket>());
		}
	// Each recorded loop as loud as the made sound at its revs, on or off the throttle: the bike sits in the
	// game's mix like every other and rises with the revs as they do, whatever the wind and the throttle did
	// in the recording (a ride's loops can be 20 dB apart), and the made buckets either side meet it level.
	// (the made sound at the lowest recorded revs, for the recording's crank to be turned to)
	std::vector<float> Low;
	auto Made1 = [this, &Low](double Rpm, int Ex, int In) {
		std::vector<float> Ref = MadeLoop(Ex, Rpm, 1);
		const std::vector<float> RefIn = MadeLoop(In, Rpm, 1);
		for (size_t K = 0; K < Ref.size() && K < RefIn.size(); ++K) Ref[K] += (float)(OwnInFold * RefIn[K]);
		if (Low.empty()) Low = Ref;
		return Rms(Ref);
	};
	for (size_t I = 0; I < Rpms.size(); ++I)
	{
		if (!Buckets[I]->bReady) continue;
		for (int Side = 0; Side < 2; ++Side)
		{
			std::vector<float>& L = Buckets[I]->Loop[Side == 0 ? ExOn : ExOff];
			const double Have = Rms(L);
			if (Have < 1e-6) continue;
			const double G = Made1(Rpms[I], Side == 0 ? ExOn : ExOff, Side == 0 ? InOn : InOff) / Have;
			for (float& V : L) V = (float)(V * G);
		}
	}
	OwnGainLo = 1.0;
	OwnGain = 1.0;
	bExhaustOnly = true;
	bOwn = true;
	OwnMade = PhaseOf(Low, OwnLo, true);
	PhaseLoops();
	if (!IdleRec.empty())
	{
		// (the buckets changed: the tickover's level from the nearest one, now if it's a recorded one)
		IdleBucket = BakeOrder()[0];
		if (Buckets[IdleBucket]->bReady) IdleMadeEx = Rms(Buckets[IdleBucket]->Loop[ExOff]);
	}
}

void FBank::LoadIdle(const FReader& Read, const FLister& List)
{
	if (!List) return;
	const std::string Keys[4] = {Spec.Layout + "_" + Spec.Crank + "_" + Spec.Exhaust, Spec.Layout + "_" + Spec.Crank,
		Spec.Layout + "_" + Spec.Exhaust, Spec.Layout};
	std::map<std::string, std::string> ByKey;
	const std::string Dir = "Audio/TS/engines/idle";
	for (const std::string& File : List(Dir))
	{
		if (File.size() < 5 || File.substr(File.size() - 4) != ".wav") continue;
		const std::string Base = File.substr(0, File.size() - 4);
		const size_t Cut = Base.rfind('_');
		if (Cut != std::string::npos && Cut > 0 && IsNumber(Base.substr(Cut + 1))) ByKey[Base.substr(0, Cut)] = File;
	}
	for (const std::string& K : Keys)
	{
		auto It = ByKey.find(K);
		if (It == ByKey.end()) continue;
		int R = 44100;
		std::vector<float> S = ReadWav(Read(Dir + "/" + It->second), R);
		if (S.size() < 500) return;
		IdleRec = std::move(S);
		IdleRecRate = R;
		const std::string Base = It->second.substr(0, It->second.size() - 4);
		IdleRecRpm = std::atof(Base.substr(Base.rfind('_') + 1).c_str());
		IdleRecRms = Rms(IdleRec);
		IdleBucket = BakeOrder()[0];
		return;
	}
}

std::vector<float> FBank::MadeLoop(int Layer, double Rpm, int Seed)
{
	// Above a third of the redline each loop is set to rise LevelRise dB an octave from the level there.
	constexpr double LevelRise = 3.0;
	const double From = Spec.Redline * 0.35;
	if (!bLevelRef)
	{
		for (int L = 0; L < Layers; ++L) LevelRef[L] = Rms(RenderLoop(Spec, L, From, 1));
		bLevelRef = true;
	}
	std::vector<float> Out = RenderLoop(Spec, Layer, Rpm, Seed);
	const double Have = Rms(Out);
	if (Rpm <= From || Have < 1e-6)
	{
		// (tickover up a decibel or so: with the hiss gone it sat a little low against the wind and the recorded two-stroke)
		const double Up = 1.0 + 0.15 * (1.0 - SmoothStep(Spec.Idle * 1.2, Spec.Idle * 1.8, Rpm));
		for (float& V : Out) V = (float)(V * Up);
		return Out;
	}
	const double Want = LevelRef[Layer] * std::pow(10.0, LevelRise * std::log2(Rpm / From) / 20.0);
	// (eased in over the first third above it)
	const double G = std::pow(Clamp(Want / Have, 0.4, 3.0), SmoothStep(From, From * 1.33, Rpm));
	for (float& V : Out) V = (float)(V * G);
	return Out;
}

FBank::FPhase FBank::PhaseOf(const std::vector<float>& L, double Rpm, bool bMade) const
{
	constexpr int Points = 128;
	FPhase P;
	P.Rms = Rms(L);
	if (L.empty() || P.Rms < 1e-6) return P;
	P.Fold = !bMade && Spec.Crank == "flat" ? 0.25 : 1.0;
	const double Units = L.size() / (double)(bMade ? Rate : LoopRate) * Rpm / 60.0 * 360.0 / CycleDegrees(Spec) / P.Fold;
	const int Whole = RoundI(Units);
	if (Whole < 1 || std::fabs(Units - Whole) > (P.Fold < 1.0 ? 0.3 : 0.12)) return P;
	P.Turn = (double)L.size() / Whole;
	P.Mean.assign(Points, 0.0f);
	for (int U = 0; U < Whole; ++U)
		for (int I = 0; I < Points; ++I) P.Mean[I] += L[(size_t)((U + (double)I / Points) * P.Turn) % L.size()];
	for (float& V : P.Mean) V = (float)(V / (Whole * P.Rms));
	return P;
}

double FBank::Alike(const FPhase& A, const FPhase& B)
{
	if (A.Turn <= 0.0 || B.Turn <= 0.0 || A.Fold != B.Fold || A.Mean.size() != B.Mean.size() || A.Mean.empty()) return 0.0;
	double D = 0.0;
	for (size_t I = 0; I < A.Mean.size(); ++I) D += (double)A.Mean[I] * B.Mean[I];
	return Clamp(D / A.Mean.size(), -1.0, 1.0);
}

void FBank::TurnTo(FPhase& P, const FPhase& Ref)
{
	if (P.Turn <= 0.0 || Ref.Mean.size() != P.Mean.size()) return;
	const size_t N = P.Mean.size();
	size_t Best = 0;
	double BestD = -1e30;
	for (size_t S = 0; S < N; ++S)
	{
		double D = 0.0;
		for (size_t I = 0; I < N; ++I) D += (double)Ref.Mean[I] * P.Mean[(I + S) % N];
		if (D > BestD) { BestD = D; Best = S; }
	}
	P.At = (double)Best / N;
	std::rotate(P.Mean.begin(), P.Mean.begin() + (std::ptrdiff_t)Best, P.Mean.end());
}

// Recorded loops start wherever they were cut: each is turned to match the one below it (the lowest to the made
// sound, whose crank is known), and off the throttle to on it.
void FBank::PhaseLoops()
{
	const FPhase* Last[Layers] = {&OwnMade, nullptr, nullptr, nullptr};
	for (size_t I = 0; I < Rpms.size(); ++I)
	{
		FBucket& B = *Buckets[I];
		if (!B.bReady) continue;
		for (int L = 0; L < Layers; ++L)
		{
			if (B.Loop[L].empty()) continue;
			FPhase& P = B.Phase[L];
			P = PhaseOf(B.Loop[L], Rpms[I], false);
			const FPhase* Ref = Last[L] ? Last[L] : Last[ExOn];
			if (Ref) TurnTo(P, *Ref);
			if (P.Turn > 0.0) Last[L] = &P;
		}
	}
}

void FBank::Bake()
{
	bStarted = true;
	const auto T0 = std::chrono::steady_clock::now();
	int Done = 0;
	if (!bRecorded)
		for (int I : BakeOrder())
		{
			FBucket& B = *Buckets[I];
			if (B.bReady) continue;   // (a bike's own recorded bucket)
			for (int L = 0; L < Layers; ++L) B.Loop[L] = MadeLoop(L, Rpms[I], I + 1);
			if (bOwn)
			{
				// One exhaust-side sound, as the recording is: the engine side folded in, at the recording's level.
				for (int Side = 0; Side < 2; ++Side)
				{
					std::vector<float>& Ex = B.Loop[Side == 0 ? ExOn : ExOff];
					std::vector<float>& In = B.Loop[Side == 0 ? InOn : InOff];
					for (size_t K = 0; K < Ex.size(); ++K) Ex[K] = (float)((Ex[K] + (K < In.size() ? OwnInFold * In[K] : 0.0)) * (Rpms[I] < OwnLo ? OwnGainLo : OwnGain));
					In.clear();
				}
			}
			if (I == IdleBucket)
			{
				IdleMadeEx = Rms(B.Loop[ExOff]);
				IdleMadeIn = Rms(B.Loop[InOff]);
			}
			for (int L = 0; L < Layers; ++L)
				if (!B.Loop[L].empty()) B.Phase[L] = PhaseOf(B.Loop[L], Rpms[I], true);
			B.bReady = true;
			if (++Done == 2) BakeShots();
		}
	if (Done < 2) BakeShots();
	BakeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count();
	bFinished = true;
}

void FBank::BakeShots()
{
	if (bShotsReady) return;
	for (int I = 0; I < 3; ++I) Starters.push_back(RenderStarter(Spec, Spec.Kick, 1.0, I + 1));
	for (int I = 0; I < 2; ++I) Catches.push_back(RenderCatch(Spec, Spec.Kick, I + 1));
	for (int I = 0; I < 4; ++I) Pops.push_back(RenderPop(Spec, 0.7 + 0.25 * I, I + 1));
	Bangs.push_back(RenderPop(Spec, 2.5, 11));
	Bangs.push_back(RenderPop(Spec, 2.2, 12));
	Cracks.push_back(RenderPop(Spec, 4.0, 21));
	bShotsReady = true;
}

// ---------------------------------------------------------------------------- the voice

namespace
{
constexpr double GainEase = 0.02;
constexpr double IdleHandover[2] = {0.1, 0.6};
constexpr double IdlePitch[2] = {0.85, 1.15};
constexpr int PlayersPerLayer = 4;
constexpr int UpdateEvery = 64;   // samples between the voice working out what it wants
} // namespace

FVoice::FVoice(std::shared_ptr<FBank> InBank, int InOutRate) : BankRef(std::move(InBank)), OutRate(InOutRate)
{
	for (int L = 0; L < Layers; ++L)
		for (int I = 0; I < PlayersPerLayer; ++I)
		{
			FPlayer P;
			P.Layer = L;
			Players.push_back(P);
		}
	Shots.resize(4);
	Rng.seed(Hash(BankRef->Sig));
	IdlePos = BankRef->IdleRec.empty() ? 0.0 : Uni(0.0, (double)BankRef->IdleRec.size() - 2);
}

double FVoice::At(const std::vector<float>& S, double Pos)
{
	const size_t I = (size_t)Pos;
	if (I + 1 >= S.size()) return S.empty() ? 0.0 : S.back();
	const double F = Pos - I;
	return S[I] + (S[I + 1] - S[I]) * F;
}

double FVoice::Round(const std::vector<float>& L, double Pos)
{
	// Four points (Hermite): between two samples in a straight line the top of a pitched-up loop goes dull and gritty.
	const size_t N = L.size(), K = (size_t)Pos;
	const double F = Pos - K;
	const size_t K1 = K + 1 < N ? K + 1 : 0, K2 = K1 + 1 < N ? K1 + 1 : 0;
	const double A = L[K > 0 ? K - 1 : N - 1], B = L[K], C = L[K1], D = L[K2];
	const double C1 = 0.5 * (C - A), C2 = A - 2.5 * B + 2.0 * C - 0.5 * D, C3 = 0.5 * (D - A) + 1.5 * (B - C);
	return ((C3 * F + C2) * F + C1) * F + B;
}

int FVoice::Sounding() const
{
	int N = 0;
	for (const FPlayer& P : Players) N += P.bOn ? 1 : 0;
	return N;
}

void FVoice::PlayShot(const std::vector<std::vector<float>>& From, double Gain, double Pitch)
{
	if (!BankRef->bShotsReady || From.empty()) return;
	FShot* Slot = &Shots[0];
	for (FShot& S : Shots)
		if (!S.S) { Slot = &S; break; }
	Slot->S = &From[std::uniform_int_distribution<size_t>(0, From.size() - 1)(Rng)];
	Slot->Pos = 0.0;
	Slot->Step = Pitch * Rate / OutRate;
	Slot->Gain = Gain;
}

void FVoice::ShiftCrack()
{
	const FSpec& S = BankRef->Spec;
	if (!S.Quickshifter || IsTwoStroke(S)) return;
	const double Hard = Clamp01((Revs / S.Redline - 0.45) / 0.35) * Clamp01((Load - 0.4) / 0.4);
	if (Hard <= 0.05) return;
	PlayShot(BankRef->Pops, Hard * Clamp(0.35 + 0.3 * ExhaustOf(S.Exhaust).Pops, 0.35, 1.0), Uni(1.0, 1.15));
	++ShiftCracks;
}

void FVoice::Catch()
{
	if (BankRef->bShotsReady && !BankRef->Catches.empty())
	{
		PlayShot(BankRef->Catches, 1.0, Uni(0.97, 1.03));
		++Catches;
	}
	CatchT = 0.0;
	Blip = 0.3;
}

// EngineSound._process_body: the loads, the level, the mix, the overrun.
void FVoice::Update(double Dt)
{
	const FBank& B = *BankRef;
	const FSpec& S = B.Spec;
	double Target = std::max(Want.Throttle, Blip);
	if (Want.bCut) Target = std::min(Target, 0.04);
	Load += (Target - Load) * (1.0 - std::exp(-Dt * (Target > Load ? 30.0 : 16.0)));
	Blip = std::max(Blip - Dt * 6.0, 0.0);
	const double Alive = Want.bRunning ? 1.0 : 0.0;
	CatchT += Dt;
	const double Rise = CatchT < 0.3 ? 5.0 : 14.0;
	Level += (Alive - Level) * (1.0 - std::exp(-Dt * (Want.bRunning ? Rise : 4.0)));
	const double Asked = std::max(Want.Rpm, 1.0);
	// The revs follow the game's in about a hundredth of a second, so its frames aren't heard as steps.
	if (Revs <= 0.0) Revs = Asked;
	Revs += (Asked - Revs) * (1.0 - std::exp(-Dt / 0.012));
	const double Rpm = Revs;
	// Each cycle or so a touch quicker or slower: a hundredth at tickover (a lumpy engine more), steadier as the
	// revs and the load come up.
	FlutterIn -= Dt * Rpm / 60.0 * 360.0 / CycleDegrees(S);
	if (FlutterIn <= 0.0)
	{
		const double Lump = S.Cylinders <= 1 ? 1.5 : (S.Cylinders == 2 ? 1.2 : 0.8);
		const double Amp = Lump * (0.0018 + 0.009 * std::exp(-std::max(Rpm - S.Idle, 0.0) / 1200.0)) * Lerp(1.0, 0.6, Clamp01(Load));
		FlutterTo = Clamp(std::normal_distribution<double>(0.0, Amp)(Rng), -2.5 * Amp, 2.5 * Amp);
		FlutterIn = 1.0;
	}
	Flutter += (FlutterTo - Flutter) * (1.0 - std::exp(-Dt * Rpm / 60.0));
	const double Life = Level * Clamp01((Rpm - S.Idle * 0.25) / (S.Idle * 0.5));
	// In the helmet you hear the airbox, behind the bike the pipe; someone else's bike is mostly pipe.
	double Mix[2] = {Lerp(1.0, 0.75, Want.Inside), Lerp(0.7, 1.3, Want.Inside)};
	if (Want.bRemote) { Mix[0] = 1.0; Mix[1] = 0.55; }
	if (B.bExhaustOnly) Mix[0] = std::max(Mix[0], Mix[1]);
	const double Loud = 0.75 + 0.35 * S.Loud;

	// The recorded idle has tickover to itself, crossfading into the made sound as the revs rise.
	double Rec = 0.0;
	const double MadeEx = B.IdleMadeEx.load(), MadeIn = B.IdleMadeIn.load();
	if (!B.IdleRec.empty() && (MadeEx > 0.0 || MadeIn > 0.0))
	{
		const double U = Clamp01((Rpm / S.Idle - 1.0 - IdleHandover[0]) / (IdleHandover[1] - IdleHandover[0]));
		Rec = std::cos(U * Pi * 0.5) * Lerp(1.0, 0.4, Clamp01(Load));
	}
	const double Made = std::sqrt(std::max(1.0 - Rec * Rec, 0.0));
	IdleShare = Rec * Life;
	IdleTarget = 0.0;
	if (IdleShare > 0.0 && B.IdleRecRms > 0.0)
		IdleTarget = IdleShare * std::hypot(MadeEx * Mix[0] * Loud, MadeIn * Mix[1]) / std::max(B.IdleRecRms, 0.001);
	if (B.IdleRecRpm > 0.0)
		IdleStep = Clamp(Clamp(S.Idle / B.IdleRecRpm, IdlePitch[0], IdlePitch[1]) * Rpm / S.Idle, 0.05, 4.0) * B.IdleRecRate / OutRate;

	// The two baked buckets either side of the revs, crossfaded (equal power), each pitched to them;
	// on and off the throttle crossfaded the same way.
	for (FPlayer& P : Players) P.bWanted = false;
	if (Life > 0.001)
	{
		const double L = Clamp01(Load);
		const double WOn = std::sin(L * Pi * 0.5), WOff = std::cos(L * Pi * 0.5);
		for (int Side = 0; Side < 2; ++Side)
		{
			// Side 0 the exhaust, 1 the engine. Each of its two loads takes the buckets either side of the revs that have it.
			struct FPick { int Bucket = -1; double W = 0.0; };
			FPick Picks[2][2];
			double Level2[2] = {0.0, 0.0};
			for (int Off = 0; Off < 2; ++Off)
			{
				const int Layer = Side * 2 + Off;
				int Lo = -1, Hi = -1;
				for (int I = 0; I < (int)B.Rpms.size(); ++I)
				{
					if (!B.Buckets[I]->bReady || B.Buckets[I]->Loop[Layer].empty()) continue;
					if (B.Rpms[I] <= Rpm) Lo = I;
					else if (Hi < 0) Hi = I;
				}
				if (Lo >= 0 && Hi >= 0)
				{
					const double U = std::log(Rpm / B.Rpms[Lo]) / std::log(B.Rpms[Hi] / B.Rpms[Lo]);
					double A = std::cos(U * Pi * 0.5), Z = std::sin(U * Pi * 0.5);
					// Turning together, two loops alike add up to more than two that aren't: held level by how alike they are.
					const FBank::FPhase& Pa = B.Buckets[Lo]->Phase[Layer];
					const FBank::FPhase& Pz = B.Buckets[Hi]->Phase[Layer];
					const double Ra = A * Pa.Rms, Rz = Z * Pz.Rms, Apart = Ra * Ra + Rz * Rz;
					if (Apart > 0.0)
					{
						const double G = Clamp(1.0 / std::sqrt(std::max(1.0 + 2.0 * Ra * Rz * FBank::Alike(Pa, Pz) / Apart, 0.25)), 0.7, 1.5);
						A *= G;
						Z *= G;
						Level2[Off] = Apart;
					}
					Picks[Off][0] = {Lo, A};
					Picks[Off][1] = {Hi, Z};
				}
				else if (Lo >= 0 || Hi >= 0)
				{
					const int One = Lo >= 0 ? Lo : Hi;
					Picks[Off][0] = {One, 1.0};
					Level2[Off] = B.Buckets[One]->Phase[Layer].Rms * B.Buckets[One]->Phase[Layer].Rms;
				}
			}
			double Both = 1.0;
			if (Picks[0][0].Bucket >= 0 && Picks[1][0].Bucket >= 0)
			{
				const double Pon = WOn * WOn * Level2[0], Poff = WOff * WOff * Level2[1];
				const double Rho = FBank::Alike(B.Buckets[Picks[0][0].Bucket]->Phase[Side * 2], B.Buckets[Picks[1][0].Bucket]->Phase[Side * 2 + 1]);
				if (Pon + Poff > 0.0) Both = Clamp(1.0 / std::sqrt(std::max(1.0 + 2.0 * Rho * std::sqrt(Pon * Poff) / (Pon + Poff), 0.25)), 0.7, 1.5);
			}
			for (int Off = 0; Off < 2; ++Off)
				for (const FPick& Pick : Picks[Off])
				{
					const double W = Off ? WOff : WOn;
					if (Pick.Bucket < 0 || W <= 0.001) continue;
					const int Layer = Side * 2 + Off;
					const double G = Pick.W * W * Both * Life * Made * (Side == 0 ? Mix[0] * Loud : Mix[1]);
					const FBank::FPhase& Ph = B.Buckets[Pick.Bucket]->Phase[Layer];
					// Its player: the one on it already, else a free one (or the quietest fading out).
					FPlayer* Use = nullptr;
					for (FPlayer& P : Players)
						if (P.Layer == Layer && P.bOn && P.Bucket == Pick.Bucket) { Use = &P; break; }
					if (!Use)
					{
						if (G < 0.002) continue;
						for (FPlayer& P : Players)
							if (P.Layer == Layer && !P.bOn) { Use = &P; break; }
						if (!Use)
							for (FPlayer& P : Players)
								if (P.Layer == Layer && !P.bWanted && (!Use || P.Gain < Use->Gain)) Use = &P;
						if (!Use) continue;
						Use->bOn = true;
						Use->Bucket = Pick.Bucket;
						Use->Gain = 0.0;
						Use->Mix = 1.0;
						const double Len = (double)B.Buckets[Pick.Bucket]->Loop[Layer].size();
						if (Ph.Turn > 0.0)
						{
							// In at the crank's angle, on any of its cycles.
							const double Units = std::round(Len / Ph.Turn);
							const double Pos = (std::floor(Uni(0.0, Units)) + std::fmod(Crank / Ph.Fold, 1.0) + Ph.At) * Ph.Turn;
							Use->Pos = std::fmod(Pos, Len);
						}
						else
						{
							Use->Pos = Uni(0.0, Len - 1.0);
						}
						Use->HopIn = Uni(0.15, 0.4);
					}
					Use->bWanted = true;
					Use->Target = G;
					// Samples of the loop to one out: with the crank, or by the revs if where it is isn't known.
					Use->Pitch = Ph.Turn > 0.0 ? Rpm * (1.0 + Flutter) / 60.0 * 360.0 / CycleDegrees(S) / Ph.Fold * Ph.Turn / OutRate
						: Rpm * (1.0 + Flutter) / B.Rpms[Pick.Bucket] * B.LoopRate / OutRate;
					// A short loop going round and round is heard as one: every so often it jumps to another of its
					// cycles, at the same crank angle, so what's heard never comes round the same.
					Use->HopIn -= Dt;
					if (Use->HopIn <= 0.0 && Use->Mix >= 1.0)
					{
						Use->HopIn = Uni(0.15, 0.4);
						const double Len = (double)B.Buckets[Pick.Bucket]->Loop[Layer].size();
						const int Whole = Ph.Turn > 0.0 ? RoundI(Len / Ph.Turn * Ph.Fold) : 0;
						if (Whole >= 4)
						{
							// Of three cycles picked, and a little either side of the crank's angle in each (a recorded engine's
							// cycles aren't all quite the same length), the place most like where it is now: no smear as it jumps.
							const std::vector<float>& Lp = B.Buckets[Pick.Bucket]->Loop[Layer];
							const double Cycle = Ph.Turn / Ph.Fold, Unit = Use->Pos / Ph.Turn - Ph.At;
							const double Off0 = std::fmod(Crank / Ph.Fold, 1.0) - (Unit - std::floor(Unit));
							const double Home = Use->Pos + (Off0 - std::round(Off0)) * Ph.Turn;   // (where the crank says it should be)
							double BestAt = Use->Pos, BestLike = -1e30;
							for (int Try = 0; Try < 3; ++Try)
							{
								const double To = Home + std::uniform_int_distribution<int>(1, Whole - 1)(Rng) * Cycle;
								for (int Fine = -6; Fine <= 6; ++Fine)
								{
									const size_t P0 = (size_t)Use->Pos, P1 = (size_t)std::fmod(To + Fine * 0.006 * Cycle + Len, Len), Size = Lp.size();
									double Like = 0.0, Size1 = 1e-9;
									for (size_t K = 0; K < 192; ++K)
									{
										const double X0 = Lp[(P0 + K * 2) % Size], X1 = Lp[(P1 + K * 2) % Size];
										Like += X0 * X1;
										Size1 += X1 * X1;
									}
									Like /= std::sqrt(Size1);
									if (Like > BestLike) { BestLike = Like; BestAt = std::fmod(To + Fine * 0.006 * Cycle + Len, Len); }
								}
							}
							Use->Was = Use->Pos;
							Use->Mix = 0.0;
							Use->Pos = BestAt;
						}
					}
				}
		}
	}
	for (FPlayer& P : Players)
		if (!P.bWanted) P.Target = 0.0;

	// Overrun: the throttle shut with the revs up pops, more from a loud pipe.
	if (Want.bRunning && Want.Throttle < 0.08 && !Want.bCut)
	{
		Overrun += Dt;
		const double PerSec = PopRate(S, Rpm, Overrun);
		if (PerSec > 0.0 && Uni(0.0, 1.0) < PerSec * Dt)
		{
			const double Pops2 = ExhaustOf(S.Exhaust).Pops;
			const double Ex = Mix[0] * std::pow(10.0, 2.0 * (S.Loud - 1.0) / 20.0);
			// ([build 160] a sports engine's big bang: the bank's bangs, never played before)
			if (!B.Bangs.empty() && Uni(0.0, 1.0) < BangShare(S))
			{
				PlayShot(B.Bangs, Uni(0.9, 1.15) * Ex, Uni(0.92, 1.05));
				++Bangs;
			}
			else if (Uni(0.0, 1.0) < 0.04 * Pops2) PlayShot(B.Cracks, Ex, Uni(0.9, 1.1));
			else PlayShot(B.Pops, Uni(0.6, 1.1) * Ex, Uni(0.9, 1.1));
			++Pops;
		}
	}
	else
	{
		Overrun = 0.0;
	}
}

void FVoice::Render(float* Out, int N)
{
	const FBank& B = *BankRef;
	const double Ease = 1.0 - std::exp(-1.0 / (GainEase * OutRate));
	const double HopStep = 1.0 / (0.012 * OutRate);   // the jump's crossfade, 12 ms
	// A stretch at a time (up to the voice's next look at what it wants), each loop run through it in turn.
	for (int From = 0; From < N;)
	{
		if (Block <= 0)
		{
			Update((double)UpdateEvery / OutRate);
			Block = UpdateEvery;
			CrankStep = Revs * (1.0 + Flutter) / 60.0 * 360.0 / CycleDegrees(B.Spec) / OutRate;
		}
		const int Count = std::min(Block, N - From);
		float* To = Out + From;
		Block -= Count;
		From += Count;
		Crank = std::fmod(Crank + CrankStep * Count, 4.0);
		for (FPlayer& P : Players)
		{
			if (!P.bOn) continue;
			if (!P.bWanted && P.Gain < 0.0005)
			{
				P.bOn = false;
				continue;
			}
			const std::vector<float>& L = B.Buckets[P.Bucket]->Loop[P.Layer];
			const double Len = (double)L.size();
			for (int I = 0; I < Count; ++I)
			{
				P.Gain += (P.Target - P.Gain) * Ease;
				// Seamless: the loop's start read on past its end.
				double Y = Round(L, P.Pos);
				if (P.Mix < 1.0)
				{
					Y = Y * P.Mix + Round(L, P.Was) * (1.0 - P.Mix);
					P.Mix += HopStep;
					P.Was += P.Pitch;
					while (P.Was >= Len) P.Was -= Len;
				}
				To[I] += (float)(Y * P.Gain);
				P.Pos += P.Pitch;
				while (P.Pos >= Len) P.Pos -= Len;
			}
		}
		if (!B.IdleRec.empty() && (IdleGain > 0.0005 || IdleTarget > 0.0005))
			for (int I = 0; I < Count; ++I)
			{
				IdleGain += (IdleTarget - IdleGain) * Ease;
				To[I] += (float)(At(B.IdleRec, IdlePos) * IdleGain);
				IdlePos += IdleStep;
				if (IdlePos >= B.IdleRec.size() - 1) IdlePos -= B.IdleRec.size() - 1;
			}
		for (FShot& S : Shots)
			for (int I = 0; I < Count && S.S; ++I)
			{
				To[I] += (float)(At(*S.S, S.Pos) * S.Gain);
				S.Pos += S.Step;
				if (S.Pos >= S.S->size() - 1) S.S = nullptr;
			}
	}
}
} // namespace TorqueEngine
