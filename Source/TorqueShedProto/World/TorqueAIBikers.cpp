#include "World/TorqueAIBikers.h"

#include "Sim/BikeContacts.h"
#include "TorqueFoliage.h"
#include "Traffic/BikerBrain.h"
#include "World/TorqueTraffic.h"
#include "Traffic/TrafficHooks.h"
#include "Traffic/TrafficCore.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include <algorithm>
#include <cmath>

namespace TorqueAIBikersImpl
{
TArray<TWeakObjectPtr<ATorqueAIBikers>>& Live()
{
	static TArray<TWeakObjectPtr<ATorqueAIBikers>> Out;   // (weak: nothing held from GC)
	return Out;
}
ATorqueAIBikers* Of(const UWorld* InWorld)
{
	for (const TWeakObjectPtr<ATorqueAIBikers>& T : Live())
		if (T.IsValid() && T->GetWorld() == InWorld) return T.Get();
	return nullptr;
}
// The ride's frame (m: x east, y up, z south) to Unreal's (cm: x east, y south, z up).
FVector Ue(double X, double Y, double Z) { return FVector(X * 100.0, Z * 100.0, Y * 100.0); }
// The bike-local place of a point in ai_bikers.json (m: x forward, y left, z up) in Unreal's (cm: x forward, y right, z up).
FVector Local(const TArray<TSharedPtr<FJsonValue>>* A)
{
	if (!A || A->Num() < 3) return FVector::ZeroVector;
	return FVector((*A)[0]->AsNumber() * 100.0, -(*A)[1]->AsNumber() * 100.0, (*A)[2]->AsNumber() * 100.0);
}

// Dress: a jacket, a helmet and trousers (linear colours, as M_RideFacade's per-instance data), picked by the biker's id.
const FLinearColor Jackets[] = {
	{0.02f, 0.02f, 0.021f}, {0.06f, 0.06f, 0.065f}, {0.09f, 0.04f, 0.02f}, {0.30f, 0.02f, 0.015f},
	{0.02f, 0.05f, 0.20f}, {0.55f, 0.55f, 0.03f}, {0.08f, 0.09f, 0.05f}, {0.025f, 0.025f, 0.03f}};
const FLinearColor Helmets[] = {
	{0.70f, 0.70f, 0.70f}, {0.015f, 0.015f, 0.016f}, {0.40f, 0.02f, 0.02f}, {0.12f, 0.12f, 0.125f},
	{0.60f, 0.45f, 0.02f}, {0.03f, 0.08f, 0.35f}, {0.5f, 0.5f, 0.52f}};
const FLinearColor Trousers[] = {{0.02f, 0.02f, 0.021f}, {0.03f, 0.045f, 0.085f}, {0.07f, 0.07f, 0.072f}, {0.025f, 0.025f, 0.03f}};

uint32 Hash(uint32 X)
{
	X ^= X >> 16;
	X *= 0x7feb352dU;
	X ^= X >> 15;
	X *= 0x846ca68bU;
	X ^= X >> 16;
	return X;
}
}
namespace TAB = TorqueAIBikersImpl;

// Hooked into the traffic (Traffic/TrafficHooks.h): the bikers' brain on every stream made, this actor kept for every
// ride with traffic, and the bikers in the bike's contacts with the traffic's own.
static const bool GAIBikersHooked = []()
{
	TorqueTraffic::Hooks::OnStream().push_back([](TorqueTraffic::Stream& Traffic) { TorqueTraffic::Bikers::Install(Traffic); });
	TorqueTraffic::Hooks::OnKeep().push_back([](UWorld* InWorld) { ATorqueAIBikers::Keep(InWorld); });
	TorqueTraffic::Hooks::OnCapsules().push_back([](const UWorld* InWorld, double X, double Y, double Z, std::vector<TorqueSim::ContactCapsule>& Out)
	{
		ATorqueAIBikers::AddCapsules(InWorld, X, Y, Z, Out);
	});
	return true;
}();

ATorqueAIBikers::ATorqueAIBikers()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;   // (after the traffic has moved this frame)
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

