#include "RideSound.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace TorqueSound
{
namespace
{
constexpr double Pi = 3.14159265358979323846;
// Torque Shed's engine (TorqueEngine::FVoice) to this mix: as loud as the made twin was.
constexpr double EngineGain = 3.5;
// [Sound Pack 1] A recorded squeal (its peak 1) to this mix, at a full slide.
constexpr double SquealMix = 0.8;
// A starter motor (its RMS 0.12) to this mix: a little over the tickover it leads into.
constexpr double StarterMix = 0.42;
// A kick start: from the boot going down to the engine firing.
constexpr double KickSeconds = 0.5;

double Clamp01(double V) { return std::min(std::max(V, 0.0), 1.0); }
double Smooth(double A, double B, double X)
{
	const double T = Clamp01((X - A) / (B - A));
	return T * T * (3.0 - 2.0 * T);
}
double Lerp(double A, double B, double T) { return A + (B - A) * T; }

uint32_t U32(const uint8_t* P) { return P[0] | (P[1] << 8) | (P[2] << 16) | ((uint32_t)P[3] << 24); }
uint16_t U16(const uint8_t* P) { return (uint16_t)(P[0] | (P[1] << 8)); }

// A loop that runs on without a click: its last Fade samples crossfaded into its first.
std::vector<float> MakeLoop(std::vector<float> S, int Fade)
{
	const int N = (int)S.size();
	if (N < Fade * 3) return S;
	std::vector<float> Out(S.begin(), S.end() - Fade);
	for (int I = 0; I < Fade; ++I)
	{
		const double T = (double)I / Fade;
		Out[I] = (float)(S[I] * T + S[N - Fade + I] * (1.0 - T));
	}
	return Out;
}

double Rms(const std::vector<float>& S)
{
	double Sum = 0.0;
	for (float V : S) Sum += V * V;
	return S.empty() ? 0.0 : std::sqrt(Sum / S.size());
}
} // namespace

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
			for (size_t I = 0; I < Frames; ++I)
				Out[I] = (int16_t)U16(Body + I * 2 * Channels) / 32768.0f;   // the first channel
			return Out;
		}
		P += 8 + Len + (Len & 1);
	}
	return Out;
}

void RideSound::Biquad::BandPass(double Freq, double Q)
{
	const double W = 2.0 * Pi * Freq / Rate, Alpha = std::sin(W) / (2.0 * Q), A0 = 1.0 + Alpha;
	B0 = Alpha / A0; B1 = 0.0; B2 = -Alpha / A0;
	A1 = -2.0 * std::cos(W) / A0; A2 = (1.0 - Alpha) / A0;
}

void RideSound::Biquad::LowPass(double Freq, double Q)
{
	const double W = 2.0 * Pi * Freq / Rate, Alpha = std::sin(W) / (2.0 * Q), A0 = 1.0 + Alpha, C = std::cos(W);
	B0 = (1.0 - C) / 2.0 / A0; B1 = (1.0 - C) / A0; B2 = B0;
	A1 = -2.0 * C / A0; A2 = (1.0 - Alpha) / A0;
}

std::vector<float> RideSound::Resample(const std::vector<float>& In, int From)
{
	if (From == Rate || In.empty()) return In;
	const double Step = (double)From / Rate;
	const size_t N = (size_t)((In.size() - 1) / Step);
	std::vector<float> Out(N);
	for (size_t I = 0; I < N; ++I) Out[I] = (float)Sample(In, I * Step);
	return Out;
}

double RideSound::Sample(const std::vector<float>& S, double Pos)
{
	const size_t I = (size_t)Pos;
	if (I + 1 >= S.size()) return S.empty() ? 0.0 : S.back();
	const double F = Pos - I;
	return S[I] + (S[I + 1] - S[I]) * F;
}

void RideSound::SetIdle(std::vector<float> Samples, int SampleRate, double RecordedRpm)
{
	Idle = MakeLoop(Resample(Samples, SampleRate), Rate / 20);
	const double R = Rms(Idle);
	if (R > 1e-6)
		for (float& V : Idle) V = (float)(V * 0.16 / R);   // about as loud as the made sound at tickover
	IdleRpmRec = RecordedRpm;
	IdlePos = 0.0;
}

void RideSound::AddClunk(std::vector<float> Samples, int SampleRate)
{
	std::vector<float> S = Resample(Samples, SampleRate);
	float Peak = 0.0f;
	for (float V : S) Peak = std::max(Peak, std::fabs(V));
	if (Peak > 1e-6f)
		for (float& V : S) V /= Peak;
	Clunks.push_back(std::move(S));
}

void RideSound::SetAmbience(std::vector<float> Samples, int SampleRate)
{
	Amb = MakeLoop(Resample(Samples, SampleRate), Rate);
	const double R = Rms(Amb);
	if (R > 1e-6)
		for (float& V : Amb) V = (float)(V * 0.018 / R);
}

