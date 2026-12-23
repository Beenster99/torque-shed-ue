// Torque Shed's engine sound (scripts/engine_synth.gd, engine_bank.gd and engine_sound.gd), in plain
// C++ with no Unreal types so SimTest can render it (SimTest/engine_test.cpp).
//
// Nothing is recorded but the idle: every bike's sound is built from how its engine works. Each
// cylinder fires on its own crank angle (a 270 twin's off-beat, a V-twin's lope, a triple's 240
// warble, a flat-plane four's scream, a crossplane's growl), each firing sends a pulse down its
// header which rings at the pipe's length, the pulses meet in the collector and go through the
// silencer (a stock can soaks them up, a straight pipe lets them crack out). The intake side has
// its own pulses through the runners into the airbox, and a mechanical layer of valve ticks, a dry
// clutch's rattle and a two-stroke's ring-ding.
//
// As in Torque Shed the sound is baked: for a ladder of engine speeds (buckets), on the throttle and
// off it, a short seamless loop for the exhaust side and one for the engine side (FBank, on a worker
// thread, the buckets nearest idle first). FVoice plays them, crossfading and pitching between the
// two buckets either side of the revs, with a real bike's idle recorded for each kind of engine
// (Data/Audio/TS/engines/idle) at tickover, pops on the overrun and the engine catching.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <vector>

namespace TorqueEngine
{
constexpr int Rate = 32000;   // the baked loops' rate

// EngineSynth.make_spec's recipe.
struct FSpec
{
	std::string Layout = "parallel";   // single, twin, parallel, vtwin, boxer, triple, inline, 2stroke
	int Cylinders = 2;
	double Cc = 900.0;
	std::string Crank;                 // "" for the layout's usual
	double Idle = 1200.0, Redline = 10000.0, Peak = 0.0;
	std::string Exhaust = "slip";      // stock, slip, full, race, straight
	double Loud = 0.8;
	std::string Intake = "airbox";
	std::string Shift = "click";       // slick, click, clunk
	bool Quickshifter = false, DryClutch = false;
	double Rust = 0.0, Misfire = 0.0;
	bool Kick = false;
	int Valves = 4;
	// [Bike V3 Sounds] The bike's own recorded engine (a folder under Data/Audio/Bikes, from the engine
	// part's "sound"), or "": its loops play up to the revs recorded, the made sound above them.
	std::string Own;
	// [Bike V3 Sounds] A bike's tone, tuned by ear against a real one: dB of a shelf above 2 kHz (the rasp)
	// and of a broad bell at 800 Hz (the honk). 0 leaves the made sound as it is.
	double ToneHigh = 0.0, ToneMid = 0.0;
};

// Fills in what's missing the way make_spec does (the layout from the cylinders, its usual crank,
// the peak at three quarters of the redline, a known exhaust style).
FSpec MakeSpec(FSpec S);
// Everything that changes the baked sound, as a key for sharing banks between bikes.
std::string Signature(const FSpec& S);
bool IsTwoStroke(const FSpec& S);
double CycleDegrees(const FSpec& S);
// [crank degrees into the cycle, header group] for each cylinder.
std::vector<std::pair<double, int>> FiringEvents(const FSpec& S);
double FiringHz(const FSpec& S, double Rpm);
std::vector<double> BucketRpms(const FSpec& S);

// One baked loop: Layer 0 ex_on, 1 ex_off, 2 in_on, 3 in_off, at the bucket's exact rpm (LoopRpm).
std::vector<float> RenderLoop(const FSpec& S, int Layer, double Rpm, int Seed);
double LoopRpm(const FSpec& S, double Rpm);
// A pop on the overrun (Strength 1), a downshift bang (2.5) or a backfire crack (4).
std::vector<float> RenderPop(const FSpec& S, double Strength, int Seed);
// The engine catching off the starter or the kick.
std::vector<float> RenderCatch(const FSpec& S, bool bKick, int Seed);
// Turning it over: on the button, or kicked.
std::vector<float> RenderStarter(const FSpec& S, bool bKick, double Seconds, int Seed);
// [beenster, Dec 2026: "the starter motor is not good"] The recorded starter motor for an electric start
// (Data/Audio/Starters, cut from beenster's own bikes being started): the one off the nearest engine, turned over
// a little slower for a big twin. It runs to the engine firing, and StarterTail seconds of fade after.
struct FStarter
{
	std::string File;
	double Speed = 1.0;
};
constexpr double StarterTail = 0.08;
FStarter StarterFor(const FSpec& S);
// Overrun pops a second at Rpm, OverrunS seconds after the throttle shut (EngineSound.pop_rate).
double PopRate(const FSpec& S, double Rpm, double OverrunS);
// [beenster, build 160: "some of the sports engines should make a big pop/bang and a flame shoot from the
// exhaust"] A revvy engine (a sports bike's: 10,000 rpm or more, or on a race pipe) spits flame with its
// pops. Of its pops, the share that are a big bang (louder, a long flame), and the share of the rest that
// show a flame at the pipe's end; none for the rest of the engines.
bool Sporty(const FSpec& S);
double BangShare(const FSpec& S);
double FlameShare(const FSpec& S);

// A mono 16-bit WAV at any rate (the idle recordings, the recorded loops).
std::vector<float> ReadWav(const std::vector<uint8_t>& Bytes, int& SampleRate);

enum ELayer { ExOn, ExOff, InOn, InOff, Layers };

// One engine's baked sounds, shared by every bike with the same signature.
class FBank
{
public:
	// Reads a file's bytes (the game's: from the project's Data; the tests': from disk). Empty if none.
	using FReader = std::function<std::vector<uint8_t>(const std::string& Rel)>;
	// Lists the files in a folder under Data (names only).
	using FLister = std::function<std::vector<std::string>(const std::string& Rel)>;