ATorqueAIBikers* ATorqueAIBikers::Keep(UWorld* InWorld)
{
	if (!InWorld) return nullptr;
	if (ATorqueAIBikers* Have = TAB::Of(InWorld)) return Have;
	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ATorqueAIBikers* Made = InWorld->SpawnActor<ATorqueAIBikers>(FVector::ZeroVector, FRotator::ZeroRotator, P);
	if (Made) TAB::Live().Add(Made);
	return Made;
}

// --- The models ------------------------------------------------------------------------------------------------------

int32 ATorqueAIBikers::MakePart(UStaticMesh* Mesh, UMaterialInterface* Material, bool bTinted, const TCHAR* PartName, bool bShadow)
{
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(this, FName(PartName));
	C->SetStaticMesh(Mesh);
	if (Material) C->SetMaterial(0, Material);
	C->SetMobility(EComponentMobility::Movable);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetGenerateOverlapEvents(false);
	C->SetCanEverAffectNavigation(false);
	C->SetCastShadow(bShadow);
	C->bReceivesDecals = false;
	C->bVisibleInRayTracing = false;
	C->SetUsingAbsoluteLocation(true);
	C->SetUsingAbsoluteRotation(true);
	C->SetUsingAbsoluteScale(true);
	C->LDMaxDrawDistance = float(DrawM * 100.0);
	C->SetCullDistances(int32(DrawM * 90.0), int32(DrawM * 100.0));
	if (bTinted) C->SetNumCustomDataFloats(9);
	C->SetupAttachment(GetRootComponent());
	C->RegisterComponent();
	C->SetWorldTransform(FTransform::Identity);
	C->SetVisibility(false);
	Parts.Add(C);
	PartTinted.Add(bTinted);
	return Parts.Num() - 1;
}

