#include "World/TorqueTraffic.h"

#include "TorqueBikePawn.h"
#include "Traffic/TrafficHooks.h"
#include "Traffic/TrafficRoads.h"
#include "World/RideCosts.h"
#include "World/TorqueRideWorld.h"
#include "World/WorldRide.h"
#include "Sim/BikeContacts.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Coop/TorqueGameState.h"
#include "Coop/TorqueSettings.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "RenderCore.h"
#include "RHI.h"

#include <algorithm>
#include <cmath>

namespace TorqueTrafficImpl
{
namespace TT = TorqueTraffic;

TArray<TWeakObjectPtr<ATorqueTraffic>>& Live()
{
	static TArray<TWeakObjectPtr<ATorqueTraffic>> Out;   // (weak: nothing held from GC)
	return Out;
}
ATorqueTraffic* Of(const UWorld* InWorld)
{
	for (const TWeakObjectPtr<ATorqueTraffic>& T : Live())
		if (T.IsValid() && T->GetWorld() == InWorld) return T.Get();
	return nullptr;
}
// The ride's frame (m: x east, y up, z south) to Unreal's (cm: x east, y south, z up).
FVector Ue(double X, double Y, double Z) { return FVector(X * 100.0, Z * 100.0, Y * 100.0); }
const FTransform Hidden(FQuat::Identity, FVector(0.0, 0.0, -1.0e7), FVector(0.001));
} // namespace TorqueTrafficImpl
namespace TTR = TorqueTrafficImpl;

ATorqueTraffic::ATorqueTraffic()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Origin"));
	// (the host's: its rails and snapshots go to the crew)
	bReplicates = true;
	bAlwaysRelevant = true;
	SetNetUpdateFrequency(10.0f);
}

void ATorqueTraffic::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ATorqueTraffic, RailKeys);
	DOREPLIFETIME(ATorqueTraffic, Snap);
	DOREPLIFETIME(ATorqueTraffic, SnapTime);
	DOREPLIFETIME(ATorqueTraffic, SnapSeq);
}

void ATorqueTraffic::BeginPlay()
{
	Super::BeginPlay();
	TTR::Live().Add(this);
	bHost = GetNetMode() != NM_Client;
	int32 Count = -1;
	if (FParse::Value(FCommandLine::Get(), TEXT("TorqueTrafficCount="), Count)) ForceCount = FMath::Clamp(Count, 0, TorqueTraffic::Stream::MaxVehicles);
	MakeStream();
	UE_LOG(LogTemp, Log, TEXT("Torque traffic: stood up for the ride (%s%s)"), bHost ? TEXT("host") : TEXT("client, following the host"),
		ForceCount >= 0 ? *FString::Printf(TEXT(", measuring with %d vehicles round each rider: -TorqueTrafficCount"), ForceCount) : TEXT(""));
}

void ATorqueTraffic::EndPlay(const EEndPlayReason::Type Reason)
{
	TTR::Live().RemoveAll([this](const TWeakObjectPtr<ATorqueTraffic>& T) { return !T.IsValid() || T.Get() == this; });
	Super::EndPlay(Reason);
}

void ATorqueTraffic::MakeStream()
{
	Traffic = std::make_unique<TorqueTraffic::Stream>();
	Traffic->Host = bHost;
	Traffic->SeedRng = uint32_t(FPlatformTime::Cycles() | 1u);
	// Out of every player's sight: further than UnseenM from this machine's camera, or behind it. (The host's camera
	// alone: a client's view is near its own bike, which the stream keeps clear round every rider by distance too.)
	TWeakObjectPtr<ATorqueTraffic> Self(this);
	Traffic->Unseen = [Self](double X, double Y, double Z)
	{
		const ATorqueTraffic* T = Self.Get();
		if (!T) return true;
		const UWorld* InWorld = T->GetWorld();
		if (InWorld)
			for (TActorIterator<ATorqueBikePawn> It(const_cast<UWorld*>(InWorld)); It; ++It)
			{
				const FVector P = It->GetActorLocation();
				if (FVector::Dist(P, TTR::Ue(X, Y, Z)) < TorqueTraffic::Stream::UnseenM * 100.0) return false;
			}
		const FVector Cam = T->Eye();
		const FVector To = TTR::Ue(X, Y, Z) - Cam;
		if (To.Size() > TorqueTraffic::Stream::UnseenM * 100.0 * 3.0) return true;
		if (const APlayerController* PC = InWorld ? InWorld->GetFirstPlayerController() : nullptr)
			if (PC->PlayerCameraManager)
			{
				const FVector Look = PC->PlayerCameraManager->GetCameraRotation().Vector();
				return FVector::DotProduct(To.GetSafeNormal(), Look) < 0.1;
			}
		return false;
	};
	for (const std::function<void(TorqueTraffic::Stream&)>& Hook : TorqueTraffic::Hooks::OnStream()) Hook(*Traffic);
}

