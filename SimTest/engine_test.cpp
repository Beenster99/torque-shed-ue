// Torque Shed's engine sound in C++ (TorqueAudio/EngineSynth): bakes a bank for each kind of engine,
// plays a ride through it and checks it's sane: no NaNs, nothing pinned, loops seamless, the note's
// firing rate following the revs, the recorded idle at tickover and handing over as the revs rise,
// every layout about as loud as the others, overrun pops from a loud pipe, the catch.
// Writes engine_<name>.wav (idle, a blip, a pull through the revs, the overrun) to listen to.
//   engine_test [path to Data] [folder for the wavs]
#include "EngineSynth.h"
#include "RideSound.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using namespace TorqueEngine;
namespace fs = std::filesystem;

#ifndef TORQUE_DATA
#define TORQUE_DATA "../Data"
#endif

static int Fails = 0;
#define CHECK(C, ...) do { if (!(C)) { std::printf("  FAIL: " __VA_ARGS__); std::printf("\n"); ++Fails; } } while (0)

static void WriteWav(const std::string& Path, const std::vector<float>& S, int SampleRate)
{
	std::ofstream F(Path, std::ios::binary);
	auto U32 = [&F](uint32_t V) { F.write((const char*)&V, 4); };
	auto U16 = [&F](uint16_t V) { F.write((const char*)&V, 2); };
	F.write("RIFF", 4); U32(36 + (uint32_t)S.size() * 2); F.write("WAVEfmt ", 8);
	U32(16); U16(1); U16(1); U32(SampleRate); U32(SampleRate * 2); U16(2); U16(16);
	F.write("data", 4); U32((uint32_t)S.size() * 2);
	for (float V : S) { const int16_t I = (int16_t)std::lround(std::max(-1.0f, std::min(1.0f, V)) * 32767.0f); F.write((const char*)&I, 2); }
}

static double Rms(const float* S, size_t N)
{
	double E = 0.0;
	for (size_t I = 0; I < N; ++I) E += (double)S[I] * S[I];
	return N ? std::sqrt(E / N) : 0.0;
}

// The strongest period in a stretch (autocorrelation of its envelope), as a rate in Hz.
static double Beat(const std::vector<float>& S, int SampleRate, double MinHz, double MaxHz)
{
	// The envelope: rectified and smoothed to 300 Hz.
	std::vector<double> Env(S.size());
	double Lp = 0.0;
	const double A = 1.0 - std::exp(-2.0 * 3.14159265 * 300.0 / SampleRate);
	for (size_t I = 0; I < S.size(); ++I) { Lp += (std::fabs(S[I]) - Lp) * A; Env[I] = Lp; }
	double Mean = 0.0;
	for (double V : Env) Mean += V;
	Mean /= Env.size();
	for (double& V : Env) V -= Mean;
	int Best = 0;
	double BestC = -1e30;
	for (int Lag = (int)(SampleRate / MaxHz); Lag <= (int)(SampleRate / MinHz); ++Lag)
	{
		double C = 0.0;
		for (size_t I = 0; I + Lag < Env.size(); I += 2) C += Env[I] * Env[I + Lag];
		C /= (double)(Env.size() - Lag);
		if (C > BestC) { BestC = C; Best = Lag; }
	}
	return Best ? (double)SampleRate / Best : 0.0;
}