void ATorqueAIBikers::Load()
{
	bLoaded = true;
	UWorld* InWorld = GetWorld();
	if (!InWorld) return;
	// (the prop kit's models by name, SM_Prop_ai_<piece>_<n>, with the material the kit gave each)
	TMap<FString, TPair<UStaticMesh*, UMaterialInterface*>> Kit;
	for (TActorIterator<ATorqueFoliage> It(InWorld); It; ++It)
	{
		if (!It->ActorHasTag(TEXT("RideProps"))) continue;
		// (the kit's models came in the importer's frame: turned and scaled into ours, as World/TorqueRideWorld does)
		Fix = FTransform(FQuat(FVector::UpVector, FMath::DegreesToRadians(double(It->FrameYaw))), FVector::ZeroVector,
			FVector(It->FrameScale, It->FrameScale * It->FrameMirror, It->FrameScale));
		for (const FTorqueFoliageSpecies& S : It->Species)
			if (S.Mesh && S.Name.ToString().StartsWith(TEXT("SM_Prop_ai_"))) Kit.Add(S.Name.ToString(), TPair<UStaticMesh*, UMaterialInterface*>(S.Mesh.Get(), S.Material.Get()));
	}
	FString Text;
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Data/RideUK/Traffic/ai_bikers.json"));
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *File) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		UE_LOG(LogTemp, Warning, TEXT("Torque AI bikers: %s missing or unreadable: no AI bikers drawn"), *File);
		return;
	}
	auto Piece = [&](const FString& PieceName, bool bTinted) -> int32
	{
		const TPair<UStaticMesh*, UMaterialInterface*>* Got = Kit.Find(PieceName);
		return Got ? MakePart(Got->Key, Got->Value, bTinted, *PieceName) : INDEX_NONE;
	};
	Head = Piece(TEXT("SM_Prop_ai_head_0"), true);
	// [178] And the V3 (bought) bikes' AI versions, if the PC made them (Tools/blender_ai_bikers.py --bought, never in
	// git): numbered on from ours, in Data/RideUK/Bought/ai_bikers_bought.json. beenster: AI bikers ride V2 and V3 bikes.
	TArray<TSharedPtr<FJsonObject>> Roots = {Root};
	{
		FString BoughtText;
		TSharedPtr<FJsonObject> Bought;
		const FString BoughtFile = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Data/RideUK/Bought/ai_bikers_bought.json"));
		if (FFileHelper::LoadFileToString(BoughtText, *BoughtFile) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(BoughtText), Bought) && Bought.IsValid())
			Roots.Add(Bought);
	}
	for (const TSharedPtr<FJsonObject>& Src : Roots)
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Src->TryGetArrayField(TEXT("bikes"), List))
			for (const TSharedPtr<FJsonValue>& V : *List)
			{
				const TSharedPtr<FJsonObject> B = V->AsObject();
				if (!B.IsValid()) continue;
				const int32 N = int32(B->GetNumberField(TEXT("n")));
				FModel M;
				M.Bike = Piece(FString::Printf(TEXT("SM_Prop_ai_bike_%d"), N), false);
				M.Wheel[0] = Piece(FString::Printf(TEXT("SM_Prop_ai_wheel_%d"), 2 * N), false);
				M.Wheel[1] = Piece(FString::Printf(TEXT("SM_Prop_ai_wheel_%d"), 2 * N + 1), false);
				M.Rider = Piece(FString::Printf(TEXT("SM_Prop_ai_rider_%d"), N), true);
				M.Arm = Piece(FString::Printf(TEXT("SM_Prop_ai_arm_%d"), N), true);
				const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
				if (B->TryGetArrayField(TEXT("front_axle"), A)) M.Axle[0] = TAB::Local(A);
				if (B->TryGetArrayField(TEXT("rear_axle"), A)) M.Axle[1] = TAB::Local(A);
				if (B->TryGetArrayField(TEXT("shoulder"), A)) M.Shoulder = TAB::Local(A);
				if (B->TryGetArrayField(TEXT("neck"), A)) M.Neck = TAB::Local(A);
				M.bLamps = B->TryGetArrayField(TEXT("headlamp"), A);
				if (M.bLamps) M.HeadLamp = TAB::Local(A);
				if (B->TryGetArrayField(TEXT("taillamp"), A)) M.TailLamp = TAB::Local(A);
				else M.bLamps = false;
				M.Radius[0] = B->GetNumberField(TEXT("front_radius"));
				M.Radius[1] = B->GetNumberField(TEXT("rear_radius"));
				M.HeadPitchDeg = B->GetNumberField(TEXT("head_pitch_deg"));
				bool bIsV3 = false;
				M.bV3 = B->TryGetBoolField(TEXT("v3"), bIsV3) && bIsV3;
				{
					// [179] its engine, for its sound
					FString Named, Family;
					B->TryGetStringField(TEXT("engine"), Named);
					B->TryGetStringField(TEXT("family"), Family);
					double LeanDeg = 0.0;
					B->TryGetNumberField(TEXT("lean_deg"), LeanDeg);
					M.EngineKind = int32(TorqueTraffic::Bikers::EngineFor(TCHAR_TO_UTF8(*Named), TCHAR_TO_UTF8(*Family), LeanDeg, N));
				}
				M.bOk = M.Bike != INDEX_NONE && M.Wheel[0] != INDEX_NONE && M.Wheel[1] != INDEX_NONE && M.Rider != INDEX_NONE && M.Arm != INDEX_NONE && Head != INDEX_NONE;
				Bikes.Add(M);
			}
	}
	// (the lamps: the trains' lit lamp materials on the engine's sphere, flattened to a disc)
	UStaticMesh* Ball = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* Lit = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Shed/Props/Materials/MI_Prop_train_lamp_head.MI_Prop_train_lamp_head"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	UMaterialInterface* Red = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Shed/Props/Materials/MI_Prop_train_lamp_tail.MI_Prop_train_lamp_tail"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (Ball && Lit && Red)
	{
		HeadLamps = MakePart(Ball, Lit, false, TEXT("AIBikerHeadLamps"), false);
		TailLamps = MakePart(Ball, Red, false, TEXT("AIBikerTailLamps"), false);
	}
	int32 Ok = 0, OkV3 = 0, V3 = 0;
	for (const FModel& M : Bikes)
	{
		Ok += M.bOk ? 1 : 0;
		OkV3 += M.bOk && M.bV3 ? 1 : 0;
		V3 += M.bV3 ? 1 : 0;
	}
	UE_LOG(LogTemp, Display, TEXT("Torque AI bikers: %d of %d bike models in (%d pieces from the prop kit)%s"), Ok - OkV3, Bikes.Num() - V3, Kit.Num(),
		Ok ? TEXT("") : TEXT(": none drawn until Tools/blender_ai_bikers.py's models are imported (Tools/ue_build_rideuk.py)"));
	UE_LOG(LogTemp, Display, TEXT("Torque AI bikers: %d of %d V3 bike models in%s"), OkV3, V3,
		V3 ? (OkV3 == V3 ? TEXT(" (half the bikers ride them)") : TEXT(" (the rest weren't imported: Tools/ue_build_rideuk.py)"))
		   : TEXT(" (none made on this PC: Tools/blender_ai_bikers.py --bought; the bikers ride V2 bikes only)"));
}