	// The bank for this recipe: shared, made (not baked) if it's new. Recordings are looked for
	// under Data/Audio/TS/engines: a folder of recorded loops for the engine (2stroke_1), and its
	// idle (idle/<key>_<rpm>.wav).
	static std::shared_ptr<FBank> For(const FSpec& S, const FReader& Read, const FLister& List);

	explicit FBank(const FSpec& S);
	// Bakes every bucket (idle first) and the one-shots. Any thread, once; Baked() says how far it is.
	void Bake();
	bool Started() const { return bStarted.load(); }
	bool Finished() const { return bFinished.load(); }
	// Claims the bake for the caller (false if someone already has).
	bool Claim() { bool Expect = false; return bStarted.compare_exchange_strong(Expect, true); }

	FSpec Spec;
	std::string Sig;
	std::vector<double> Rpms;
	// [better bike sounds, Dec 2026] Where the crank is in a loop, so every loop playing turns with the one
	// crank: Turn samples to a unit of Fold engine cycles (one; a quarter for a recorded flat-plane four, whose
	// loops are cut to whole firings), crank zero At of a unit in. Turn 0: not known, the loop runs free.
	// Mean is its average unit, turned to crank zero, over the loop's RMS: two loops' means multiplied say
	// how alike they are (how much louder they are together than apart).
	struct FPhase
	{
		double Turn = 0.0, Fold = 1.0, At = 0.0, Rms = 0.0;
		std::vector<float> Mean;
	};
	struct FBucket
	{
		std::array<std::vector<float>, Layers> Loop;
		std::array<FPhase, Layers> Phase;
		std::atomic<bool> bReady{false};
	};
	std::vector<std::unique_ptr<FBucket>> Buckets;
	// One-shots: pop (4), bang (2), crack (1), catch (2), starter (3). Ready once bShotsReady.
	std::vector<std::vector<float>> Pops, Bangs, Cracks, Catches, Starters;
	std::atomic<bool> bShotsReady{false};
	// Its recorded starter motor (StarterFor), at its own rate; empty for a kick start or if it isn't there.
	std::vector<float> StarterRec;
	int StarterRate = Rate;
	double StarterSpeed = 1.0;
	// Recorded loops (2stroke_1): their own rate, the exhaust carrying the whole bike when there
	// are no engine-side ones.
	bool bRecorded = false, bExhaustOnly = false;
	int LoopRate = Rate;
	// [Bike V3 Sounds] The bike's own recording (Spec.Own): its buckets (OwnLo..OwnTop rpm) are ready from
	// the start, each scaled to the made sound's level at its revs; the made ones below and above it bake as
	// usual, their engine side folded into the exhaust (OwnGainLo and OwnGain stay 1: they meet level).
	bool bOwn = false;
	double OwnLo = 0.0, OwnTop = 0.0, OwnGainLo = 1.0, OwnGain = 1.0;
	// A real bike of this kind ticking over, or empty: at its own rate, recorded at IdleRecRpm, its
	// RMS; and the made idle's, exhaust and engine side, off the throttle (once that bucket's baked).
	std::vector<float> IdleRec;
	int IdleRecRate = 44100;
	double IdleRecRpm = 0.0, IdleRecRms = 0.0;
	std::atomic<double> IdleMadeEx{0.0}, IdleMadeIn{0.0};
	int IdleBucket = -1;
	double BakeMs = 0.0;