void RideSound::AddSqueal(std::vector<float> Samples, int SampleRate)
{
	std::vector<float> S = Resample(Samples, SampleRate);
	float Peak = 0.0f;
	for (float V : S) Peak = std::max(Peak, std::fabs(V));
	if (S.size() < 1000 || Peak < 1e-6f) return;
	for (float& V : S) V /= Peak;
	SquealTakes.push_back(std::move(S));
}

void RideSound::AddDistant(EDistant Kind, std::vector<float> Samples, int SampleRate)
{
	if (Kind < 0 || Kind >= DistantKinds) return;
	std::vector<float> S = Resample(Samples, SampleRate);
	const double R = Rms(S);
	if (S.size() < 1000 || R < 1e-6) return;
	for (float& V : S) V = (float)(V * 0.12 / R);   // all the takes as loud as each other
	DistantTakes[Kind].push_back(std::move(S));
}

double RideSound::DistantSample()
{
	const double Dt = 1.0 / Rate;
	if (!Distant)
	{
		DistantWait -= Dt;
		if (DistantWait > 0.0) return 0.0;
		const bool Town = !DistantTakes[DistantTown].empty() && Now.Town > 0.15;
		const bool Circ = !DistantTakes[DistantCircuit].empty() && Now.Circuit > 0.05;
		if (!Town && !Circ) { DistantWait = 8.0 + 20.0 * PackUniform(); return 0.0; }
		// Near a circuit its paddock mostly; in a town a bike started up a street or two off.
		const int K = Circ && (!Town || PackUniform() < Now.Circuit / (Now.Circuit + 0.5 * Now.Town)) ? DistantCircuit : DistantTown;
		const std::vector<std::vector<float>>& Pool = DistantTakes[K];
		int I = (int)(PackUniform() * Pool.size()) % (int)Pool.size();
		if (K * 100 + I == LastDistant && Pool.size() > 1) I = (I + 1) % (int)Pool.size();
		LastDistant = K * 100 + I;
		Distant = &Pool[I];
		DistantPos = 0.0;
		DistantStep = 0.95 + 0.1 * PackUniform();   // (not every bike the same)
		const double Near = PackUniform();          // 0 well off .. 1 just over the wall
		DistantGain = (K == DistantCircuit ? 0.55 * Now.Circuit : 0.4 * Now.Town) * Lerp(0.3, 1.0, Near);
		// Further off, duller: the walls and the air take the top off it.
		DistantCut = Lerp(900.0, 3200.0, Near);
		DistantLp.LowPass(DistantCut, 0.7);
		DistantLp2.LowPass(DistantCut * 1.3, 0.7);
		++DistantBikes;
	}
	const double S = DistantLp2.Run(DistantLp.Run(Sample(*Distant, DistantPos)));
	DistantPos += DistantStep;
	if (DistantPos >= Distant->size() - 1)
	{
		const bool WasCircuit = LastDistant >= DistantCircuit * 100;
		Distant = nullptr;
		DistantWait = WasCircuit ? (4.0 + 12.0 * PackUniform()) / std::max(Now.Circuit, 0.3)
			: (45.0 + 90.0 * PackUniform()) / std::max(Now.Town, 0.3);
	}
	// Fainter at speed, where the wind covers it anyway.
	return S * DistantGain * (1.0 - 0.7 * Clamp01(Now.Speed / 20.0));
}

void RideSound::GearChange(bool Up)
{
	Cut = 0.09;
	// Knocking it down a gear with the throttle shut: the revs come up against a shut throttle and
	// unburnt mixture reaches a hot pipe, the moment a stock Speed Twin pops.
	if (!Up && Target.Throttle < 0.15) DownshiftPop = 1.2;
	if (Up && EngineVoice) EngineVoice->ShiftCrack();   // (a quickshifter, driven hard)
	if (Clunks.empty()) return;
	int I = (int)(Uniform() * Clunks.size()) % (int)Clunks.size();
	if (I == LastClunk) I = (I + 1) % (int)Clunks.size();
	LastClunk = I;
	Playing = &Clunks[I];
	ClunkPos = 0.0;
	ClunkGain = Up ? 0.35 : 0.45;
}