int32 ATorqueAIBikers::ModelFor(uint32 Id) const
{
	// (V2 and V3 bikes: half the bikers on each when there are V3 bikes in, by id, so co-op machines agree)
	TArray<int32, TInlineAllocator<32>> Usable, UsableV3;
	for (int32 I = 0; I < Bikes.Num(); ++I)
		if (Bikes[I].bOk) (Bikes[I].bV3 ? UsableV3 : Usable).Add(I);
	if (Usable.Num() == 0) Swap(Usable, UsableV3);
	if (Usable.Num() == 0) return INDEX_NONE;
	const uint32 Pick = TAB::Hash(Id);
	const TArray<int32, TInlineAllocator<32>>& From = UsableV3.Num() && (TAB::Hash(Id ^ 0x9E3779B9u) & 1u) ? UsableV3 : Usable;
	return From[int32(Pick % uint32(From.Num()))];
}

int32 ATorqueAIBikers::EngineOf(const UWorld* InWorld, uint32 Id)
{
	if (!InWorld) return INDEX_NONE;
	for (TActorIterator<ATorqueAIBikers> It(const_cast<UWorld*>(InWorld)); It; ++It)
	{
		const int32 M = It->ModelFor(Id);
		return It->Bikes.IsValidIndex(M) ? It->Bikes[M].EngineKind : INDEX_NONE;
	}
	return INDEX_NONE;
}

// --- Every frame -----------------------------------------------------------------------------------------------------

