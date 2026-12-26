// The ride's sound, made sample by sample in plain C++ (no Unreal types, so SimTest can render it):
// the engine as a 270-degree parallel twin (each firing rings the pipe's resonances, the uneven
// 270/450 gaps give the twin its lope), the recorded idle under it at tickover, pops on the
// overrun (deep, occasional, only from a hot exhaust), a gear lever clunk on every change, wind with speed, the rasp of rubber when a tyre
// slides (by how fast it rubs, and the road: dry, wet, gravel, grass) with a recorded squeal as it lets go on a dry road, the drum of the
// tyres over a cattle grid's bars, and moorland birds behind it all, with now and then a bike heard off in a town or a circuit's paddock. Mono, 48 kHz.
#pragma once

#include "EngineSynth.h"

#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace TorqueSound
{
// A mono 16-bit PCM WAV, as floats -1..1 (empty if it isn't one). SampleRate is set from the file.
std::vector<float> ReadWav(const std::vector<uint8_t>& Bytes, int& SampleRate);

struct RideInputs
{
	double Rpm = 950.0;
	double Throttle = 0.0;      // what the engine gets, 0..1
	double Speed = 0.0;         // m/s
	double RearSlide = 0.0;     // 0 gripping .. 1 locked or spinning hard (tarmac only)
	double FrontSlide = 0.0;
	double SideSlide = 0.0;     // sliding sideways, 0..1
	double SlipSpeed = 0.0;     // m/s the rubber is rubbing over the ground (a burnout: the tread's speed, the bike near still)
	int Surface = 0;            // under the tyres off tarmac: 1 gravel, 2 grass (BikeSpec's SURF_*)
	double RoadWet = 0.0;       // the road's water, 0 dry .. 1 soaked (WeatherModel's RoadWet)
	double Grid = 0.0;          // wheels on a cattle grid's bars, 0..2
	bool OnTarmac = true;
	bool Airborne = false;
	double Inside = 0.0;        // 0 heard from behind the bike .. 1 in the rider's helmet
	bool EngineOn = true;       // switched off (or cranking): the engine fades out, the rest plays on
	// The weather (Weather/WeatherModel.h), out in the open: the real wind and its gusts (m/s) blow
	// round you even standing still and add to the rush at speed; rain hisses, and patters on the helmet.
	double AirWind = 0.0, Gust = 0.0;
	double Rain = 0.0;          // 0 dry .. 1 a downpour (RainShow)
	// The place round you on a ride (World/WorldRide's RidePlace), each 0 .. 1: waves on the shore, a
	// beck running, a town's hum and its traffic, sheep bleating and cattle lowing in the fields.
	double Sea = 0.0, Water = 0.0, Town = 0.0, Sheep = 0.0, Cattle = 0.0;
	// [Sound Pack 1] A race circuit near, 0 .. 1 (World/WorldRide's RidePlace): bikes revving in its paddock.
	double Circuit = 0.0;
};

class RideSound
{
public:
	static constexpr int Rate = 48000;

	double IdleRpm = 950.0;
	double Volume = 0.8;
	// The exhaust's heat, 0 cold .. 1 hot: builds over tens of seconds of riding under load and
	// cools slowly. A cold exhaust doesn't pop.
	double Heat = 0.0;
	// Someone else's bike in co-op: no birds (our own bike has them) and only a little wind.
	bool Ambience = true;
	double WindLevel = 1.0;
	// The player's sound settings (Settings > Sound): the engine and exhaust, and the wind and birds.
	double EngineLevel = 1.0, AmbienceLevel = 1.0;

	void SetIdle(std::vector<float> Samples, int SampleRate, double RecordedRpm);
	void AddClunk(std::vector<float> Samples, int SampleRate);
	void SetAmbience(std::vector<float> Samples, int SampleRate);
	// [Sound Pack 1, beenster Nov 24] Recorded takes (Data/Audio/Pack1, Tools/sound_pack1.py): a tyre's
	// squeal, played as a tyre lets go on a dry road over the made rasp; and bikes heard off in the
	// distance, now and then: started up and ticking over a street or two away in a town (Town), revved
	// in the paddock near a race circuit (Circuit). None loaded: none played, the sound as before.
	enum EDistant { DistantTown, DistantCircuit, DistantKinds };
	void AddSqueal(std::vector<float> Samples, int SampleRate);
	void AddDistant(EDistant Kind, std::vector<float> Samples, int SampleRate);

	// The bike's own engine (Torque Shed's EngineSynth, baked for its engine, exhaust, airbox and
	// gearbox): played in place of the made 270 twin and its idle recording once it's set.
	void SetEngine(std::shared_ptr<TorqueEngine::FBank> Bank);
	bool HasEngine() const { return (bool)EngineVoice; }
	// The engine's just caught off the starter (its first ragged firings and the revs flaring).
	void Catch() { if (EngineVoice) EngineVoice->Catch(); StopCrank(); }
	// Turning it over: its recorded starter motor, or its kick start, from here until Catch (or StopCrank, the
	// switch let go). CrankSeconds: how long that takes to the engine firing; 0 with no engine of its own.
	double CrankSeconds() const;
	void TurnOver();
	void StopCrank() { CrankOff = true; }
	bool Cranking() const { return CrankOn; }
	const TorqueEngine::FVoice* EngineSound() const { return EngineVoice.get(); }

	void Set(const RideInputs& In) { Target = In; }
	void GearChange(bool Up);   // the lever, and the ignition cut while it changes

	// N samples into Out (float -1..1).
	void Render(float* Out, int N);

	// For tests: firings so far, pops so far, squeals and distant bikes played.
	int Firings = 0, Pops = 0, Squeals = 0, DistantBikes = 0;

private:
	struct Biquad
	{
		double B0 = 0, B1 = 0, B2 = 0, A1 = 0, A2 = 0, Z1 = 0, Z2 = 0;
		void BandPass(double Freq, double Q);
		void LowPass(double Freq, double Q);
		double Run(double X)
		{
			const double Y = B0 * X + Z1;
			Z1 = B1 * X - A1 * Y + Z2;
			Z2 = B2 * X - A2 * Y;
			return Y;
		}
	};

	RideInputs Target, Now;
	std::mt19937 Rng{12345};
	double Noise() { return std::uniform_real_distribution<double>(-1.0, 1.0)(Rng); }
	double Uniform() { return std::uniform_real_distribution<double>(0.0, 1.0)(Rng); }
	// The pops draw from their own generator, so they don't shift with which recordings loaded.
	std::mt19937 PopRng{2701};
	double PopDice() { return std::uniform_real_distribution<double>(0.0, 1.0)(PopRng); }
	// And the place's sounds (the sea, sheep, cattle) from theirs, so they don't shift with the tyres.
	std::mt19937 PlaceRng{7919};
	double PlaceNoise() { return std::uniform_real_distribution<double>(-1.0, 1.0)(PlaceRng); }
	double PlaceUniform() { return std::uniform_real_distribution<double>(0.0, 1.0)(PlaceRng); }

	// Engine.
	double Crank = 0.0;               // degrees, 0..720
	int NextFire = 0;                 // 0: the firing at 0 degrees, 1: at 270
	double Pulse = 0.0, PulseNoise = 0.0, PulseDecay = 0.0, PulseAmp = 0.0;
	double Cut = 0.0;                 // seconds left of the ignition cut
	double Running = 1.0;             // the engine's share heard, fading as it's switched off or catches
	double Overrun = 0.0;             // seconds since the throttle shut with the revs up
	double DownshiftPop = 0.0;        // seconds left in which a downshift on the overrun can pop
	double SincePop = 1.0;
	// A pop: a low thump (a sine falling in pitch), a dull burst of noise, a short crack on top.
	double PopEnv = 0.0, PopNoiseEnv = 0.0, CrackEnv = 0.0, PopPhase = 0.0, PopFreq = 0.0;
	Biquad Pipe[4], Intake, Crackle, Tone, PopBody;
	double Hp = 0.0, HpIn = 0.0;      // DC block
	double MechPhase = 0.0;

	// Recorded idle, looped with its end crossfaded into its start.
	std::vector<float> Idle;
	double IdleRate = 1.0, IdleRpmRec = 1319.0, IdlePos = 0.0;

	// Clunks (one plays at a time), and the background.
	std::vector<std::vector<float>> Clunks;
	const std::vector<float>* Playing = nullptr;
	double ClunkPos = 0.0, ClunkGain = 0.0;
	int LastClunk = -1;
	std::vector<float> Amb;
	double AmbPos = 0.0;
	// Birds come and go: a few seconds of song, then a long quiet.
	double BirdGain = 0.0, BirdTarget = 0.0, BirdTimer = 6.0;

	// Wind and tyres.
	Biquad WindLp, WindBp, Scrub;
	// A sliding tyre: the rubber's rasp (two wide bands), the carcass's shudder, a rough chirp as it lets
	// go on a dry road, the water's hiss on a wet one, and stones crunching on gravel.
	Biquad SkidLo, SkidHi, SkidBody, SkidChirp, SkidWet, Crunch, CrunchLo, Tear;
	double GrainEnv = 0.0, StoneEnv = 0.0, JudderPhase = 0.0, SlideSlow = 0.0, ChirpEnv = 0.0;
	// The weather's: gusts swelling and dying, rain's hiss and the drops on the helmet.
	double GustPhase = 0.0;
	Biquad RainHiss, RainTick;
	double TickEnv = 0.0;
	// A cattle grid: each bar a knock (the tyre's thud and the steel's ring), as many a second as
	// the speed passes bars.
	Biquad GridThud, GridRing, GridRing2;
	double BarPhase = 0.0, BarEnv = 0.0, BarRingEnv = 0.0;
	// The sound of the place (one sample of it).
	double PlaceSample();
	Biquad SeaLow, SeaHiss, BeckHi, BeckLo, TownLow, TownCar, BleatF1, BleatF2, MooF1, MooF2;
	double WavePhase = 0.3, WavePeriod = 9.0, WaveSize = 0.8;
	double Gurgle = 0.0, GurgleTo = 0.0;
	int GurgleIn = 0;
	double CarT = -1.0, CarLen = 5.0, CarWait = 4.0;
	double BleatT = -1.0, BleatLen = 0.0, BleatF = 400.0, BleatAmp = 0.0, BleatPhase = 0.0;
	double MooT = -1.0, MooLen = 0.0, MooF = 110.0, MooAmp = 0.0, MooPhase = 0.0;

	// [Sound Pack 1] The squeals (one plays at a time) and the distant bikes, on their own generator so
	// the rest doesn't shift with whether they loaded.
	std::vector<std::vector<float>> SquealTakes;
	const std::vector<float>* Squeal = nullptr;
	double SquealPos = 0.0, SquealStep = 1.0, SquealGain = 0.0, SquealRest = 0.0, SquealLevel = 0.0;
	int LastSqueal = -1;
	std::vector<std::vector<float>> DistantTakes[DistantKinds];
	const std::vector<float>* Distant = nullptr;
	double DistantPos = 0.0, DistantStep = 1.0, DistantGain = 0.0, DistantWait = 20.0, DistantCut = 2000.0;
	int LastDistant = -1;
	Biquad DistantLp, DistantLp2;
	std::mt19937 PackRng{1124};
	double PackUniform() { return std::uniform_real_distribution<double>(0.0, 1.0)(PackRng); }
	double DistantSample();

	std::unique_ptr<TorqueEngine::FVoice> EngineVoice;
	std::vector<float> EngineBuf;
	// [better bike sounds, Dec 2026] In the helmet: its shell and padding take the top off the engine. And the
	// chain: a soft whir off the sprockets, its links meeting the teeth, with the road speed.
	std::vector<float> CrankTake;
	double CrankPos = 0.0, CrankStep = 1.0, CrankGain = 0.0;
	bool CrankOn = false, CrankOff = false, CrankKick = false;
	double ShellLp = 0.0, ChainPhase = 0.0;
	Biquad ChainBp;

	void Retune();
	int RetuneIn = 0;
	static std::vector<float> Resample(const std::vector<float>& In, int From);
	static double Sample(const std::vector<float>& S, double Pos);
};
} // namespace TorqueSound