void ATorqueTraffic::Keep(ATorqueRideWorld* Ride, const std::shared_ptr<TorqueWorld::RidePlan>& InPlan, const FVector2D& RiderAt)
{
	UWorld* InWorld = Ride ? Ride->GetWorld() : nullptr;
	if (!InWorld || !InPlan || !InPlan->Ok) return;
	ATorqueTraffic* T = TTR::Of(InWorld);
	if (!T && InWorld->GetNetMode() != NM_Client)
	{
		FActorSpawnParameters P;
		P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		T = InWorld->SpawnActor<ATorqueTraffic>(ATorqueTraffic::StaticClass(), FTransform::Identity, P);
	}
	if (T)
	{
		if (T->Plan != InPlan)
		{
			// (a new plan, or the ride grown: the rails made again from the new one; vehicles start afresh)
			T->Plan = InPlan;
			if (T->Traffic)
			{
				T->Traffic->Clear();
				for (const FTorqueTrafficRail& R : T->RailKeys) T->Traffic->RemoveRail(R.Id);
				while (!T->Traffic->Rails().empty()) T->Traffic->RemoveRail(T->Traffic->Rails().front()->Id);
			}
			if (T->bHost) T->RailKeys.Reset();
		}
	}
	for (const std::function<void(UWorld*)>& Hook : TorqueTraffic::Hooks::OnKeep()) Hook(InWorld);
	(void)RiderAt;
}

FVector ATorqueTraffic::Eye() const
{
	if (const UWorld* InWorld = GetWorld())
		if (const APlayerController* PC = InWorld->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager) return PC->PlayerCameraManager->GetCameraLocation();
			if (const APawn* Pawn = PC->GetPawn()) return Pawn->GetActorLocation();
		}
	return FVector::ZeroVector;
}

// --- Settings, riders, rails -----------------------------------------------------------------------------------------

void ATorqueTraffic::ReadSettings()
{
	TorqueTraffic::Settings& S = Traffic->Set;
	const ATorqueGameState* GS = GetWorld() ? GetWorld()->GetGameState<ATorqueGameState>() : nullptr;
	const FTorqueSettings& Mine = FTorqueSettings::Get();
	S.On = GS ? GS->bTrafficOn : Mine.bTraffic;
	S.Bikers = GS ? GS->bBikersOn : Mine.bAiBikers;
	S.Amount = GS ? double(GS->TrafficAmount) : double(Mine.TrafficAmount);
	S.Speed = GS ? double(GS->TrafficSpeed) : double(Mine.TrafficSpeed);
	S.Hour = GS && GS->GetHour() >= 0.0f ? double(GS->GetHour()) : 12.0;
	S.Cap = Cap;
	S.Force = -1;
	if (ForceCount >= 0)
	{
		// (the frame rate measurement: on, exactly so many, no governor)
		S.On = true;
		S.Force = ForceCount;
		S.Cap = 1000;
		S.Hour = 12.0;
	}
	// The kinds drawn here: cars always (the parked cars' models); the rest once stage 5's models are in.
	uint32_t Kinds = 0;
	for (int32 K = 0; K < int32(TorqueTraffic::EKind::Count); ++K)
	{
		const TorqueTraffic::EKind Kind = TorqueTraffic::EKind(K);
		const bool bCar = Kind == TorqueTraffic::EKind::Hatchback || Kind == TorqueTraffic::EKind::Saloon || Kind == TorqueTraffic::EKind::Estate
			|| Kind == TorqueTraffic::EKind::Suv || Kind == TorqueTraffic::EKind::Supercar || Kind == TorqueTraffic::EKind::VanSmall;
		if (bCar || Kind == TorqueTraffic::EKind::Biker) Kinds |= 1u << uint32_t(K);
	}
	S.Kinds = Kinds;
}

