// [AI traffic, stage 5] The traffic's sounds: see TrafficSound.h.
#include "Traffic/TrafficSound.h"

#include "Traffic/BikerBrain.h"
#include "Traffic/TrafficCore.h"
#include "Traffic/TrafficHooks.h"
#include "TorqueAudio/TorqueSfx.h"
#include "World/TorqueAIBikers.h"
#include "World/TorqueTraffic.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace TorqueTrafficSoundImpl
{
namespace TT = TorqueTraffic;

// How each kind sounds. Gears: the road speed (m/s) at the top of each gear; the engine's pitch runs from PLow at the
// bottom of a gear to PHigh at the top (the loops are made at about the middle of that), PIdle stood.
struct FVoice
{
	const TCHAR* Engine;
	const TCHAR* Tyres;
	float Db, TyreDb, UnitCm;
	float PIdle, PLow, PHigh;
	std::vector<double> Gears;
	bool bHeavy, bAirBrakes, bDoors;
	float Weight;   // heard as if this many times nearer when choosing who's heard
};

const FVoice& VoiceOf(TT::EKind K)
{
	static const FVoice Car{TEXT("traffic_car"), TEXT("traffic_tyres_car"), -10.0f, -4.0f, 600.0f, 0.62f, 0.72f, 1.32f, {7, 13, 20, 28, 38, 70}, false, false, false, 1.0f};
	static const FVoice Super{TEXT("traffic_car"), TEXT("traffic_tyres_car"), -3.0f, -2.0f, 800.0f, 0.7f, 0.85f, 1.7f, {13, 22, 32, 44, 58, 95}, false, false, false, 1.6f};
	static const FVoice Van{TEXT("traffic_van"), TEXT("traffic_tyres_car"), -8.0f, -3.0f, 700.0f, 0.62f, 0.72f, 1.3f, {6, 12, 19, 27, 36, 60}, false, false, false, 1.1f};
	static const FVoice Lorry{TEXT("traffic_lorry"), TEXT("traffic_tyres_heavy"), -3.0f, -1.0f, 1000.0f, 0.6f, 0.74f, 1.22f, {3, 5, 8, 11, 15, 19, 24, 40}, true, true, false, 1.6f};
	static const FVoice Bus{TEXT("traffic_bus"), TEXT("traffic_tyres_heavy"), -4.0f, -2.0f, 900.0f, 0.62f, 0.75f, 1.25f, {5, 9, 14, 20, 32}, true, true, true, 1.5f};
	static const FVoice Coach{TEXT("traffic_coach"), TEXT("traffic_tyres_heavy"), -5.0f, -1.0f, 900.0f, 0.6f, 0.74f, 1.2f, {4, 7, 11, 16, 22, 28, 40}, true, true, false, 1.5f};
	static const FVoice Tractor{TEXT("traffic_tractor"), TEXT("traffic_tyres_heavy"), -4.0f, -6.0f, 900.0f, 0.65f, 0.8f, 1.2f, {3, 5, 7, 9, 11, 16}, true, false, false, 1.5f};
	static const FVoice Biker{TEXT("traffic_biker_0"), TEXT("traffic_tyres_car"), 0.0f, -8.0f, 800.0f, 0.55f, 0.7f, 1.6f, {10, 16, 22, 28, 34, 60}, false, false, false, 1.8f};
	switch (K)
	{
	case TT::EKind::VanSmall: case TT::EKind::VanPanel: case TT::EKind::VanLuton: return Van;
	case TT::EKind::LorryRigid: case TT::EKind::Artic: return Lorry;
	case TT::EKind::BusSingle: case TT::EKind::BusDouble: return Bus;
	case TT::EKind::Coach: return Coach;
	case TT::EKind::Tractor: return Tractor;
	case TT::EKind::Supercar: return Super;
	case TT::EKind::Biker: return Biker;
	default: return Car;
	}
}

constexpr int32 BikerSounds = 7;   // traffic_biker_0..6 (Data/Audio/Traffic/manifest.json "bikers")

// [179] A biker's engine: its bike model's (ATorqueAIBikers::EngineOf: a sports four, a cruiser's V twin...), by id
// when the models aren't in.
int32 BikerEngine(const UWorld* InWorld, const TT::VehicleView& V)
{
	const int32 E = ATorqueAIBikers::EngineOf(InWorld, V.Id);
	return E >= 0 && E < BikerSounds ? E : int32(V.Id % BikerSounds);
}

FString EngineOf(const UWorld* InWorld, const TT::VehicleView& V)
{
	if (V.Kind == TT::EKind::Biker) return FString::Printf(TEXT("traffic_biker_%d"), BikerEngine(InWorld, V));
	return VoiceOf(V.Kind).Engine;
}

FVector Ue(double X, double Y, double Z) { return FVector(X * 100.0, Z * 100.0, Y * 100.0); }

void Ensure(UWorld* InWorld)
{
	if (!InWorld || InWorld->IsNetMode(NM_DedicatedServer)) return;
	if (TActorIterator<ATorqueTrafficSound>(InWorld)) return;
	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	InWorld->SpawnActor<ATorqueTrafficSound>(ATorqueTrafficSound::StaticClass(), FTransform::Identity, P);
}

const bool GHooked = (TorqueTraffic::Hooks::OnKeep().push_back([](UWorld* InWorld) { Ensure(InWorld); }), true);
} // namespace TorqueTrafficSoundImpl
namespace TTS = TorqueTrafficSoundImpl;