void RideSound::Retune()
{
	// The pipe's resonances (a header and a peashooter-ish silencer): fixed, the firings ring them.
	static const double F[4] = {82.0, 165.0, 330.0, 880.0}, Q[4] = {2.2, 2.8, 3.0, 1.8};
	for (int I = 0; I < 4; ++I) Pipe[I].BandPass(F[I], Q[I]);
	Tone.LowPass(140.0, 0.7);
	Intake.BandPass(520.0 + Now.Rpm * 0.05, 1.1);
	Crackle.BandPass(1700.0, 1.2);
	PopBody.LowPass(320.0, 0.8);
	const double Air = std::sqrt(Now.Speed * Now.Speed + 0.5 * Now.AirWind * Now.AirWind);   // the air going past
	ChainBp.BandPass(std::min(700.0 + Now.Speed * 45.0, 3200.0), 1.4);
	WindLp.LowPass(180.0 + Air * 22.0, 0.6);
	WindBp.BandPass(500.0 + Air * 15.0, 0.7);
	RainHiss.BandPass(2600.0, 0.6);
	RainTick.BandPass(4200.0, 2.0);
	SkidLo.BandPass(520.0, 0.8);
	SkidHi.BandPass(1700.0, 0.9);
	SkidBody.LowPass(170.0, 0.8);
	SkidChirp.BandPass(880.0 + 140.0 * std::sin(JudderPhase * 0.013), 2.2);
	SkidWet.BandPass(3600.0, 0.7);
	Crunch.BandPass(1500.0, 1.1);
	CrunchLo.LowPass(320.0, 0.9);
	Tear.BandPass(650.0, 0.7);
	Scrub.LowPass(450.0, 0.7);
	GridThud.LowPass(260.0, 0.9);
	GridRing.BandPass(740.0, 9.0);
	GridRing2.BandPass(1310.0, 11.0);
	SeaLow.LowPass(420.0, 0.6);
	SeaHiss.BandPass(3200.0, 0.5);
	BeckHi.BandPass(1500.0, 1.6);
	BeckLo.BandPass(520.0, 1.2);
	TownLow.LowPass(110.0, 0.7);
	TownCar.LowPass(380.0, 0.8);
	BleatF1.BandPass(850.0, 4.0);
	BleatF2.BandPass(1500.0, 5.0);
	MooF1.BandPass(330.0, 3.0);
	MooF2.BandPass(720.0, 4.0);
}

double RideSound::PlaceSample()
{
	const double Dt = 1.0 / Rate;
	double Out = 0.0;
	// The sea: a wave every 7 to 11 s, its roar building to the break, then the hiss as it draws back.
	if (Now.Sea > 0.002)
	{
		WavePhase += Dt / WavePeriod;
		if (WavePhase >= 1.0)
		{
			WavePhase -= 1.0;
			WavePeriod = 7.0 + 4.0 * PlaceUniform();
			WaveSize = 0.6 + 0.4 * PlaceUniform();
		}
		const double Build = WavePhase < 0.7 ? std::pow(WavePhase / 0.7, 2.0) : std::exp(-(WavePhase - 0.7) * 9.0);
		const double Draw = WavePhase > 0.68 ? std::sin(Pi * Clamp01((WavePhase - 0.68) / 0.32)) : 0.0;
		Out += (SeaLow.Run(PlaceNoise()) * (0.3 + Build) * 0.7 + SeaHiss.Run(PlaceNoise()) * (0.05 + Draw) * 0.35) * WaveSize * Now.Sea * 0.25;
	}
	// A beck: water babbling over stones, its sound jumping every few hundredths of a second.
	if (Now.Water > 0.002)
	{
		if (--GurgleIn <= 0)
		{
			GurgleTo = PlaceUniform();
			GurgleIn = int(Rate * (0.015 + 0.05 * PlaceUniform()));
		}
		Gurgle += (GurgleTo - Gurgle) * 0.004;
		Out += (BeckHi.Run(PlaceNoise()) * (0.3 + Gurgle) + BeckLo.Run(PlaceNoise()) * 0.45) * Now.Water * 0.06;
	}
	// A town: its low hum, and now and then a car going by a street or two off.
	if (Now.Town > 0.002)
	{
		if (CarT < 0.0)
		{
			CarWait -= Dt;
			if (CarWait <= 0.0) { CarT = 0.0; CarLen = 3.5 + 3.0 * PlaceUniform(); }
		}
		double Car = 0.0;
		if (CarT >= 0.0)
		{
			CarT += Dt;
			Car = std::pow(std::sin(Pi * Clamp01(CarT / CarLen)), 2.0);
			if (CarT >= CarLen) { CarT = -1.0; CarWait = (2.0 + 10.0 * PlaceUniform()) / std::max(Now.Town, 0.2); }
		}
		Out += (TownLow.Run(PlaceNoise()) * 0.6 + TownCar.Run(PlaceNoise()) * Car * 1.1) * Now.Town * 0.1;
	}
	// Sheep: a bleat now and then (a lamb's higher), wavering as a sheep's does.
	if (BleatT < 0.0 && PlaceUniform() < Now.Sheep * 0.3 * Dt)
	{
		const bool Lamb = PlaceUniform() < 0.35;
		BleatT = 0.0;
		BleatLen = (Lamb ? 0.4 : 0.55) + 0.5 * PlaceUniform();
		BleatF = (Lamb ? 560.0 : 330.0) + 160.0 * PlaceUniform();
		BleatAmp = 0.3 + 0.7 * PlaceUniform();   // (some near, some across the field)
	}
	if (BleatT >= 0.0)
	{
		BleatT += Dt;
		const double T = BleatT / BleatLen;
		const double Env = Clamp01(BleatT / 0.05) * (T < 0.75 ? 1.0 : Clamp01((1.0 - T) / 0.25));
		const double Trem = 0.55 + 0.45 * std::sin(2.0 * Pi * 8.0 * BleatT);
		BleatPhase += BleatF * (1.0 + 0.03 * std::sin(2.0 * Pi * 8.0 * BleatT) - 0.06 * T) * Dt;
		BleatPhase -= std::floor(BleatPhase);
		const double Voice = 2.0 * BleatPhase - 1.0;
		Out += (BleatF1.Run(Voice) * 1.2 + BleatF2.Run(Voice) * 0.8 + Voice * 0.05) * Env * Trem * BleatAmp * 0.1;
		if (BleatT >= BleatLen) BleatT = -1.0;
	}
	// Cattle: a long low moo, falling at the end.
	if (MooT < 0.0 && PlaceUniform() < Now.Cattle * 0.08 * Dt)
	{
		MooT = 0.0;
		MooLen = 1.2 + 1.0 * PlaceUniform();
		MooF = 95.0 + 35.0 * PlaceUniform();
		MooAmp = 0.3 + 0.7 * PlaceUniform();
	}
	if (MooT >= 0.0)
	{
		MooT += Dt;
		const double T = MooT / MooLen;
		const double Env = Clamp01(MooT / 0.25) * (T < 0.7 ? 1.0 : Clamp01((1.0 - T) / 0.3));
		MooPhase += MooF * (1.0 + 0.08 * Smooth(0.0, 0.3, T) - 0.2 * Smooth(0.6, 1.0, T)) * Dt;
		MooPhase -= std::floor(MooPhase);
		const double Voice = 2.0 * MooPhase - 1.0;
		Out += (MooF1.Run(Voice) * 1.4 + MooF2.Run(Voice) * 0.6 + Voice * 0.08) * Env * MooAmp * 0.1;
		if (MooT >= MooLen) MooT = -1.0;
	}
	// Fainter at speed, where the wind covers it anyway.
	return Out * (1.0 - 0.7 * Clamp01(Now.Speed / 20.0));
}