void ATorqueTraffic::GatherRiders(std::vector<TorqueTraffic::Rider>& Out) const
{
	Out.clear();
	for (TActorIterator<ATorqueBikePawn> It(GetWorld()); It; ++It)
	{
		const ATorqueBikePawn* Bike = *It;
		if (!Bike || Bike->IsHidden()) continue;
		const FVector P = Bike->GetActorLocation();
		const FVector V = Bike->GetVelocity();
		TorqueTraffic::Rider R;
		R.Id = int32(Bike->GetUniqueID() & 0x3fffffff);
		R.X = P.X / 100.0;
		R.Z = P.Y / 100.0;
		R.Y = P.Z / 100.0;
		R.Vx = V.X / 100.0;
		R.Vz = V.Y / 100.0;
		R.Gesture = Bike->IsNodding() || Bike->IsWaving();
		Out.push_back(R);
	}
}

void ATorqueTraffic::KeepRails(const std::vector<TorqueTraffic::Rider>& Riders)
{
	// Each rider on a rail of the road it is on: the one it is on already while it stays on it, else one made for the
	// road it has come onto (the same rail as another rider's where that one is it). Rails nobody is on and no vehicle
	// is on are let go.
	for (const TorqueTraffic::Rider& R : Riders)
	{
		int32 OnRail = -1;
		// (a rider's own road's rail before a side road's that runs along it for a while)
		for (int32 Pass = 0; Pass < 2 && OnRail < 0; ++Pass)
			for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : Traffic->Rails())
			{
				double S = 0.0, Left = 0.0;
				if (Ra->Feeder == (Pass == 0)) continue;
				if (Ra->Project(R.X, R.Z, 8.0, S, Left) && std::fabs(Left) < Ra->At(S).Half + 3.0)
				{
					OnRail = Ra->Id;
					break;
				}
			}
		if (OnRail < 0)
		{
			TorqueTraffic::Rail Made;
			if (TorqueTraffic::RailFor(*Plan, R.X, R.Z, Made))
			{
				for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : Traffic->Rails())
					if (Ra->Key == Made.Key) OnRail = Ra->Id;
				if (OnRail < 0)
				{
					OnRail = Traffic->AddRail(std::move(Made)).Id;
					UE_LOG(LogTemp, Log, TEXT("Torque traffic: a rail for the road a rider is on (%.1f km, %d points)"),
						(Traffic->RailOf(OnRail)->SMax() - Traffic->RailOf(OnRail)->SMin()) / 1000.0, int32(Traffic->RailOf(OnRail)->Pts.size()));
				}
			}
		}
		if (OnRail >= 0) Traffic->SetRiderRail(R.Id, OnRail);
	}
	// [stage 4] The side roads off each rider's road within 800 m, so traffic comes out of junctions: one more each time
	// (each takes a few ms to make), at most FeedersMost kept.
	if (Traffic->Set.On)
	{
		int32 Feeders = 0;
		std::vector<std::string> Have;
		for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : Traffic->Rails())
		{
			Have.push_back(Ra->Key);
			Feeders += Ra->Feeder ? 1 : 0;
		}
		// (full: the farthest with nothing on it, over 900 m from every rider, let go to make room)
		while (Feeders >= FeedersMost)
		{
			int32 Worst = -1;
			double WorstD = -1.0;
			for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : Traffic->Rails())
			{
				if (!Ra->Feeder) continue;
				bool bUsed = false;
				for (const TorqueTraffic::Vehicle& V : Traffic->Vehicles()) bUsed = bUsed || V.Rail == Ra->Id;
				if (bUsed) continue;
				double NearM = 1e18;
				for (const TorqueTraffic::Rider& R : Riders)
				{
					double S = 0.0, Left = 0.0;
					if (Ra->Project(R.X, R.Z, 3000.0, S, Left)) NearM = std::min(NearM, std::fabs(Left));
				}
				if (NearM > WorstD)
				{
					WorstD = NearM;
					Worst = Ra->Id;
				}
			}
			if (Worst < 0 || WorstD < 900.0) break;
			Traffic->RemoveRail(Worst);
			--Feeders;
		}
		for (const TorqueTraffic::Rider& R : Riders)
		{
			if (Feeders >= FeedersMost) break;
			for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : Traffic->Rails())
			{
				double S = 0.0, Left = 0.0;
				if (Ra->Feeder || !Ra->Project(R.X, R.Z, 8.0, S, Left)) continue;
				std::vector<TorqueTraffic::Rail> Made;
				TorqueTraffic::FeedersFor(*Plan, *Ra, S, 800.0, 1, Have, Made);
				for (TorqueTraffic::Rail& F : Made)
				{
					Have.push_back(F.Key);
					Traffic->AddRail(std::move(F));
					++Feeders;
				}
				break;
			}
		}
	}
	// (let go: no rider within 1.5 km of it and nothing on it)
	std::vector<int> Gone;
	for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : Traffic->Rails())
	{
		bool bUsed = false;
		for (const TorqueTraffic::Vehicle& V : Traffic->Vehicles()) bUsed = bUsed || V.Rail == Ra->Id;
		for (const TorqueTraffic::Rider& R : Riders)
		{
			double S = 0.0, Left = 0.0;
			bUsed = bUsed || Ra->Project(R.X, R.Z, 1500.0, S, Left);
		}
		if (!bUsed) Gone.push_back(Ra->Id);
	}
	for (int Id : Gone) Traffic->RemoveRail(Id);
	// (the crew's copy of what they are made of)
	TArray<FTorqueTrafficRail> Keys;
	for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : Traffic->Rails())
	{
		FTorqueTrafficRail K;
		K.Id = Ra->Id;
		K.Key = UTF8_TO_TCHAR(Ra->Key.c_str());
		Keys.Add(K);
	}
	bool bSame = Keys.Num() == RailKeys.Num();
	for (int32 I = 0; bSame && I < Keys.Num(); ++I) bSame = Keys[I].Id == RailKeys[I].Id && Keys[I].Key == RailKeys[I].Key;
	if (!bSame) RailKeys = Keys;
}