ATorqueTrafficSound::ATorqueTrafficSound()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;   // (after the traffic has moved and the camera with it)
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
	SetReplicates(false);
}

FVector ATorqueTrafficSound::Eye() const
{
	if (const UWorld* InWorld = GetWorld())
		if (const APlayerController* PC = InWorld->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager) return PC->PlayerCameraManager->GetCameraLocation();
			if (const APawn* Pawn = PC->GetPawn()) return Pawn->GetActorLocation();
		}
	return FVector::ZeroVector;
}

float ATorqueTrafficSound::Chance()
{
	Rand ^= Rand << 13;
	Rand ^= Rand >> 17;
	Rand ^= Rand << 5;
	return float(Rand & 0xffffff) / float(0x1000000);
}

void ATorqueTrafficSound::Empty(int32 S, bool bFree)
{
	FSlot& L = Slot[S];
	if (UTorqueSfx* Sfx = UTorqueSfx::Get(this))
		for (int32* Loop : {&L.Engine, &L.Tyres, &L.Wind})
		{
			if (!*Loop) continue;
			if (bFree)
			{
				Sfx->FreeLoop(*Loop);
				*Loop = 0;
			}
			else
			{
				Sfx->SetLoop(*Loop, FString());
			}
		}
	const int32 Engine = L.Engine, Tyres = L.Tyres, Wind = L.Wind;
	L = FSlot();
	if (!bFree)
	{
		L.Engine = Engine;
		L.Tyres = Tyres;
		L.Wind = Wind;
	}
}

void ATorqueTrafficSound::EndPlay(const EEndPlayReason::Type Reason)
{
	for (int32 S = 0; S < Slots; ++S) Empty(S, true);
	Super::EndPlay(Reason);
}