void RideSound::SetEngine(std::shared_ptr<TorqueEngine::FBank> Bank)
{
	EngineVoice = Bank ? std::make_unique<TorqueEngine::FVoice>(std::move(Bank), Rate) : nullptr;
}

double RideSound::CrankSeconds() const
{
	if (!EngineVoice) return 0.0;
	const TorqueEngine::FBank& B = EngineVoice->Bank();
	if (B.Spec.Kick) return KickSeconds;
	if (B.StarterRec.empty()) return 0.0;
	return std::max(double(B.StarterRec.size()) / B.StarterRate - TorqueEngine::StarterTail, 0.1) / B.StarterSpeed;
}

void RideSound::TurnOver()
{
	if (CrankSeconds() <= 0.0) return;
	const TorqueEngine::FBank& B = EngineVoice->Bank();
	CrankKick = B.Spec.Kick;
	if (CrankKick) CrankTake = B.bShotsReady && !B.Starters.empty() ? B.Starters[(size_t)(Uniform() * B.Starters.size()) % B.Starters.size()]
		: TorqueEngine::RenderStarter(B.Spec, true, 1.0, 1);
	else CrankTake = B.StarterRec;
	CrankStep = CrankKick ? double(TorqueEngine::Rate) / Rate : B.StarterSpeed * B.StarterRate / Rate;
	CrankPos = 0.0;
	CrankGain = CrankKick ? 0.8 : StarterMix;
	CrankOn = true;
	CrankOff = false;
}