void ATorqueTraffic::FollowHost()
{
	// A client: the host's rails made here from their keys (once their roads are laid here), then its latest snapshot.
	for (const FTorqueTrafficRail& K : RailKeys)
		if (!Traffic->RailOf(K.Id))
		{
			TorqueTraffic::Rail Made;
			if (TorqueTraffic::RailFromKey(*Plan, TCHAR_TO_UTF8(*K.Key), Made))
			{
				Made.Id = K.Id;
				Traffic->AddRail(std::move(Made));
			}
		}
	std::vector<int> Gone;
	for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : Traffic->Rails())
		if (!RailKeys.ContainsByPredicate([&Ra](const FTorqueTrafficRail& K) { return K.Id == Ra->Id; })) Gone.push_back(Ra->Id);
	for (int Id : Gone) Traffic->RemoveRail(Id);
	if (SnapSeq != SeenSeq)
	{
		SeenSeq = SnapSeq;
		const ATorqueGameState* GS = GetWorld() ? GetWorld()->GetGameState<ATorqueGameState>() : nullptr;
		const double Late = GS ? FMath::Clamp(GS->GetServerWorldTimeSeconds() - double(SnapTime), 0.0, 1.0) : 0.0;
		const std::vector<float> In(Snap.GetData(), Snap.GetData() + Snap.Num());
		Traffic->Unpack(In, Late);
	}
}

// --- The governor ----------------------------------------------------------------------------------------------------

void ATorqueTraffic::Govern(float Dt)
{
	// The frame's longest part: the game thread, the drawing thread or the GPU (not the whole frame: a frame cap or
	// VSync holds that at its rate whatever the work), smoothed over about half a second.
	const double GameMs = FPlatformTime::ToMilliseconds(GGameThreadTime);
	const double RenderMs = FPlatformTime::ToMilliseconds(GRenderThreadTime);
	const double GpuMs = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
	const double Now = FMath::Max3(GameMs, RenderMs, GpuMs);
	FrameMs = FrameMs <= 0.0 ? Now : FMath::Lerp(FrameMs, Now, FMath::Clamp(double(Dt) * 2.0, 0.0, 1.0));
	const int32 Out = int32(Traffic->Vehicles().size());
	if (FrameMs > BudgetMs)
	{
		OverFor += Dt;
		UnderFor = 0.0;
		// Over for a second: two fewer let out (from however many are out now), again each second it stays over.
		if (OverFor >= 1.0)
		{
			OverFor = 0.0;
			const int32 Was = Cap;
			Cap = FMath::Max(0, FMath::Min(Cap, Out) - 2);
			if (Cap != Was) UE_LOG(LogTemp, Log, TEXT("Torque traffic: frame %.1f ms over its %.1f ms budget: at most %d vehicles"), FrameMs, BudgetMs, Cap);
		}
	}
	else if (FrameMs < BudgetMs * 0.8)
	{
		UnderFor += Dt;
		OverFor = 0.0;
		// Room again for three seconds: one more let out.
		if (UnderFor >= 3.0 && Cap < 1000)
		{
			UnderFor = 0.0;
			Cap = Cap >= Out + 4 ? 1000 : Cap + 1;
		}
	}
	else
	{
		OverFor = FMath::Max(0.0, OverFor - Dt);
		UnderFor = 0.0;
	}
}