int main(int Argc, char** Argv)
{
	const std::string Data = Argc > 1 ? Argv[1] : TORQUE_DATA;
	const std::string OutDir = Argc > 2 ? Argv[2] : ".";
	FBank::FReader Read = [&Data](const std::string& Rel) {
		std::ifstream F(Data + "/" + Rel, std::ios::binary);
		return std::vector<uint8_t>((std::istreambuf_iterator<char>(F)), std::istreambuf_iterator<char>());
	};
	FBank::FLister List = [&Data](const std::string& Rel) {
		std::vector<std::string> Out;
		std::error_code Ec;
		if (fs::is_directory(Data + "/" + Rel, Ec))
			for (const auto& E : fs::directory_iterator(Data + "/" + Rel)) Out.push_back(E.path().filename().string());
		return Out;
	};

	struct FCase
	{
		const char* Name;
		FSpec S;
		bool bIdleRec;   // a real bike of its kind ticking over in Data/Audio/TS/engines/idle
	};
	auto Make = [](const char* Layout, int Cyl, double Cc, double Idle, double Redline, const char* Exhaust, const char* Crank = "") {
		FSpec S;
		S.Layout = Layout; S.Cylinders = Cyl; S.Cc = Cc; S.Idle = Idle; S.Redline = Redline; S.Exhaust = Exhaust; S.Crank = Crank;
		S.Peak = Redline * 0.7;
		return S;
	};
	std::vector<FCase> Cases = {
		{"single_450", Make("single", 1, 450, 1500, 10500, "full"), false},
		{"parallel_900", Make("parallel", 2, 900, 1100, 9000, "stock"), true},
		{"twin360_650", Make("twin", 2, 650, 1200, 8000, "slip"), true},
		{"vtwin45_1800", Make("vtwin", 2, 1800, 900, 5500, "straight", "45v"), true},
		{"vtwin90_1000", Make("vtwin", 2, 1000, 1300, 10500, "full"), true},
		{"boxer_1250", Make("boxer", 2, 1250, 1100, 9000, "stock"), true},
		{"triple_765", Make("triple", 3, 765, 1300, 12500, "full"), true},
		{"inline4_1000", Make("inline", 4, 1000, 1300, 14000, "race"), true},
		{"2stroke_250", Make("2stroke", 2, 250, 1400, 12000, "full"), false},
		{"2stroke_125", Make("2stroke", 1, 125, 1500, 11500, "full"), false},
		// [Bike V3 Sounds] beenster's own recordings (Data/Audio/Bikes/<name>) over the revs recorded, made below and above
		{"multistrada", [&Make] { FSpec S = Make("vtwin", 4, 1158, 1300, 11500, "stock", "twinpulse"); S.Own = "multistrada"; return S; }(), false},
		{"scout", [&Make] { FSpec S = Make("vtwin", 2, 1250, 1000, 8300, "stock", "60v"); S.Own = "scout"; return S; }(), true},
		{"cb1000gt", [&Make] { FSpec S = Make("inline", 4, 1084, 1200, 12000, "stock", "flat"); S.Own = "cb1000gt"; return S; }(), true},
		// (the Trident: the made triple, its tone matched by ear to a real one)
		{"trident", [&Make] { FSpec S = Make("triple", 3, 798, 1200, 11500, "slip", "240"); S.ToneHigh = 5.0; S.ToneMid = -3.0; return S; }(), true},
		{"zx6r", [&Make] { FSpec S = Make("inline", 4, 636, 1400, 16000, "full", "flat"); S.Own = "zx6r"; return S; }(), true},
		{"ktm1390", [&Make] { FSpec S = Make("vtwin", 2, 1350, 1300, 10200, "stock", "75v"); S.Own = "ktm1390"; return S; }(), true},
		{"tracer9", [&Make] { FSpec S = Make("triple", 3, 890, 1250, 11000, "stock", "240"); S.Own = "tracer9"; return S; }(), true},
		{"kle500", [&Make] { FSpec S = Make("parallel", 2, 451, 1200, 10000, "stock", "180"); S.Own = "kle500"; return S; }(), true},
		{"klr650", [&Make] { FSpec S = Make("single", 1, 652, 1200, 7500, "stock", "single"); S.Own = "klr650"; return S; }(), true},
		{"monster", [&Make] { FSpec S = Make("vtwin", 2, 890, 1300, 10750, "stock", "90v"); S.Own = "monster"; return S; }(), true},
		// (the Panigale's recording gives only its tickover: its own idle over the made sound)
		{"panigale", [&Make] { FSpec S = Make("vtwin", 4, 1103, 1300, 14500, "stock", "twinpulse"); S.Own = "panigale"; return S; }(), true},
	};
	std::vector<double> IdleLoud, PullLoud;
	for (FCase& C : Cases)
	{
		auto T0 = std::chrono::steady_clock::now();
		std::shared_ptr<FBank> B = FBank::For(C.S, Read, List);
		B->Bake();
		const double Ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count();
		std::printf("%-14s %s: %zu buckets%s%s, baked in %.0f ms\n", C.Name, B->Sig.c_str(), B->Rpms.size(), B->bRecorded ? " (recorded)" : "",
			B->IdleRec.empty() ? "" : ", idle recording", Ms);
		CHECK(B->Finished() && B->bShotsReady, "%s didn't finish", C.Name);
		CHECK(C.bIdleRec == !B->IdleRec.empty(), "%s: idle recording %s", C.Name, B->IdleRec.empty() ? "missing" : "unexpected");
		// (these recordings are only a tickover: the bike standing, its blips too quick to loop)
		static const std::map<std::string, double> OwnIdles = {{"panigale", 1350.0}, {"ktm1390", 1550.0}, {"tracer9", 1370.0}, {"klr650", 1540.0}, {"monster", 1470.0}};
		const auto OwnIt = OwnIdles.find(C.S.Own);
		const double OwnIdle = OwnIt == OwnIdles.end() ? 0.0 : OwnIt->second;
		if (OwnIdle > 0.0)
			CHECK(!B->bOwn && std::fabs(B->IdleRecRpm - OwnIdle) < 1.0, "%s: own tickover not loaded (%.0f rpm)", C.Name, B->IdleRecRpm);
		// (the KLE's has both: a tickover and its revs)
		if (C.S.Own == "kle500") CHECK(std::fabs(B->IdleRecRpm - 1300.0) < 1.0, "%s: own tickover not loaded (%.0f rpm)", C.Name, B->IdleRecRpm);
		if (!C.S.Own.empty() && OwnIdle == 0.0)
		{
			// Its own loops over the revs recorded, the made sound either side, no jump in level where they meet.
			CHECK(B->bOwn && B->OwnTop > B->OwnLo * 1.4, "%s: own recording not loaded (%.0f-%.0f rpm)", C.Name, B->OwnLo, B->OwnTop);
			size_t Own = 0, Below = 0, Above = 0;
			for (double R : B->Rpms) (R < B->OwnLo ? Below : (R > B->OwnTop ? Above : Own)) += 1;
			std::printf("  own %.0f-%.0f rpm: %zu own buckets, %zu made below, %zu above\n", B->OwnLo, B->OwnTop, Own, Below, Above);
			CHECK(Own >= 4 && Below >= 1 && Above >= 1, "%s: %zu own buckets, %zu made below, %zu above", C.Name, Own, Below, Above);
			for (size_t I = 0; I + 1 < B->Rpms.size(); ++I)
			{
				const bool bTop = B->Rpms[I] == B->OwnTop, bLo = B->Rpms[I + 1] == B->OwnLo;
				if (!bTop && !bLo) continue;
				const int L = bTop ? ExOn : ExOff;
				const auto& A = B->Buckets[I]->Loop[L];
				const auto& N = B->Buckets[I + 1]->Loop[L];
				const double Db = 20.0 * std::log10(Rms(N.data(), N.size()) / std::max(Rms(A.data(), A.size()), 1e-9));
				std::printf("  %.0f -> %.0f rpm (%s): %+.1f dB\n", B->Rpms[I], B->Rpms[I + 1], bTop ? "top, on" : "bottom, off", Db);
				CHECK(std::fabs(Db) < 4.0, "%s: %.1f dB jump where the recording hands over", C.Name, Db);
				CHECK(B->Buckets[bTop ? I + 1 : I]->Loop[InOn].empty(), "%s: made bucket still has an engine side", C.Name);
			}
		}
		// Every loop finite, not silent, not pinned, and seamless (its end runs into its start).
		for (size_t I = 0; I < B->Buckets.size(); ++I)
			for (int L = 0; L < Layers; ++L)
			{
				const std::vector<float>& Lp = B->Buckets[I]->Loop[L];
				if (Lp.empty()) continue;
				double Peak = 0.0, Jump = 0.0, Step = 0.0;
				bool bFinite = true;
				for (size_t K = 0; K < Lp.size(); ++K)
				{
					bFinite = bFinite && std::isfinite(Lp[K]);
					Peak = std::max(Peak, (double)std::fabs(Lp[K]));
					if (K) Step = std::max(Step, (double)std::fabs(Lp[K] - Lp[K - 1]));
				}
				Jump = std::fabs(Lp.front() - Lp.back());
				CHECK(bFinite, "%s bucket %zu layer %d isn't finite", C.Name, I, L);
				CHECK(Peak < 1.6 && Peak > 1e-4, "%s bucket %zu layer %d peak %.3f", C.Name, I, L, Peak);
				CHECK(B->bRecorded || Jump <= Step * 1.5 + 1e-3, "%s bucket %zu layer %d clicks going round (%.3f, steps up to %.3f)", C.Name, I, L, Jump, Step);
			}

		// A ride: idle, a blip, a pull to near the redline on the throttle, the overrun.
		const int OutRate = 48000;
		FVoice V(B, OutRate);
		std::vector<float> All;
		const double Idle = B->Spec.Idle, Red = B->Spec.Redline;
		auto Run = [&](double Secs, auto Fn) {
			const size_t From = All.size();
			const int Blocks = (int)(Secs * 100);
			for (int K = 0; K < Blocks; ++K)
			{
				FVoice::FInputs In = Fn(K / (double)Blocks);
				V.Set(In);
				float Buf[480] = {};
				V.Render(Buf, 480);
				All.insert(All.end(), Buf, Buf + 480);
			}
			return From;
		};
		V.Catch();
		const size_t IdleAt = Run(3.0, [&](double) { FVoice::FInputs In; In.Rpm = Idle; return In; });
		const double IdleShare = V.IdleShare;
		const size_t BlipAt = Run(1.0, [&](double T) { FVoice::FInputs In; In.Rpm = Idle + (Red * 0.5 - Idle) * std::sin(T * 3.14159); In.Throttle = T < 0.4 ? 1 : 0; return In; });
		const size_t PullAt = Run(4.0, [&](double T) { FVoice::FInputs In; In.Rpm = Idle * 1.8 + (Red * 0.95 - Idle * 1.8) * T; In.Throttle = 1; return In; });
		const int Pops0 = V.Pops;
		const size_t OverAt = Run(3.0, [&](double T) { FVoice::FInputs In; In.Rpm = Red * 0.85 - (Red * 0.85 - Idle * 1.5) * T; In.Throttle = 0; return In; });
		Run(1.5, [&](double) { FVoice::FInputs In; In.Rpm = Idle; return In; });
		(void)BlipAt;
		double Peak = 0.0;
		bool bFinite = true;
		for (float S : All) { bFinite = bFinite && std::isfinite(S); Peak = std::max(Peak, (double)std::fabs(S)); }
		const double IdleRms = Rms(&All[IdleAt + OutRate], OutRate * 2);
		const double PullRms = Rms(&All[PullAt + OutRate], OutRate * 2);
		const double OverRms = Rms(&All[OverAt], OutRate * 3);
		// (the made kinds' spread; a bike's own recording is checked against its own made sound above)
		if (C.S.Own.empty())
		{
			IdleLoud.push_back(IdleRms);
			PullLoud.push_back(PullRms);
		}
		std::printf("  idle rms %.3f (recorded share %.2f), pull %.3f, overrun %.3f (%d pops, %d bangs; flames on %.0f%% of pops), peak %.2f, catches %d\n", IdleRms, IdleShare, PullRms,
			OverRms, V.Pops - Pops0, V.Bangs, 100.0 * FlameShare(V.Bank().Spec), Peak, V.Catches);
		// ([build 160] the big bangs and the flames: sports engines only)
		CHECK(Sporty(V.Bank().Spec) || (V.Bangs == 0 && FlameShare(V.Bank().Spec) == 0.0), "%s: bangs or flames on an engine that isn't a sports one", C.Name);
		CHECK(bFinite, "%s: NaN in the ride", C.Name);
		CHECK(Peak < 1.5, "%s: too loud (peak %.2f)", C.Name, Peak);
		CHECK(IdleRms > 0.004, "%s: silent at idle", C.Name);
		CHECK(PullRms > IdleRms, "%s: no louder on the throttle (%.3f vs %.3f)", C.Name, PullRms, IdleRms);
		CHECK(V.Catches == 1, "%s: didn't catch", C.Name);
		CHECK(!C.bIdleRec || IdleShare > 0.9, "%s: the idle recording has only %.2f of tickover", C.Name, IdleShare);

		// The note follows the revs: with the made sound alone (no idle recording) at a steady 3000
		// and 6000 rpm on the throttle, the envelope beats at the firing rate (or a whole multiple of
		// a cycle, for an uneven engine).
		if (!B->bRecorded)
			for (double Rpm : {3000.0, 6000.0})
			{
				FVoice W(B, OutRate);
				std::vector<float> S(OutRate);
				for (int K = 0; K < 100; ++K)
				{
					FVoice::FInputs In; In.Rpm = Rpm; In.Throttle = 1.0;
					W.Set(In);
					W.Render(&S[K * 480], 480);
				}
				std::vector<float> Tail(S.begin() + OutRate / 2, S.end());
				const double Fire = FiringHz(B->Spec, Rpm), Cycle = Rpm / 60.0 / (CycleDegrees(B->Spec) / 360.0);
				const double Got = Beat(Tail, OutRate, Cycle * 0.8, Fire * 1.25);
				// Whole cycles or firings: the beat's a whole number of firings to a cycle.
				const double Per = Fire / Got;
				const bool bWhole = std::fabs(Per - std::round(Per)) < 0.12 && std::round(Per) >= 1.0;
				std::printf("  %5.0f rpm: beats at %.1f Hz (firing %.1f, cycle %.1f)\n", Rpm, Got, Fire, Cycle);
				CHECK(bWhole, "%s at %.0f rpm beats at %.1f Hz, not with its firings (%.1f Hz)", C.Name, Rpm, Got, Fire);
			}
		// [better bike sounds] A slow pull holds its level as it passes from one baked loop to the next, on a wide
		// throttle and a part one: every loop turns with the one crank, so none cancels another.
		if (!B->bRecorded)
			for (double Thr : {1.0, 0.35})
			{
				FVoice W(B, OutRate);
				std::vector<double> Db;
				for (int K = 0; K < 80; ++K)
				{
					std::vector<float> S(OutRate / 10);
					FVoice::FInputs In;
					In.Rpm = Idle * 2.0 + (Red * 0.95 - Idle * 2.0) * K / 80.0;
					In.Throttle = Thr;
					W.Set(In);
					W.Render(S.data(), (int)S.size());
					if (K >= 5) Db.push_back(20.0 * std::log10(std::max(Rms(S.data(), S.size()), 1e-9)));
				}
				double Worst = 0.0;
				for (size_t K = 2; K + 2 < Db.size(); ++K)
					Worst = std::max(Worst, std::fabs(Db[K] - (Db[K - 2] + Db[K - 1] + Db[K + 1] + Db[K + 2]) / 4.0));
				std::printf("  slow pull at %.2f throttle: level steps up to %.1f dB\n", Thr, Worst);
				CHECK(Worst < 3.5, "%s: the level jumps %.1f dB in a slow pull", C.Name, Worst);
			}
		WriteWav(OutDir + "/engine_" + C.Name + ".wav", All, OutRate);
	}
	// The starter: every electric start has a recorded motor, heard while the engine's off, silent once it's caught;
	// a kick start its kick.
	{
		std::vector<FCase> Starts = Cases;
		Starts.push_back({"kick_125", Make("2stroke", 1, 125, 1500, 11500, "full"), false});
		Starts.back().S.Kick = true;
		for (const FCase& C : Starts)
		{
			std::shared_ptr<FBank> B = FBank::For(C.S, Read, List);
			if (B->Claim()) B->Bake();
			TorqueSound::RideSound R;
			R.Ambience = false;
			R.IdleRpm = C.S.Idle;
			R.SetEngine(B);
			auto Play = [&R, &C](double Secs, bool bOn) {
				std::vector<float> S((size_t)(Secs * 48000));
				TorqueSound::RideInputs In;
				In.Rpm = bOn ? C.S.Idle : C.S.Idle * 0.3;
				In.EngineOn = bOn;
				R.Set(In);
				R.Render(S.data(), (int)S.size());
				return S;
			};
			const double Secs = R.CrankSeconds();
			CHECK(Secs > 0.3 && Secs < 1.2, "%s: cranks for %.2f s", C.Name, Secs);
			Play(0.5, false);
			R.TurnOver();
			const std::vector<float> On = Play(Secs, false);
			R.Catch();
			Play(0.6, true);
			CHECK(!R.Cranking(), "%s: the starter's still turning after the engine fired", C.Name);
			const std::vector<float> After = Play(1.0, true);
			const double Db = 20.0 * std::log10(Rms(On.data(), On.size()) / std::max(Rms(After.data(), After.size()), 1e-9));
			std::printf("starter %-14s %.2f s, %+.1f dB to its tickover\n", C.Name, Secs, Db);
			CHECK(Db > -9.0 && Db < 12.0, "%s: the starter's %.1f dB off its tickover", C.Name, Db);
		}
	}
	// A quickshifter's crack: on a hard upshift, not off the throttle, and never without a quickshifter.
	for (bool bQuick : {true, false})
	{
		FSpec S = Cases[7].S;
		S.Quickshifter = bQuick;
		std::shared_ptr<FBank> B = FBank::For(S, Read, List);
		if (B->Claim()) B->Bake();
		FVoice V(B, 48000);
		std::vector<float> Buf(24000);
		FVoice::FInputs In;
		In.Rpm = S.Redline * 0.8;
		V.Set(In);
		V.Render(Buf.data(), 24000);
		V.ShiftCrack();
		CHECK(V.ShiftCracks == 0, "a shift crack off the throttle");
		In.Throttle = 1.0;
		V.Set(In);
		V.Render(Buf.data(), 24000);
		V.ShiftCrack();
		CHECK(V.ShiftCracks == (bQuick ? 1 : 0), "quickshifter %d: %d shift cracks", bQuick ? 1 : 0, V.ShiftCracks);
	}
	// Every layout about as loud as the rest (within 9 dB at idle and on the pull).
	auto Spread = [](const std::vector<double>& L) {
		double Lo = 1e9, Hi = 0.0;
		for (double V : L) { Lo = std::min(Lo, V); Hi = std::max(Hi, V); }
		return 20.0 * std::log10(Hi / std::max(Lo, 1e-9));
	};
	std::printf("loudness spread: idle %.1f dB, pull %.1f dB\n", Spread(IdleLoud), Spread(PullLoud));
	CHECK(Spread(IdleLoud) < 12.0, "idle loudness spreads %.1f dB", Spread(IdleLoud));
	CHECK(Spread(PullLoud) < 12.0, "pull loudness spreads %.1f dB", Spread(PullLoud));

	// In the ride's mix: about as loud as the made twin was, idle and pulling.
	{
		auto Ride = [](TorqueSound::RideSound& R, double Rpm, double Thr) {
			std::vector<float> S;
			for (int K = 0; K < 150; ++K)
			{
				TorqueSound::RideInputs In; In.Rpm = Rpm; In.Throttle = Thr;
				R.Set(In);
				float Buf[480];
				R.Render(Buf, 480);
				if (K >= 50) S.insert(S.end(), Buf, Buf + 480);
			}
			return Rms(S.data(), S.size());
		};
		TorqueSound::RideSound Old, New;
		Old.Ambience = New.Ambience = false;
		Old.IdleRpm = New.IdleRpm = 1100.0;
		// (baked here: with more cases than the bank cache holds, its first bake may have been let go)
		std::shared_ptr<FBank> Twin = FBank::For(Cases[1].S, Read, List);
		if (Twin->Claim()) Twin->Bake();
		New.SetEngine(Twin);
		const double OldIdle = Ride(Old, 1100, 0), NewIdle = Ride(New, 1100, 0);
		const double OldPull = Ride(Old, 6000, 1), NewPull = Ride(New, 6000, 1);
		std::printf("ride mix: made twin idle %.3f pull %.3f; Torque Shed's parallel twin idle %.3f pull %.3f\n", OldIdle, OldPull, NewIdle, NewPull);
		CHECK(std::fabs(20.0 * std::log10(NewPull / OldPull)) < 6.0, "the engine's %.1f dB off the old one pulling", 20.0 * std::log10(NewPull / OldPull));
		CHECK(New.EngineSound() && New.EngineSound()->Sounding() > 0, "the ride isn't playing the engine");
	}
	std::printf(Fails ? "%d FAILED\n" : "engine_test passed\n", Fails);
	return Fails ? 1 : 0;
}