void RideSound::Render(float* Out, int N)
{
	if (EngineVoice)
	{
		// The bike's own engine, as Torque Shed plays it.
		TorqueEngine::FVoice::FInputs E;
		E.Rpm = Target.Rpm;
		E.Throttle = Target.Throttle;
		E.Inside = Target.Inside;
		E.bRemote = !Ambience;   // (someone else's bike in co-op: TorqueNetBike turns its birds off)
		E.bCut = Cut > 0.0;
		EngineVoice->Set(E);
		EngineBuf.assign(N, 0.0f);
		EngineVoice->Render(EngineBuf.data(), N);
	}
	const double Kr = 1.0 - std::exp(-1.0 / (Rate * 0.012));   // revs follow in about 12 ms
	const double Kt = 1.0 - std::exp(-1.0 / (Rate * 0.02));
	const double Ks = 1.0 - std::exp(-1.0 / (Rate * 0.05));
	const double PulseFall = std::exp(-1.0 / (Rate * 0.0022));
	const double NoiseFall = std::exp(-1.0 / (Rate * 0.006));
	const double PopFall = std::exp(-1.0 / (Rate * 0.075));
	const double PopNoiseFall = std::exp(-1.0 / (Rate * 0.03));
	const double CrackFall = std::exp(-1.0 / (Rate * 0.005));
	const double PopDrop = std::exp(-1.0 / (Rate * 0.04));
	const double BirdFade = 1.0 - std::exp(-1.0 / (Rate * 2.0));
	const double BarFall = std::exp(-1.0 / (Rate * 0.004));
	const double BarRingFall = std::exp(-1.0 / (Rate * 0.03));
	const double GrainFall = std::exp(-1.0 / (Rate * 0.0025));
	const double StoneFall = std::exp(-1.0 / (Rate * 0.0012));
	const double CrankFall = std::exp(-1.0 / (Rate * 0.02));
	const double ShellK = 1.0 - std::exp(-2.0 * Pi * 2500.0 / Rate);
	const double SquealFollow = 1.0 - std::exp(-1.0 / (Rate * 0.03));
	for (int S = 0; S < N; ++S)
	{
		Now.Rpm += (Target.Rpm - Now.Rpm) * Kr;
		Now.Throttle += (Target.Throttle - Now.Throttle) * Kt;
		Now.Speed += (Target.Speed - Now.Speed) * Ks;
		Now.RearSlide += (Target.RearSlide - Now.RearSlide) * Ks;
		Now.FrontSlide += (Target.FrontSlide - Now.FrontSlide) * Ks;
		Now.SideSlide += (Target.SideSlide - Now.SideSlide) * Ks;
		Now.SlipSpeed += (Target.SlipSpeed - Now.SlipSpeed) * Ks;
		Now.RoadWet += (Target.RoadWet - Now.RoadWet) * Ks * 0.05;
		Now.Surface = Target.Surface;
		Now.Inside += (Target.Inside - Now.Inside) * Ks;
		Now.Grid += (Target.Grid - Now.Grid) * Kt;
		Now.AirWind += (Target.AirWind - Now.AirWind) * Ks * 0.05;   // (the weather changes over seconds)
		Now.Gust += (Target.Gust - Now.Gust) * Ks * 0.05;
		Now.Rain += (Target.Rain - Now.Rain) * Ks * 0.05;
		Now.Sea += (Target.Sea - Now.Sea) * Ks * 0.05;
		Now.Water += (Target.Water - Now.Water) * Ks * 0.05;
		Now.Town += (Target.Town - Now.Town) * Ks * 0.05;
		Now.Circuit += (Target.Circuit - Now.Circuit) * Ks * 0.05;
		Now.Sheep = Target.Sheep;
		Now.Cattle = Target.Cattle;
		Now.OnTarmac = Target.OnTarmac;
		Now.Airborne = Target.Airborne;
		Running += ((Target.EngineOn ? 1.0 : 0.0) - Running) * Kt;
		if (--RetuneIn <= 0) { Retune(); RetuneIn = 256; }

		const double Rpm = std::max(Now.Rpm, 300.0);
		const double Load = Clamp01(Now.Throttle);
		if (Cut > 0.0) Cut -= 1.0 / Rate;
		if (Load < 0.05 && Rpm > 3000.0) Overrun += 1.0 / Rate;
		else Overrun = 0.0;
		if (DownshiftPop > 0.0) DownshiftPop -= 1.0 / Rate;
		SincePop += 1.0 / Rate;
		// The pipe warms with load and revs over about 20 s and cools over a minute and a half.
		const double HeatTo = Clamp01(0.15 + 1.2 * Load * Smooth(1500.0, 5500.0, Rpm) + 0.4 * Smooth(2500.0, 6500.0, Rpm));
		Heat += (HeatTo - Heat) / (Rate * (HeatTo > Heat ? 20.0 : 90.0));

		// The crank turns; a 270-degree twin fires at 0 and 270 of every 720.
		const double Before = Crank;
		Crank += Rpm / 60.0 * 360.0 / Rate;
		const bool Wrapped = Crank >= 720.0;
		if ((NextFire == 1 && Before < 270.0 && Crank >= 270.0) || (NextFire == 0 && Wrapped))
		{
			double Amp = (0.3 + 0.7 * Load) * (1.0 + 0.1 * Noise());
			if (Cut > 0.0) Amp *= 0.12;
			if (Overrun > 0.0)
			{
				Amp = 0.22 * (1.0 + 0.15 * Noise());
				// Pops a second, then shared out over the firings: mostly just after a downshift, a
				// few as the throttle first shuts, now and then on a long run down a hill at high revs.
				const double High = Smooth(3500.0, 6500.0, Rpm);
				double PerSec = 0.2 * High;
				if (Overrun < 1.2) PerSec += 0.6 * High;
				if (DownshiftPop > 0.0) PerSec += 1.8 * Smooth(3000.0, 5500.0, Rpm);
				PerSec *= Smooth(0.4, 0.85, Heat);
				const double Chance = PerSec / std::max(Rpm / 60.0, 1.0);
				if (SincePop > 0.25 && PopDice() < Chance)
				{
					const double Size = 0.7 + 0.3 * PopDice();
					PopEnv = Size;
					PopNoiseEnv = Size;
					CrackEnv = Size * (0.2 + 0.25 * PopDice());
					PopFreq = 95.0 + 35.0 * PopDice();
					PopPhase = 0.0;
					SincePop = 0.0;
					++Pops;
				}
			}
			Pulse = Amp;
			PulseNoise = Amp;
			NextFire = 1 - NextFire;
			++Firings;
		}
		if (Wrapped) Crank -= 720.0;

		const double X = Pulse * (0.55 + 0.45 * Noise());
		Pulse *= PulseFall;
		PulseNoise *= NoiseFall;
		double Ex = Pipe[0].Run(X) * 1.0 + Pipe[1].Run(X) * 0.75 + Pipe[2].Run(X) * 0.45 + Pipe[3].Run(X) * (0.1 + 0.3 * Load);
		Ex = Ex * 2.4 + Tone.Run(X) * 1.6;
		const double In = Intake.Run(Noise()) * PulseNoise * (0.2 + 0.8 * Load);
		double Pop = 0.0;
		if (PopEnv > 1e-4)
		{
			// The thump drops from about 110 Hz toward 50 as the bang leaves the silencers.
			PopFreq = 50.0 + (PopFreq - 50.0) * PopDrop;
			PopPhase += 2.0 * Pi * PopFreq / Rate;
			if (PopPhase > 2.0 * Pi) PopPhase -= 2.0 * Pi;
			Pop = std::sin(PopPhase) * PopEnv * 1.3 + PopBody.Run(Noise()) * PopNoiseEnv * 2.2
				+ Crackle.Run(Noise()) * CrackEnv * 1.2;
			PopEnv *= PopFall;
			PopNoiseEnv *= PopNoiseFall;
			CrackEnv *= CrackFall;
		}

		// At tickover the recording has it, handing over to the made sound as the revs rise.
		double IdleOut = 0.0, Share = 0.0;
		if (!Idle.empty())
		{
			Share = (1.0 - Smooth(IdleRpm * 1.1, IdleRpm * 1.7, Rpm)) * (1.0 - 0.6 * Load);
			const double Pitch = std::min(std::max(IdleRpm / IdleRpmRec, 0.85), 1.15) * Rpm / IdleRpm;
			IdleOut = Sample(Idle, IdlePos);
			IdlePos += Pitch;
			if (IdlePos >= Idle.size() - 1) IdlePos -= Idle.size() - 1;
		}
		const double Engine = EngineVoice ? EngineBuf[S] * EngineGain
			: (Ex * Lerp(1.0, 0.75, Now.Inside) + In * Lerp(0.5, 1.2, Now.Inside)) * (1.0 - Share) + IdleOut * Share + Pop * Lerp(1.0, 0.7, Now.Inside);
		// Through the helmet: the most of what's over about 2.5 kHz stays outside it.
		ShellLp += (Engine - ShellLp) * ShellK;
		const double EngineHeard = Lerp(Engine, ShellLp, 0.65 * Now.Inside) * Running;
		// The starter, gone in a few hundredths as the engine catches or the switch is let go (a kick's lever comes back up).
		double Starter = 0.0;
		if (CrankOn)
		{
			if (CrankOff && !CrankKick) CrankGain *= CrankFall;
			Starter = Sample(CrankTake, CrankPos) * CrankGain * Lerp(1.0, 0.7, Now.Inside);
			CrankPos += CrankStep;
			if (CrankPos >= CrankTake.size() - 1.0 || CrankGain < 1e-4) CrankOn = false;
		}

		// The chain, quietly under it all from a walking pace, a little more with the drive pulling on it: noise
		// swelling with each link that meets a tooth, not a note.
		double Chain = 0.0;
		if (Now.Speed > 0.5 && !Now.Airborne)
		{
			ChainPhase += Now.Speed * 23.0 / Rate;   // (teeth a metre of road, a 45-tooth sprocket on a 17-inch wheel)
			ChainPhase -= std::floor(ChainPhase);
			const double Link = 0.6 + 0.4 * std::cos(2.0 * Pi * ChainPhase);
			Chain = ChainBp.Run(Noise()) * Link * 0.022 * Clamp01(Now.Speed / 12.0) * Lerp(0.7, 1.0, Load) * Lerp(1.0, 0.6, Now.Inside);
		}

		// Wind: rushing at speed, louder in the helmet.
		const double V = Now.Speed;
		// The weather's wind adds to it (a share of it, since it's rarely dead ahead), swelling in its gusts,
		// and is heard standing still too.
		GustPhase += 1.0 / Rate;
		const double Swell = std::sin(GustPhase * 0.83) * 0.6 + std::sin(GustPhase * 0.29 + 1.3) * 0.4;   // -1 .. 1, slow
		const double Gusty = Now.AirWind > 0.1 ? Clamp01((Now.Gust - Now.AirWind) / std::max(Now.AirWind, 2.0)) : 0.0;
		const double Blow = Now.AirWind * (1.0 + 0.5 * Gusty * Swell);
		const double Air = std::sqrt(V * V + 0.5 * Blow * Blow);
		const double Breeze = std::min(std::pow(Blow / 14.0, 1.5), 1.0) * 0.16;
		const double WindAmp = (std::min(std::pow(Air / 35.0, 2.0), 1.6) * Lerp(0.12, 0.32, Now.Inside) + Breeze) * WindLevel;
		const double Wind = (WindLp.Run(Noise()) * 0.8 + WindBp.Run(Noise()) * 0.25) * WindAmp;
		// Rain: a hiss all round, and in the helmet the drops ticking on the visor.
		double RainSound = 0.0;
		if (Now.Rain > 0.001)
		{
			RainSound = RainHiss.Run(Noise()) * Now.Rain * Lerp(0.07, 0.14, Now.Inside) * WindLevel;
			if (Now.Inside > 0.0 && Uniform() < Now.Rain * 260.0 / Rate) TickEnv = 0.5 + 0.5 * Uniform();
			TickEnv *= 0.993;
			RainSound += RainTick.Run(Noise() * TickEnv) * 0.18 * Now.Inside * Now.Rain;
		}

		// Tyres. A sliding tyre is rubber rubbing over the road, not a whistle: broadband friction noise
		// in two wide bands, roughened by stick-slip (the tread grabbing and letting go, many times a
		// second and faster the faster it rubs), the carcass's low shudder, and on a dry road a short,
		// rough chirp as it lets go. Wet: softer, a hiss with the water. Gravel: stones crunching and
		// spitting. Grass: a soft tearing. All by how fast the rubber is rubbing, so a burnout (the bike
		// still, the tread doing 60 km/h) is heard as loud as a skid.
		const double Roll = Clamp01(V / 4.0);
		double Tyre = 0.0;
		double SquealWant = 0.0;   // [Sound Pack 1] how much a squeal playing is heard: a sliding tyre on a dry road
		if (!Now.Airborne)
		{
			const double Rub = Clamp01(Now.SlipSpeed / 8.0);
			const double Slide = Clamp01(std::max(std::max(Now.RearSlide, Now.FrontSlide), Now.SideSlide)) * std::max(Roll, Rub);
			const double Fast = std::sqrt(Clamp01(Now.SlipSpeed / 20.0));   // how hard it's rubbing: brighter and rougher
			SlideSlow += (Slide - SlideSlow) * (1.0 / (Rate * 0.35));
			if (Slide > 0.002)
			{
				// Stick-slip grains: a ragged envelope over the noise.
				if (Uniform() < (90.0 + 70.0 * Now.SlipSpeed) / Rate) GrainEnv = 0.4 + 0.6 * Uniform();
				GrainEnv *= GrainFall;
				JudderPhase += 2.0 * Pi * (16.0 + 1.2 * Now.SlipSpeed) / Rate;
				if (JudderPhase > 2e6) JudderPhase -= 2e6;
				const double Judder = 0.7 + 0.3 * std::sin(JudderPhase) + 0.15 * std::sin(JudderPhase * 2.7);
				const double Rough = 0.55 + GrainEnv * 1.1;
				if (Now.OnTarmac)
				{
					const double Wet = Clamp01(Now.RoadWet);
					const double Friction = (SkidLo.Run(Noise()) * (0.9 - 0.25 * Fast) + SkidHi.Run(Noise()) * (0.35 + 0.55 * Fast)) * Rough;
					const double Body = SkidBody.Run(Noise()) * Judder * 1.6;
					// The chirp: only as the tyre lets go (the slide rising), rough, faint, gone on a wet road.
					const double LetGo = Clamp01((Slide - SlideSlow) * 4.0);
					ChirpEnv += (LetGo - ChirpEnv) * 0.002;
					// [Sound Pack 1] A recorded squeal as the tyre lets go on a dry road, rubbing fast enough (a
					// burnout's spin-up too); a long slide squeals on now and then. Never on a wet road.
					SquealWant = Slide * (1.0 - Wet);
					if (!SquealTakes.empty() && !Squeal && SquealRest <= 0.0 && Wet < 0.4 && Now.SlipSpeed > 3.0)
					{
						const bool Snap = LetGo > 0.3;
						if (Snap || (Slide > 0.45 && PackUniform() < 0.7 / Rate))
						{
							int I = (int)(PackUniform() * SquealTakes.size()) % (int)SquealTakes.size();
							if (I == LastSqueal && SquealTakes.size() > 1) I = (I + 1) % (int)SquealTakes.size();
							LastSqueal = I;
							Squeal = &SquealTakes[I];
							SquealPos = 0.0;
							SquealStep = (0.9 + 0.2 * Fast) * (0.97 + 0.06 * PackUniform());   // higher the faster it rubs
							SquealGain = (Snap ? 1.0 : 0.6) * (0.8 + 0.2 * PackUniform());
							++Squeals;
						}
					}
					// (the made chirp mostly out of the way while a recorded squeal plays)
					const double Chirp = SkidChirp.Run(Noise()) * ChirpEnv * (1.0 - Wet) * Rough * 0.7 * (Squeal ? 0.3 : 1.0);
					const double Hiss = SkidWet.Run(Noise()) * Wet * (0.5 + 0.5 * Rough);
					Tyre = ((Friction + Chirp) * (1.0 - 0.6 * Wet) + Body * (1.0 - 0.4 * Wet) + Hiss * 0.8) * Slide * 0.42;
				}
				else if (Now.Surface == 1)
				{
					// Gravel: stones knocked and spat out, a dense crunch over a low grind.
					if (Uniform() < (250.0 + 120.0 * Now.SlipSpeed) / Rate) StoneEnv = 0.3 + 0.7 * Uniform();
					StoneEnv *= StoneFall;
					Tyre = (Crunch.Run(Noise() * StoneEnv) * 2.2 + CrunchLo.Run(Noise()) * Judder * 0.7 + Tear.Run(Noise()) * 0.25 * Rough) * Slide * 0.36;
				}
				else
				{
					// Grass and mud: a soft tearing and a low thrum.
					Tyre = (Tear.Run(Noise()) * Rough * 0.5 + SkidBody.Run(Noise()) * Judder * 1.4) * Slide * 0.3;
				}
			}
			// Rolling: the tyre's roar on tarmac, a scrub and rumble off it.
			Tyre += Now.OnTarmac ? Scrub.Run(Noise()) * 0.02 * std::min(V / 25.0, 1.5)
				: Scrub.Run(Noise()) * 0.12 * std::min(V / 15.0, 1.5);
		}

		// [Sound Pack 1] The squeal playing, following the slide (gone in a few hundredths once it grips,
		// or leaves the tarmac, or the wheel leaves the ground).
		if (SquealRest > 0.0) SquealRest -= 1.0 / Rate;
		SquealLevel += (Clamp01(SquealWant * 1.6) - SquealLevel) * SquealFollow;
		if (Squeal)
		{
			Tyre += Sample(*Squeal, SquealPos) * SquealGain * SquealLevel * SquealMix;
			SquealPos += SquealStep;
			if (SquealPos >= Squeal->size() - 1 || (SquealLevel < 1e-3 && SquealPos > Rate * 0.05))
			{
				Squeal = nullptr;
				SquealRest = 0.25 + 0.5 * PackUniform();
			}
		}

		// A cattle grid: a knock per bar the tyres cross (bars 0.16 m apart), a thud from the tyre
		// and a ring from the steel, drumming into a buzz at speed.
		double Grid = 0.0;
		if (Now.Grid > 0.02 && !Now.Airborne && V > 0.3)
		{
			BarPhase += V / 0.16 / Rate;
			if (BarPhase >= 1.0)
			{
				BarPhase -= std::floor(BarPhase);
				const double Hit = 0.75 + 0.5 * Uniform();
				BarEnv = std::max(BarEnv, Hit);
				BarRingEnv = std::max(BarRingEnv, Hit * (0.6 + 0.4 * Uniform()));
			}
		}
		if (BarEnv > 1e-4 || BarRingEnv > 1e-4)
		{
			const double Loud = std::min(Now.Grid, 1.5) * Lerp(0.5, 1.0, Clamp01(V / 15.0));
			Grid = (GridThud.Run(Noise()) * BarEnv * 2.2 + (GridRing.Run(Noise()) * 3.0 + GridRing2.Run(Noise()) * 1.6) * BarRingEnv) * Loud * 1.1;
			BarEnv *= BarFall;
			BarRingEnv *= BarRingFall;
		}

		double Lever = 0.0;
		if (Playing)
		{
			Lever = Sample(*Playing, ClunkPos) * ClunkGain;
			ClunkPos += 1.0;
			if (ClunkPos >= Playing->size() - 1) Playing = nullptr;
		}
		double Bg = 0.0;
		if (Ambience && !Amb.empty())
		{
			BirdTimer -= 1.0 / Rate;
			if (BirdTimer <= 0.0)
			{
				const bool Start = BirdTarget < 0.5;
				BirdTarget = Start ? 0.6 + 0.4 * Uniform() : 0.0;
				BirdTimer = Start ? 5.0 + 9.0 * Uniform() : 25.0 + 35.0 * Uniform();
				if (Start && BirdGain < 0.05) AmbPos = Uniform() * (Amb.size() - 1);   // a different stretch each time
			}
			BirdGain += (BirdTarget - BirdGain) * BirdFade;
			if (BirdGain > 1e-4)
			{
				// Fainter at speed, where the wind covers it anyway.
				Bg = Amb[(size_t)AmbPos] * BirdGain * (1.0 - 0.6 * Clamp01(Now.Speed / 20.0));
			}
			AmbPos += 1.0;
			if (AmbPos >= Amb.size()) AmbPos = 0.0;
		}

		const double Place = Ambience ? PlaceSample() + DistantSample() : 0.0;
		double Mix = ((EngineHeard + Starter + Chain) * EngineLevel + (Wind + Bg + RainSound + Place) * AmbienceLevel + Tyre + Grid + Lever) * Volume;
		// DC block, then a soft limit.
		const double Hpo = Mix - HpIn + 0.995 * Hp;
		HpIn = Mix;
		Hp = Hpo;
		Out[S] = (float)std::tanh(Hpo);
	}
}
} // namespace TorqueSound