// --- Bumps ------------------------------------------------------------------------------------------------------------

void ATorqueTraffic::BumpCheck(const std::vector<TorqueTraffic::Rider>& Riders)
{
	// A bike against a vehicle's side (in its box, with a little room): it stops, hazards on, then drives on. (Whether
	// the rider comes off is the bike's own contacts: faster than about 9 mph, off.)
	for (const TorqueTraffic::VehicleView& V : Shown)
	{
		if (V.Kind == TorqueTraffic::EKind::Biker) continue;
		const auto Size = Sizes.find(V.Id);
		const FSize Sz = Size != Sizes.end() ? Size->second : FSize();
		const double Fx = std::cos(V.Yaw), Fz = std::sin(V.Yaw);
		for (const TorqueTraffic::Rider& R : Riders)
		{
			const double Dx = R.X - V.X, Dz = R.Z - V.Z;
			const double Along = Dx * Fx + Dz * Fz, Across = -Dx * Fz + Dz * Fx;
			if (std::fabs(Along) < Sz.HalfLong + 0.9 && std::fabs(Across) < Sz.HalfWide + 0.6 && std::fabs(R.Y - V.Y) < 3.0)
			{
				const TorqueTraffic::Vehicle* Was = Traffic->Find(V.Id);
				if (Was && Was->Stopped <= 0.0) Traffic->Bump(V.Id);
			}
		}
	}
}

// --- Drawing ----------------------------------------------------------------------------------------------------------

int32 ATorqueTraffic::MeshIndex(UStaticMesh* M)
{
	int32 I = Meshes.IndexOfByKey(M);
	if (I == INDEX_NONE) I = Meshes.Add(M);
	return I;
}

void ATorqueTraffic::HideAll()
{
	for (auto& P : Parts)
		if (P.Value && P.Value->GetInstanceCount() > 0) P.Value->ClearInstances();
	for (USpotLightComponent* L : BeamLights)
		if (L) L->SetVisibility(false);
	Shown.clear();
}