	std::vector<int> BakeOrder() const;
	// How alike two loops are as they're played (-1 .. 1), 0 if either runs free.
	static double Alike(const FPhase& A, const FPhase& B);

private:
	// A made loop at the bank's levels: RenderLoop, but rising with the revs all the way up as a real engine
	// does (the pipe's own response fell away toward the redline).
	std::vector<float> MadeLoop(int Layer, double Rpm, int Seed);
	std::array<double, Layers> LevelRef{};
	bool bLevelRef = false;
	FPhase OwnMade;   // the made sound at OwnLo
	FPhase PhaseOf(const std::vector<float>& L, double Rpm, bool bMade) const;
	static void TurnTo(FPhase& P, const FPhase& Ref);
	void PhaseLoops();
	std::atomic<bool> bStarted{false}, bFinished{false};
	void LoadRecorded(const std::string& Dir, const FReader& Read, const FLister& List);
	void LoadOwn(const std::string& Dir, const FReader& Read, const FLister& List);
	// The recorded loops in a folder, by rpm: ex_on_<rpm>.wav and the like (their rate into LoopRate).
	std::map<double, std::array<std::vector<float>, Layers>> ReadLoops(const std::string& Dir, const FReader& Read, const FLister& List,
		bool bStandIn = true);   // bStandIn: a side with only on or off the throttle plays it for both
	void LoadIdle(const FReader& Read, const FLister& List);
	void BakeShots();
};

// A bike's engine as you hear it (EngineSound): the bank's loops crossfaded and pitched to the revs
// and throttle, the recorded idle at tickover, overrun pops, the catch. Renders at OutRate, mono.
// Set and Render on the audio thread's side (the caller keeps them on one thread, or locks).
class FVoice
{
public:
	FVoice(std::shared_ptr<FBank> InBank, int InOutRate);

	struct FInputs
	{
		double Rpm = 1000.0;
		double Throttle = 0.0;
		bool bRunning = true;
		double Inside = 0.0;   // 0 heard from behind the bike (the chase camera) .. 1 in the helmet
		bool bRemote = false;  // someone else's bike: mostly pipe
		bool bCut = false;     // the ignition cut for a gear change
	};
	void Set(const FInputs& In) { Want = In; }
	// The engine's just caught (off the starter or the kick).
	void Catch();
	// A quickshifter's cut on a hard upshift: the mixture it didn't burn cracks out of the pipe.
	void ShiftCrack();
	// Adds N samples of the engine to Out.
	void Render(float* Out, int N);

	const FBank& Bank() const { return *BankRef; }
	int Pops = 0, Catches = 0, Bangs = 0;   // (a bang counts as a pop too)
	int ShiftCracks = 0;
	double IdleShare = 0.0;
	int Sounding() const;   // loops playing (tests)

private:
	std::shared_ptr<FBank> BankRef;
	int OutRate;
	FInputs Want;
	std::mt19937 Rng{4242};
	double Uni(double A, double B) { return std::uniform_real_distribution<double>(A, B)(Rng); }

	struct FPlayer
	{
		int Layer = 0, Bucket = -1;
		double Pos = 0.0, Pitch = 1.0, Gain = 0.0, Target = 0.0;
		bool bWanted = false, bOn = false;
		// The jump to another cycle of the loop, crossfaded: where it was, and how far through (1 done).
		double Was = 0.0, Mix = 1.0, HopIn = 0.0;
	};
	std::vector<FPlayer> Players;
	struct FShot
	{
		const std::vector<float>* S = nullptr;
		double Pos = 0.0, Step = 1.0, Gain = 1.0;
	};
	std::vector<FShot> Shots;
	double IdlePos = 0.0, IdleGain = 0.0, IdleStep = 1.0, IdleTarget = 0.0;
	double Load = 0.0, Level = 0.0, Blip = 0.0, CatchT = 1.0, Overrun = 0.0;
	int Block = 0;
	// The one crank every loop turns with (engine cycles, 0 .. 4), the revs it turns at (following the game's,
	// which step once a frame), and their flutter: no engine fires each cycle quite as fast as the last.
	double Crank = 0.0, CrankStep = 0.0, Revs = 0.0, Flutter = 0.0, FlutterTo = 0.0, FlutterIn = 0.0;
	void Update(double Dt);
	void PlayShot(const std::vector<std::vector<float>>& From, double Gain, double Pitch);
	static double At(const std::vector<float>& S, double Pos);
	static double Round(const std::vector<float>& L, double Pos);   // a loop, read smoothly round its join
};
} // namespace TorqueEngine