void ATorqueAIBikers::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const double T0 = FPlatformTime::Seconds();
	if (!bLoaded) Load();
	Now += DeltaSeconds;
	Shown.Reset();
	const std::vector<TorqueTraffic::VehicleView>* Views = ATorqueTraffic::Views(GetWorld());
	FVector Eye = FVector::ZeroVector;
	if (const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
		Eye = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : (PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : FVector::ZeroVector);

	const bool bAny = Bikes.ContainsByPredicate([](const FModel& Bk) { return Bk.bOk; });
	// (each piece's instances this frame, and the rider pieces' colours)
	TArray<TArray<FTransform>> At;
	TArray<TArray<float>> Tint;
	At.SetNum(Parts.Num());
	Tint.SetNum(Parts.Num());
	if (Views && bAny)
		for (const TorqueTraffic::VehicleView& V : *Views)
		{
			if (V.Kind != TorqueTraffic::EKind::Biker) continue;
			const FVector Spot = TAB::Ue(V.X, V.Y, V.Z);
			const double Dist = FVector::Dist(Spot, Eye) / 100.0;
			FShown S;
			S.Id = V.Id;
			S.X = V.X; S.Y = V.Y; S.Z = V.Z;
			S.Yaw = V.Yaw; S.Pitch = V.Pitch; S.Lean = V.Lean; S.V = V.V;
			S.Model = ModelFor(V.Id);
			if (S.Model < 0) continue;
			S.Dist = Dist;
			Shown.Add(S);
			FAnim& A = Anims.FindOrAdd(V.Id);
			A.Seen = Now;
			const FModel& M = Bikes[S.Model];
			A.Spin += V.V * double(DeltaSeconds) / FMath::Max(M.Radius[1], 0.2);
			A.Spin = FMath::Fmod(A.Spin, 2.0 * UE_DOUBLE_PI);
			// (a new gesture: its count moved on; every co-op machine sees the same count go by)
			const int32 Count = TorqueTraffic::Bikers::AuxCount(V.Aux);
			const TorqueTraffic::Bikers::Gesture G = TorqueTraffic::Bikers::AuxGesture(V.Aux);
			if (A.Count >= 0 && Count != A.Count && G != TorqueTraffic::Bikers::Gesture::None)
			{
				A.Gesture = uint8(G);
				A.Since = 0.0;
			}
			A.Count = Count;
			A.Since += DeltaSeconds;
			if (Dist > DrawM) continue;
			const TorqueTraffic::Bikers::Pose P = TorqueTraffic::Bikers::GesturePose(TorqueTraffic::Bikers::Gesture(A.Gesture), A.Since);

			// (the bike: heading, then its nose up or down, then leant over about the line its tyres touch along)
			const FQuat Turn = FQuat(FVector::UpVector, V.Yaw) * FQuat(FVector::RightVector, -V.Pitch) * FQuat(FVector::ForwardVector, -V.Lean);
			const FTransform BikeAt(Turn, Spot);
			At[M.Bike].Add(Fix * BikeAt);
			for (int32 W = 0; W < 2; ++W)
			{
				const double Spin = A.Spin * M.Radius[1] / FMath::Max(M.Radius[W], 0.2);
				At[M.Wheel[W]].Add(Fix * FTransform(FQuat(FVector::RightVector, Spin)) * FTransform(M.Axle[W]) * BikeAt);
			}
			At[M.Rider].Add(Fix * BikeAt);
			// (the left arm about the shoulder: swung out to the side and down for a wave, with a small to and fro)
			const FQuat Wave = FQuat(FVector::UpVector, FMath::DegreesToRadians(-48.0 * P.Wave + 9.0 * P.WaveSwing)) * FQuat(FVector::RightVector, FMath::DegreesToRadians(24.0 * P.Wave));
			At[M.Arm].Add(Fix * FTransform(Wave) * FTransform(M.Shoulder) * BikeAt);
			// (the head about the top of the neck: the rider's own carriage on this bike, and the nod)
			At[Head].Add(Fix * FTransform(FQuat(FVector::RightVector, FMath::DegreesToRadians(M.HeadPitchDeg + P.NodDeg))) * FTransform(M.Neck) * BikeAt);
			// (dressed by its id: jacket, helmet, trousers)
			const uint32 H = TAB::Hash(V.Id * 2654435761U + 17U);
			const FLinearColor& J = TAB::Jackets[H % UE_ARRAY_COUNT(TAB::Jackets)];
			const FLinearColor& Hm = TAB::Helmets[(H >> 8) % UE_ARRAY_COUNT(TAB::Helmets)];
			const FLinearColor& Tr = TAB::Trousers[(H >> 16) % UE_ARRAY_COUNT(TAB::Trousers)];
			const float Dress[9] = {J.R, J.G, J.B, Hm.R, Hm.G, Hm.B, Tr.R, Tr.G, Tr.B};
			for (const int32 Pi : {M.Rider, M.Arm, int32(Head)}) Tint[Pi].Append(Dress, 9);
			if (M.bLamps && HeadLamps != INDEX_NONE)
			{
				At[HeadLamps].Add(FTransform(FQuat::Identity, M.HeadLamp, FVector(0.03, 0.13, 0.13)) * BikeAt);
				At[TailLamps].Add(FTransform(FQuat::Identity, M.TailLamp, FVector(0.02, 0.08, 0.05)) * BikeAt);
			}
		}
	for (int32 Pi = 0; Pi < Parts.Num(); ++Pi)
	{
		UInstancedStaticMeshComponent* C = Parts[Pi].Get();
		if (!C) continue;
		const TArray<FTransform>& Xf = At[Pi];
		if (Xf.Num() == 0)
		{
			if (C->GetInstanceCount() > 0) C->ClearInstances();
			if (C->IsVisible()) C->SetVisibility(false);
			continue;
		}
		if (!C->IsVisible()) C->SetVisibility(true);
		if (C->GetInstanceCount() != Xf.Num())
		{
			C->ClearInstances();
			C->AddInstances(Xf, false, true);
		}
		else
			C->BatchUpdateInstancesTransforms(0, Xf, true, false);
		if (PartTinted[Pi] && Tint[Pi].Num() == Xf.Num() * 9)
			for (int32 I = 0; I < Xf.Num(); ++I) C->SetCustomData(I, TArrayView<const float>(Tint[Pi].GetData() + I * 9, 9), false);
		C->MarkRenderStateDirty();
	}
	Shown.Sort([](const FShown& A, const FShown& B) { return A.Dist < B.Dist; });
	// (bikers gone for a while are forgotten)
	for (auto It = Anims.CreateIterator(); It; ++It)
		if (Now - It.Value().Seen > 10.0) It.RemoveCurrent();

	const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
	CostMs += Ms;
	WorstMs = FMath::Max(WorstMs, Ms);
	++CostFrames;
	LogClock += DeltaSeconds;
	if (LogClock > 30.0 && CostFrames > 0)
	{
		UE_LOG(LogTemp, Display, TEXT("Torque AI bikers: %d drawn, game thread %.3f ms a frame (worst %.3f)"), Shown.Num(), CostMs / CostFrames, WorstMs);
		LogClock = 0.0;
		CostMs = WorstMs = 0.0;
		CostFrames = 0;
	}
}