void ATorqueTraffic::Draw()
{
	const FVector Cam = Eye();
	TMap<int32, TArray<FTransform>> Want;
	struct FBeam { double Dist; FVector At; FVector Fwd; };
	TArray<FBeam> Lit;
	for (TorqueTraffic::VehicleView& V : Shown)
	{
		if (V.Kind == TorqueTraffic::EKind::Biker) continue;   // (the bikers' own actor draws them)
		FVector Spot = TTR::Ue(V.X, V.Y, V.Z);
		const double Dist = FVector::Dist(Spot, Cam) / 100.0;
		if (Dist > DrawM) continue;
		// Near ones sit on the road's surface as drawn (its crown and bank), tipped to its slope.
		double Pitch = V.Pitch;
		if (Plan && Dist < 300.0)
		{
			const double H = Plan->RoadHeight(V.X, V.Z);
			if (std::isfinite(H))
			{
				V.Y = H;
				Spot.Z = H * 100.0;
			}
			if (Dist < 120.0)
			{
				const double Fx = std::cos(V.Yaw), Fz = std::sin(V.Yaw);
				const double Hf = Plan->RoadHeight(V.X + Fx * 1.5, V.Z + Fz * 1.5), Hb = Plan->RoadHeight(V.X - Fx * 1.5, V.Z - Fz * 1.5);
				if (std::isfinite(Hf) && std::isfinite(Hb)) Pitch = std::atan2(Hf - Hb, 3.0);
			}
		}
		UStaticMesh* Mesh = nullptr;
		FTransform At;
		if (!ATorqueRideWorld::PropModel(int32(TorqueWorld::RidePlan::PropParkedCar), int32(V.Id % 997u), Spot, V.Yaw, Mesh, At) || !Mesh) continue;
		// (tipped up the slope about its foot)
		const FVector Front(std::cos(V.Yaw), std::sin(V.Yaw), 0.0);
		const FQuat Tip(FVector::CrossProduct(Front, FVector::UpVector).GetSafeNormal(), Pitch);
		At.SetLocation(Spot + Tip.RotateVector(At.GetLocation() - Spot));
		At.SetRotation(Tip * At.GetRotation());
		// Its size as drawn, for its contacts.
		const FBoxSphereBounds B = Mesh->GetBounds();
		const FVector Sc = At.GetScale3D();
		FSize Sz;
		Sz.HalfLong = FMath::Max(B.BoxExtent.X * Sc.X, B.BoxExtent.Y * Sc.Y) / 100.0;
		Sz.HalfWide = FMath::Min(B.BoxExtent.X * Sc.X, B.BoxExtent.Y * Sc.Y) / 100.0;
		Sz.Height = B.BoxExtent.Z * 2.0 * Sc.Z / 100.0;
		Sizes[V.Id] = Sz;
		const bool bShadow = Dist < ShadowM;
		Want.FindOrAdd(MeshIndex(Mesh) * 2 + (bShadow ? 1 : 0)).Add(At);
		if (bNight && Dist < BeamM) Lit.Add({Dist, Spot + Front * (Sz.HalfLong * 100.0 + 10.0) + FVector(0.0, 0.0, 70.0), Front});
	}
	for (auto& W : Want)
	{
		UInstancedStaticMeshComponent* C = nullptr;
		if (TObjectPtr<UInstancedStaticMeshComponent>* Got = Parts.Find(W.Key)) C = Got->Get();
		if (!C)
		{
			UStaticMesh* Mesh = Meshes.IsValidIndex(W.Key / 2) ? Meshes[W.Key / 2].Get() : nullptr;
			if (!Mesh) continue;
			C = NewObject<UInstancedStaticMeshComponent>(this, *FString::Printf(TEXT("Traffic_%d"), W.Key));
			C->SetStaticMesh(Mesh);
			C->SetMobility(EComponentMobility::Movable);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetGenerateOverlapEvents(false);
			C->SetCanEverAffectNavigation(false);
			C->SetCastShadow((W.Key & 1) != 0);
			C->NumCustomDataFloats = 15;   // (stage 5's lamps and liveries: Traffic/traffic.json)
			C->SetUsingAbsoluteLocation(true);
			C->SetUsingAbsoluteRotation(true);
			C->SetUsingAbsoluteScale(true);
			C->SetupAttachment(GetRootComponent());
			C->SetCullDistances(0, int32(DrawM * 100.0));
			C->RegisterComponent();
			C->SetWorldTransform(FTransform::Identity);
			Parts.Add(W.Key, C);
		}
		if (C->GetInstanceCount() == W.Value.Num()) C->BatchUpdateInstancesTransforms(0, W.Value, true, true, true);
		else
		{
			C->ClearInstances();
			C->AddInstances(W.Value, false, true);
		}
	}
	for (auto& P : Parts)
		if (P.Value && !Want.Contains(P.Key) && P.Value->GetInstanceCount() > 0) P.Value->ClearInstances();
	// After dark: real beams on the nearest few, moved with them (never one per vehicle).
	Lit.Sort([](const FBeam& A, const FBeam& B) { return A.Dist < B.Dist; });
	for (int32 I = 0; I < Beams; ++I)
	{
		if (!BeamLights.IsValidIndex(I))
		{
			USpotLightComponent* L = NewObject<USpotLightComponent>(this, *FString::Printf(TEXT("TrafficBeam_%d"), I));
			L->SetupAttachment(GetRootComponent());
			L->SetUsingAbsoluteLocation(true);
			L->SetUsingAbsoluteRotation(true);
			L->SetIntensityUnits(ELightUnits::Candelas);
			L->SetIntensity(2500.0f);
			L->SetAttenuationRadius(6000.0f);
			L->SetOuterConeAngle(28.0f);
			L->SetInnerConeAngle(12.0f);
			L->SetCastShadows(false);
			L->SetLightColor(FLinearColor(1.0f, 0.95f, 0.88f));
			L->RegisterComponent();
			BeamLights.Add(L);
		}
		USpotLightComponent* L = BeamLights[I].Get();
		if (!L) continue;
		if (Lit.IsValidIndex(I))
		{
			L->SetWorldLocationAndRotation(Lit[I].At, (Lit[I].Fwd - FVector(0.0, 0.0, 0.06)).Rotation());
			L->SetVisibility(true);
		}
		else
			L->SetVisibility(false);
	}
}

// [stage 4] The traffic lights' clock: the server's seconds, under an hour, as the lamps run by (ATorqueGameState's
// Signals), so a car stops on the red a rider sees.
double ATorqueTraffic::ClockNow() const
{
	const ATorqueGameState* GS = GetWorld() ? GetWorld()->GetGameState<ATorqueGameState>() : nullptr;
	return GS ? FMath::Fmod(double(GS->GetServerWorldTimeSeconds()), 3600.0) : 0.0;
}

// --- Every frame ------------------------------------------------------------------------------------------------------