void ATorqueTrafficSound::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	namespace TT = TorqueTraffic;
	UTorqueSfx* Sfx = UTorqueSfx::Get(this);
	const std::vector<TT::VehicleView>* Views = ATorqueTraffic::Views(GetWorld());
	if (!Sfx || !Views || Views->empty())
	{
		for (int32 S = 0; S < Slots; ++S)
			if (Slot[S].Id) Empty(S, false);
		return;
	}
	const double Dt = FMath::Clamp(double(DeltaSeconds), 1e-4, 0.1);
	if (Ears.Num() == 0)
		for (int32 S = 0; S < Slots; ++S)
		{
			USceneComponent* C = NewObject<USceneComponent>(this, *FString::Printf(TEXT("TrafficEar%d"), S));
			C->SetupAttachment(GetRootComponent());
			C->SetUsingAbsoluteLocation(true);
			C->RegisterComponent();
			Ears.Add(C);
		}

	// The listener and how fast it's going (its own Doppler half).
	const FVector At = Eye();
	if (bEyeKnown)
	{
		const FVector Vel = (At - LastEye) / Dt;
		EyeVel = Vel.Size() > 12000.0 ? FVector::ZeroVector : FMath::Lerp(EyeVel, Vel, float(FMath::Min(1.0, Dt * 6.0)));   // (a jump isn't a speed)
	}
	LastEye = At;
	bEyeKnown = true;

	// Who's heard: the nearest, the loud ones weighted nearer; a vehicle keeps its slot while it's still heard.
	struct FCand { int32 I; double Score; };
	std::vector<FCand> Cands;
	Cands.reserve(Views->size());
	for (int32 I = 0; I < int32(Views->size()); ++I)
	{
		const TT::VehicleView& V = (*Views)[size_t(I)];
		const double D = FVector::Dist(TTS::Ue(V.X, V.Y, V.Z), At) / 100.0;
		if (D > HearM) continue;
		Cands.push_back({I, D / TTS::VoiceOf(V.Kind).Weight});
	}
	const size_t Keep = std::min<size_t>(Cands.size(), size_t(Slots));
	std::partial_sort(Cands.begin(), Cands.begin() + Keep, Cands.end(), [](const FCand& A, const FCand& B) { return A.Score < B.Score; });
	Cands.resize(Keep);
	int32 Which[Slots];
	bool bTaken[Slots];
	for (int32 S = 0; S < Slots; ++S) { Which[S] = -1; bTaken[S] = false; }
	std::vector<int32> Unplaced;
	for (const FCand& C : Cands)
	{
		const uint32 Id = (*Views)[size_t(C.I)].Id;
		bool bPlaced = false;
		for (int32 S = 0; S < Slots && !bPlaced; ++S)
			if (Slot[S].Id == Id && !bTaken[S]) { Which[S] = C.I; bTaken[S] = true; bPlaced = true; }
		if (!bPlaced) Unplaced.push_back(C.I);
	}
	for (int32 S = 0; S < Slots; ++S)
		if (!bTaken[S] && Slot[S].Id) Empty(S, false);
	for (const int32 I : Unplaced)
		for (int32 S = 0; S < Slots; ++S)
			if (!bTaken[S])
			{
				Which[S] = I;
				bTaken[S] = true;
				Slot[S].Id = (*Views)[size_t(I)].Id;
				Slot[S].Kind = uint8((*Views)[size_t(I)].Kind);
				break;
			}

	for (int32 S = 0; S < Slots; ++S)
	{
		if (Which[S] < 0) continue;
		const TT::VehicleView& V = (*Views)[size_t(Which[S])];
		const TTS::FVoice& Voice = TTS::VoiceOf(V.Kind);
		FSlot& L = Slot[S];
		const FVector Pos = TTS::Ue(V.X, V.Y + (Voice.bHeavy ? 1.2 : 0.7), V.Z);
		Ears[S]->SetWorldLocation(Pos);
		if (!L.Engine) L.Engine = Sfx->MakeLoop(Ears[S], FVector::ZeroVector, Voice.Db, Voice.UnitCm);
		if (!L.Tyres) L.Tyres = Sfx->MakeLoop(Ears[S], FVector(0, 0, -50.0), Voice.TyreDb, Voice.UnitCm);
		const FString Engine = TTS::EngineOf(GetWorld(), V);
		if (Sfx->LoopSound(L.Engine) != Engine) Sfx->SetLoop(L.Engine, Engine);
		const FString Tyres = Voice.Tyres;
		if (Sfx->LoopSound(L.Tyres) != Tyres) Sfx->SetLoop(L.Tyres, Tyres);

		// Doppler: both ends' speeds along the line between them (m/s; sound at 343).
		const FVector Vel(std::cos(V.Yaw) * V.V * 100.0, std::sin(V.Yaw) * V.V * 100.0, 0.0);
		const FVector Line = (At - Pos).GetSafeNormal();
		const double Towards = FVector::DotProduct(Vel, Line) / 100.0, Away = FVector::DotProduct(EyeVel, Line) / 100.0;
		const double Doppler = FMath::Clamp((343.0 + Away) / FMath::Max(150.0, 343.0 - Towards), 0.75, 1.3);
		L.Doppler += (Doppler - L.Doppler) * FMath::Min(1.0, Dt * 10.0);

		// The gearbox: change up near the top of a gear, down well below the one under it. [179] A biker's by its engine
		// (beenster, 177 co-op ride: "Bikers need to have rev sounds matching their speeds and appropriate sounds for
		// their bike type"): a sports four rung out high through six close gears, a cruiser's twin short-shifted.
		std::vector<double> BikerGears;
		double PIdle = Voice.PIdle, PLow = Voice.PLow, PHigh = Voice.PHigh;
		if (V.Kind == TT::EKind::Biker)
		{
			const TorqueTraffic::Bikers::Revs& Rv = TorqueTraffic::Bikers::RevsOf(TorqueTraffic::Bikers::Engine(TTS::BikerEngine(GetWorld(), V)));
			BikerGears.assign(std::begin(Rv.Gears), std::end(Rv.Gears));
			PIdle = Rv.Idle;
			PLow = Rv.Low;
			PHigh = Rv.High;
		}
		const std::vector<double>& G = V.Kind == TT::EKind::Biker ? BikerGears : Voice.Gears;
		const int32 Top = int32(G.size()) - 1;
		L.Gear = FMath::Clamp(L.Gear, 0, Top);
		if (L.Gear < Top && V.V > G[size_t(L.Gear)] * 0.97) ++L.Gear;
		else if (L.Gear > 0 && V.V < G[size_t(L.Gear - 1)] * 0.8) --L.Gear;
		const double Lo = L.Gear > 0 ? G[size_t(L.Gear - 1)] * 0.8 : 0.0, Hi = G[size_t(L.Gear)];
		const double Frac = FMath::Clamp((V.V - Lo) / FMath::Max(0.5, Hi - Lo), 0.0, 1.0);
		const double Load = FMath::Clamp(V.Accel / 2.5, -1.0, 1.0);
		double Want = V.V < 0.4 ? PIdle : PLow + (PHigh - PLow) * Frac;
		// (a bike's revs answer the throttle more: up on the gas, down shut off)
		Want *= 1.0 + (V.Kind == TT::EKind::Biker ? 0.08 : 0.04) * Load;
		L.Pitch += (Want - L.Pitch) * FMath::Min(1.0, Dt * 9.0);
		Sfx->SetLoopPitch(L.Engine, float(L.Pitch * L.Doppler));
		const double EngineDb = Voice.Db + (V.V < 0.4 ? -5.0 : 0.0) + (Load > 0.0 ? 4.0 * Load : 3.0 * Load) + (V.Braking ? -3.0 : 0.0);
		Sfx->SetLoopDb(L.Engine, float(EngineDb));

		// Tyres: roar with speed, silent stood.
		Sfx->SetLoopPitch(L.Tyres, float(FMath::Clamp(0.55 + V.V / 40.0, 0.55, 1.6) * L.Doppler));
		Sfx->SetLoopDb(L.Tyres, float(V.V < 1.0 ? -60.0 : Voice.TyreDb + FMath::Clamp(20.0 * std::log10(V.V / 20.0), -24.0, 5.0)));

		// The rush of air off a big one going by close and quick.
		const double D = FVector::Dist(Pos, At) / 100.0;
		const bool bRush = Voice.bHeavy && V.V > 12.0 && D < 30.0;
		if (bRush)
		{
			if (!L.Wind) L.Wind = Sfx->MakeLoop(Ears[S], FVector::ZeroVector, -8.0f, 600.0f);
			if (Sfx->LoopSound(L.Wind) != TEXT("traffic_wind")) Sfx->SetLoop(L.Wind, TEXT("traffic_wind"));
			Sfx->SetLoopPitch(L.Wind, float(FMath::Clamp(V.V / 20.0, 0.6, 1.5)));
			Sfx->SetLoopDb(L.Wind, float(-8.0 + FMath::Clamp((V.V - 12.0) * 0.5, 0.0, 8.0)));
		}
		else if (L.Wind && !Sfx->LoopSound(L.Wind).IsEmpty())
		{
			Sfx->SetLoop(L.Wind, FString());
		}

		// One-shots: the air brakes letting go as a big one comes to a stand, a bus's doors once it's stood a while.
		if (V.V > 3.0) { L.bStopSounded = false; L.bDoorsSounded = false; L.Stood = 0.0; }
		if (V.V < 0.3)
		{
			L.Stood += Dt;
			if (!L.bStopSounded && L.LastV >= 0.3 && D < 150.0)
			{
				L.bStopSounded = true;
				if (Voice.bAirBrakes) Sfx->PlayAt(TEXT("traffic_airbrake"), Pos, -4.0f);
			}
			if (Voice.bDoors && !L.bDoorsSounded && L.Stood > 2.5 && D < 80.0)
			{
				L.bDoorsSounded = true;
				if (!V.Hazards && Chance() < 0.4f) Sfx->PlayAt(TEXT("traffic_bus_doors"), Pos, -6.0f);
			}
		}
		L.LastV = V.V;
	}
}