// --- Solid -----------------------------------------------------------------------------------------------------------

void ATorqueAIBikers::AddCapsules(const UWorld* InWorld, double X, double Y, double Z, std::vector<TorqueSim::ContactCapsule>& Out)
{
	const ATorqueAIBikers* T = TAB::Of(InWorld);
	if (!T) return;
	for (const FShown& S : T->Shown)
	{
		if (std::hypot(S.X - X, S.Z - Z) > 40.0 || std::fabs(S.Y - Y) > 6.0) continue;
		const FModel& M = T->Bikes[S.Model];
		// (in the ride's frame: forward along its heading, up tipped by its lean)
		const double Fx = std::cos(S.Yaw), Fz = std::sin(S.Yaw);
		const double Rx = -Fz, Rz = Fx;   // (its right, seen from above: x east, z south)
		const double Up = std::cos(S.Lean), Side = std::sin(S.Lean);
		auto P = [&](double Along, double Height) -> TorqueSim::V3
		{
			return TorqueSim::V3(S.X + Fx * Along + Rx * Side * Height, S.Y + Up * Height, S.Z + Fz * Along + Rz * Side * Height);
		};
		const TorqueSim::V3 Vel(Fx * S.V, 0.0, Fz * S.V);
		const double Front = M.Axle[0].X / 100.0, Rear = M.Axle[1].X / 100.0;
		// (the bike: wheel to wheel at axle height and a bit, as wide as its bars)
		TorqueSim::ContactCapsule Bike;
		Bike.A = P(Front, 0.45);
		Bike.B = P(Rear, 0.45);
		Bike.Radius = 0.42;
		Bike.Velocity = Vel;
		Out.push_back(Bike);
		// (the rider: seat to helmet)
		TorqueSim::ContactCapsule Rider;
		Rider.A = P(M.Shoulder.X / 100.0 - 0.25, 0.95);
		Rider.B = P(M.Neck.X / 100.0, M.Neck.Z / 100.0 + 0.1);
		Rider.Radius = 0.3;
		Rider.Velocity = Vel;
		Rider.Rider = true;
		Out.push_back(Rider);
	}
}

FString ATorqueAIBikers::Test(const UWorld* InWorld, const FString& What)
{
	const ATorqueAIBikers* T = TAB::Of(InWorld);
	if (!T) return TEXT("no AI bikers (traffic not made on this ride)");
	if (What == TEXT("count")) return FString::Printf(TEXT("AI bikers: %d drawn"), T->Shown.Num());
	if (What == TEXT("models"))
	{
		FString Out = FString::Printf(TEXT("AI bikers: %d bike models,"), T->Bikes.Num());
		for (int32 I = 0; I < T->Bikes.Num(); ++I) Out += FString::Printf(TEXT(" %d:%s%s"), I, T->Bikes[I].bOk ? TEXT("ok") : TEXT("missing"), T->Bikes[I].bV3 ? TEXT("(V3)") : TEXT(""));
		return Out;
	}
	if (T->Shown.Num() == 0) return TEXT("AI bikers: none near");
	const FShown& S = T->Shown[0];
	const FAnim* A = T->Anims.Find(S.Id);
	return FString::Printf(TEXT("AI bikers: nearest %u, model %d, %.0f m away at %.1f m/s, lean %.1f deg, gesture %d (%.1f s ago)"), S.Id, S.Model, S.Dist, S.V,
		FMath::RadiansToDegrees(S.Lean), A ? int32(A->Gesture) : 0, A ? A->Since : 0.0);
}