void ATorqueTraffic::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Traffic || !Plan) return;
	RideCosts::FScope Cost(RideCosts::Traffic);
	const double T0 = FPlatformTime::Seconds();
	bHost = GetNetMode() != NM_Client;
	Traffic->Host = bHost;
	const float Dt = FMath::Min(DeltaSeconds, 0.1f);
	std::vector<TorqueTraffic::Rider> Riders;
	GatherRiders(Riders);
	if (const ATorqueGameState* GS = GetWorld() ? GetWorld()->GetGameState<ATorqueGameState>() : nullptr) bNight = GS->GetDayLight() < 0.45f;
	if (bHost)
	{
		ReadSettings();
		if (ForceCount < 0) Govern(Dt);
		const bool bAny = Traffic->Set.On || Traffic->Set.Bikers;
		SinceRails += Dt;
		if (bAny && SinceRails >= 0.5)
		{
			SinceRails = 0.0;
			KeepRails(Riders);
		}
		Traffic->Set.Clock = ClockNow();
		Traffic->Step(Dt, Riders);
		BumpCheck(Riders);
		SinceSend += Dt;
		if (SinceSend >= SendEvery)
		{
			SinceSend = 0.0;
			std::vector<float> Out;
			Traffic->Pack(Out);
			Snap = TArray<float>(Out.data(), int32(Out.size()));
			const ATorqueGameState* GS = GetWorld() ? GetWorld()->GetGameState<ATorqueGameState>() : nullptr;
			SnapTime = GS ? float(GS->GetServerWorldTimeSeconds()) : 0.0f;
			++SnapSeq;
		}
	}
	else
	{
		FollowHost();
		Traffic->Set.Clock = ClockNow();
		Traffic->Step(Dt, Riders);
	}
	Traffic->Views(Shown);
	if (Shown.empty())
	{
		HideAll();
	}
	else
	{
		Draw();
	}
	// (sizes of vehicles gone: forgotten)
	if (Sizes.size() > Shown.size() + 32)
		for (auto It = Sizes.begin(); It != Sizes.end();)
		{
			if (!Traffic->Find(It->first)) It = Sizes.erase(It);
			else ++It;
		}
	// (the log every 10 s: how many, and what it costs)
	const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
	CostMs += Ms;
	WorstMs = FMath::Max(WorstMs, Ms);
	++CostFrames;
	LogClock += DeltaSeconds;
	if (LogClock >= 10.0)
	{
		const TorqueTraffic::Stream::Check& C = Traffic->Checks;
		UE_LOG(LogTemp, Log, TEXT("Torque traffic: %d out (wanted %d, cap %d, %d rails), frame %.1f ms (budget %.1f), %.3f ms a frame (worst %.3f); checks: off lane %d, overlaps %d, wrong way %d, removed in view %d"),
			int32(Traffic->Vehicles().size()), Traffic->Wanted(), Cap >= 1000 ? -1 : Cap, int32(Traffic->Rails().size()), FrameMs, BudgetMs, CostMs / FMath::Max(1, CostFrames),
			WorstMs, C.OffLane, C.Overlaps, C.WrongWay, C.RemovedInView);
		LogClock = 0.0;
		CostMs = WorstMs = 0.0;
		CostFrames = 0;
	}
}

// --- The vehicles as a bike's contacts -------------------------------------------------------------------------------

const std::vector<TorqueTraffic::VehicleView>* ATorqueTraffic::Views(const UWorld* InWorld)
{
	const ATorqueTraffic* T = TTR::Of(InWorld);
	return T && T->Traffic ? &T->Shown : nullptr;
}

void ATorqueTraffic::Capsules(const UWorld* InWorld, double X, double Y, double Z, std::vector<TorqueSim::ContactCapsule>& Out)
{
	const ATorqueTraffic* T = TTR::Of(InWorld);
	if (T)
		for (const TorqueTraffic::VehicleView& V : T->Shown)
		{
			if (V.Kind == TorqueTraffic::EKind::Biker) continue;
			if (std::hypot(V.X - X, V.Z - Z) > 40.0 || std::fabs(V.Y - Y) > 8.0) continue;
			const auto Size = T->Sizes.find(V.Id);
			const FSize Sz = Size != T->Sizes.end() ? Size->second : FSize();
			// (its body: a capsule along it at mid height, as wide as it, moving at its speed; a second over the
			// first for a tall one)
			const double Fx = std::cos(V.Yaw), Fz = std::sin(V.Yaw);
			const double Half = FMath::Max(0.1, Sz.HalfLong - Sz.HalfWide);
			const double Radius = Sz.HalfWide;
			const int32 Layers = Sz.Height > Radius * 3.0 ? 2 : 1;
			for (int32 L = 0; L < Layers; ++L)
			{
				const double Cy = V.Y + FMath::Max(Radius, Sz.Height * (Layers == 1 ? 0.5 : (L == 0 ? 0.3 : 0.7)));
				TorqueSim::ContactCapsule Body;
				Body.A = TorqueSim::V3(V.X + Fx * Half, Cy, V.Z + Fz * Half);
				Body.B = TorqueSim::V3(V.X - Fx * Half, Cy, V.Z - Fz * Half);
				Body.Radius = Radius;
				Body.Velocity = TorqueSim::V3(Fx * V.V, 0.0, Fz * V.V);
				Body.Rider = false;
				Out.push_back(Body);
			}
		}
	for (const TorqueTraffic::Hooks::CapsuleHook& Hook : TorqueTraffic::Hooks::OnCapsules()) Hook(InWorld, X, Y, Z, Out);
}

bool ATorqueTraffic::AnyNear(const UWorld* InWorld, double X, double Z, double Reach)
{
	const ATorqueTraffic* T = TTR::Of(InWorld);
	if (!T) return false;
	for (const TorqueTraffic::VehicleView& V : T->Shown)
		if (std::hypot(V.X - X, V.Z - Z) < Reach) return true;
	return false;
}

FString ATorqueTraffic::Test(const UWorld* InWorld, const FString& What, ATorqueBikePawn* Bike)
{
	ATorqueTraffic* T = TTR::Of(InWorld);
	if (!T || !T->Traffic) return TEXT("no traffic (not on a Ride UK ride)");
	const TorqueTraffic::Stream& S = *T->Traffic;
	if (What == TEXT("check"))
	{
		const TorqueTraffic::Stream::Check& C = S.Checks;
		const bool bOk = C.OffLane == 0 && C.Overlaps == 0 && C.WrongWay == 0 && C.RemovedInView == 0 && C.RanRed == 0 && C.Collisions == 0;
		int32 Feeders = 0, Stops = 0;
		for (const std::unique_ptr<TorqueTraffic::Rail>& Ra : S.Rails())
		{
			Feeders += Ra->Feeder ? 1 : 0;
			Stops += int32(Ra->Stops.size());
		}
		return FString::Printf(TEXT("traffic check %s: most out %d, off lane %d, overlaps %d (worst %.2f m), wrong way %d, removed in view %d; junctions: %d side roads, %d stops, gave way %d, stopped at red %d, over on red %d, crashes %d, longest wait %.0f s"),
			bOk ? TEXT("PASS") : TEXT("FAIL"), C.Vehicles, C.OffLane, C.Overlaps, C.WorstOverlap, C.WrongWay, C.RemovedInView, Feeders, Stops, C.GaveWay, C.StoppedAtRed,
			C.RanRed, C.Collisions, C.LongestWait);
	}
	if (What == TEXT("near") || What == TEXT("goto"))
	{
		const FVector At = Bike ? Bike->GetActorLocation() : T->Eye();
		const TorqueTraffic::VehicleView* Best = nullptr;
		double BestD = 1e18;
		for (const TorqueTraffic::VehicleView& V : T->Shown)
		{
			const double D = FVector::Dist(TTR::Ue(V.X, V.Y, V.Z), At) / 100.0;
			if (D < BestD) { BestD = D; Best = &V; }
		}
		if (!Best) return TEXT("traffic: none out");
		return FString::Printf(TEXT("traffic: nearest %s %.0f m away at %.0f mph%s%s"), UTF8_TO_TCHAR(TorqueTraffic::KindName(Best->Kind)), BestD, Best->V * 2.23694,
			Best->Braking ? TEXT(", braking") : TEXT(""), Best->Hazards ? TEXT(", hazards on") : TEXT(""));
	}
	return FString::Printf(TEXT("traffic: %s, %d out (wanted %d, cap %s), %d rails, frame %.1f ms (budget %.1f)%s"), T->bHost ? TEXT("host") : TEXT("client"),
		int32(S.Vehicles().size()), S.Wanted(), T->Cap >= 1000 ? TEXT("none") : *FString::FromInt(T->Cap), int32(S.Rails().size()), T->FrameMs, BudgetMs,
		T->ForceCount >= 0 ? *FString::Printf(TEXT(", measuring %d"), T->ForceCount) : TEXT(""));
}
