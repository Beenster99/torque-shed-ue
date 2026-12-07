#include "TorqueGameState.h"

#include "TorquePlayerState.h"
#include "Engine/GameInstance.h"
#include "World/TorqueRideWorld.h"
#include "World/WorldRide.h"
#include "World/TorqueWorldSubsystem.h"
#include "TorqueSettings.h"
#include "TorqueLeafFall.h"
#include "Shed/TorqueBuildSubsystem.h"
#include "Shed/TorquePaintBay.h"
#include "GameFramework/Pawn.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "Fit/FitJson.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include "Weather/TorqueWeatherFx.h"
#include "Weather/TorqueTyreFx.h"
#include "Weather/TorqueSky.h"
#include "Weather/NightSky.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "EngineUtils.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Net/UnrealNetwork.h"
#include "HAL/IConsoleManager.h"
#include "World/WorldTide.h"

bool ATorqueGameState::bRealClockTest = false;
bool ATorqueGameState::bTestClockSet = false;

namespace
{
// ([seasonal trees, Nov 20] beenster: "can you build more trees and more variety and change with season,
// evergreens and deciduous?". Our own trees' leaves (Tools/tree_models.py, M_Tree in Tools/ue_build_level.py)
// read LeafFresh, LeafTurn and LeafDrop from MPC_Weather, which follow the ride's date (the clock's day, or
// today's): fresh pale green from April, full summer leaf, turning from mid September, falling through
// October and November, bare (but oak's and beech's dead leaves) from December to late March. Holly, the
// pines and the spruces stay green; the larch turns gold and drops its needles. The switch forces one.)
// [real water stages 5 and 9] The sea's tide (MPC_Weather Tide and TideHigh) and the water's moving waves.
TAutoConsoleVariable<int32> CVarTides(TEXT("torque.RideTides"), 1,
	TEXT("The sea's tide (made up, by the ride's date and clock): 1 on (default), 0 the sea at its mean level."));
TAutoConsoleVariable<float> CVarTideShiftHours(TEXT("torque.RideTideShift"), 0.0f,
	TEXT("Hours added to the ride's clock for the tide only (tests: 0 and 6.2 see high and low water)."));
TAutoConsoleVariable<int32> CVarWaterWaves(TEXT("torque.RideWaterWaves"), 1,
	TEXT("The sea's and lakes' moving waves near the rider (M_RideWater's world position offset): 1 on, 0 off (an A/B for their cost)."));
// [lighting pass, build 170] beenster on 169: "during a ride the colour and brightness of the scene seems
// to fade and change quite quickly". The weather here is the grid's at the rider, every frame, so riding
// across the grid swung the cloud, the sunshine and the haze (and with them the sun, the sky light, the
// camera's exposure and the fog) as fast as the bike moved. Those light figures now follow the place eased
// over this many seconds (the shared weather's own fades and the rain, roads and grip are not slowed).
TAutoConsoleVariable<float> CVarRideLightEaseS(TEXT("torque.RideLightEaseS"), 40.0f,
	TEXT("Seconds the sky's light takes to follow the weather where you ride (cloud, sunshine, haze): 40 default, 0 at once (the old way)."));
TAutoConsoleVariable<int32> CVarTreeSeason(TEXT("torque.RideTreeSeason"), 0,
	TEXT("The trees' season: 0 the ride's date (default), 1 spring, 2 summer, 3 autumn, 4 winter, 5 summer whatever the date."));

// The leaves on a day of the year (1..366): (fresh, turn, drop), each 0..1, by straight lines between
// these days (a British lowland year; the turn holds at 1 through winter, the dead leaves kept brown).
void LeavesOnDay(int32 Day, float& Fresh, float& Turn, float& Drop)
{
	struct FKey { float Day, Fresh, Turn, Drop; };
	static const FKey Keys[] = {
		{1.0f, 0.0f, 1.0f, 0.97f}, {84.0f, 0.0f, 1.0f, 0.97f}, {92.0f, 0.6f, 0.0f, 0.8f}, {105.0f, 1.0f, 0.0f, 0.4f},
		{122.0f, 0.9f, 0.0f, 0.08f}, {140.0f, 0.4f, 0.0f, 0.0f}, {165.0f, 0.0f, 0.0f, 0.0f}, {258.0f, 0.0f, 0.0f, 0.0f},
		{275.0f, 0.0f, 0.3f, 0.0f}, {290.0f, 0.0f, 0.65f, 0.08f}, {302.0f, 0.0f, 0.85f, 0.25f}, {315.0f, 0.0f, 1.0f, 0.6f},
		{335.0f, 0.0f, 1.0f, 0.97f}, {367.0f, 0.0f, 1.0f, 0.97f}};
	const float D = FMath::Clamp(float(Day), 1.0f, 366.0f);
	for (int32 K = 1; K < int32(UE_ARRAY_COUNT(Keys)); ++K)
		if (D <= Keys[K].Day)
		{
			const FKey& A = Keys[K - 1];
			const FKey& B = Keys[K];
			const float T = (D - A.Day) / FMath::Max(B.Day - A.Day, 1.0f);
			Fresh = FMath::Lerp(A.Fresh, B.Fresh, T);
			Turn = FMath::Lerp(A.Turn, B.Turn, T);
			Drop = FMath::Lerp(A.Drop, B.Drop, T);
			return;
		}
	Fresh = 0.0f; Turn = 1.0f; Drop = 0.97f;
}
// The weather's numbers as sent, and back (below).
FTorqueWeatherNet NetOf(const TorqueWeather::State& S);
TorqueWeather::State StateOf(const FTorqueWeatherNet& N);
} // namespace

void ATorqueGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ATorqueGameState, Weather);
	DOREPLIFETIME(ATorqueGameState, Net);
	DOREPLIFETIME(ATorqueGameState, Hour);
	DOREPLIFETIME(ATorqueGameState, SunShift);
	DOREPLIFETIME(ATorqueGameState, SunDec);
	DOREPLIFETIME(ATorqueGameState, SunLat);
	DOREPLIFETIME(ATorqueGameState, RideDay);
	DOREPLIFETIME(ATorqueGameState, GridNet);
	DOREPLIFETIME(ATorqueGameState, WideNet);
	DOREPLIFETIME(ATorqueGameState, SkyKp);
	DOREPLIFETIME(ATorqueGameState, SkyDust);
	DOREPLIFETIME(ATorqueGameState, Shed);
	DOREPLIFETIME(ATorqueGameState, RideJourney);
	DOREPLIFETIME(ATorqueGameState, RideJourneyBy);
	DOREPLIFETIME(ATorqueGameState, RideJourneyById);
	DOREPLIFETIME(ATorqueGameState, RideFollow);   // [co-op route]
	DOREPLIFETIME(ATorqueGameState, SkyDriftLow);
	DOREPLIFETIME(ATorqueGameState, SkyDriftMid);
	DOREPLIFETIME(ATorqueGameState, SkyDriftHigh);
	DOREPLIFETIME(ATorqueGameState, bSkyDriftSet);
	DOREPLIFETIME(ATorqueGameState, bAwardsOn);   // [ride awards]
	DOREPLIFETIME(ATorqueGameState, bTrainsOn);   // [trains]
	DOREPLIFETIME(ATorqueGameState, bTrafficOn);   // [AI traffic]
	DOREPLIFETIME(ATorqueGameState, bBikersOn);
	DOREPLIFETIME(ATorqueGameState, TrafficAmount);
	DOREPLIFETIME(ATorqueGameState, TrafficSpeed);
	DOREPLIFETIME(ATorqueGameState, AwardsPhase);
	DOREPLIFETIME(ATorqueGameState, FerryNet);   // [ferries stage 6]
	DOREPLIFETIME(ATorqueGameState, AwardsSeq);
	DOREPLIFETIME(ATorqueGameState, AwardsVoteEnds);
	DOREPLIFETIME(ATorqueGameState, AwardRiders);
	DOREPLIFETIME(ATorqueGameState, AwardPickers);
	DOREPLIFETIME(ATorqueGameState, AwardWeights);
	DOREPLIFETIME(ATorqueGameState, bAwardsNoVotes);
	DOREPLIFETIME(ATorqueGameState, AwardsRoute);
	DOREPLIFETIME(ATorqueGameState, bAwardsLaps);
}

void ATorqueGameState::BeginPlay()
{
	Super::BeginPlay();
	// [Ride UK] A joined rider's own ground and road: the host's game mode lays the host's, and
	// every other machine lays its own from the road it planned from the host's journey.
	if (GetNetMode() == NM_Client && GetWorld() && GetWorld()->GetMapName().Contains(TEXT("RideUK")))
	{
		UTorqueWorldSubsystem* Real = GetGameInstance() ? GetGameInstance()->GetSubsystem<UTorqueWorldSubsystem>() : nullptr;
		if (Real && Real->Ride())
		{
			if (ATorqueRideWorld* Ground = GetWorld()->SpawnActor<ATorqueRideWorld>()) Ground->Begin(Real->Ride());
		}
		else
			UE_LOG(LogTemp, Error, TEXT("Torque ride UK: joined the host's ride with no road planned here"));
	}
	// -TorqueWeather=sunny|overcast|wet|live|auto sets the start (the host's, in co-op); otherwise the
	// host's Settings > Gameplay > Weather: live, held at one kind, or changing by itself from sunny.
	// Test runs stay sunny unless they ask.
	FString WeatherName;
	const FTorqueSettings& Set = FTorqueSettings::Get();
	const bool bTest = FParse::Param(FCommandLine::Get(), TEXT("TorqueNoInput")) || FParse::Param(FCommandLine::Get(), TEXT("TorqueNoSettings"));
	Mode = bTest ? 1 : Set.WeatherMode;
	if (FParse::Value(FCommandLine::Get(), TEXT("TorqueWeather="), WeatherName))
		Mode = WeatherName.StartsWith(TEXT("live")) ? FTorqueSettings::WeatherLive : WeatherName.StartsWith(TEXT("auto")) ? 0
			: WeatherName.StartsWith(TEXT("wet")) || WeatherName.StartsWith(TEXT("rain")) ? 3 : WeatherName.StartsWith(TEXT("over")) ? 2 : 1;
	// -TorqueWeatherAt=lat,lon asks for the weather somewhere else on Earth; otherwise the route's own
	// place (Data/Buttertubs/route.json's origin_geo), until the weather follows the rider (stage 5).
	// The route also gives the level's height above sea level at its origin (origin_region_m[1]).
	{
		FString Route;
		TorqueFit::Json Root;
		if (FFileHelper::LoadFileToString(Route, *FPaths::Combine(FPaths::ProjectDir(), TEXT("Data/Buttertubs/route.json")))
			&& TorqueFit::Json::Parse(TCHAR_TO_UTF8(*Route), Root))
		{
			if (const TorqueFit::Json* Geo = Root.Get("origin_geo"); Geo && Geo->IsArray() && Geo->A.size() == 2)
			{
				LatitudeAt = Geo->A[0].N;
				LongitudeAt = Geo->A[1].N;
			}
			if (const TorqueFit::Json* Origin = Root.Get("origin_region_m"); Origin && Origin->IsArray() && Origin->A.size() == 3)
				OriginAsl = Origin->A[1].N;
		}
	}
	FString At;
	if (FParse::Value(FCommandLine::Get(), TEXT("TorqueWeatherAt="), At))
	{
		FString LatText, LonText;
		if (At.Split(TEXT(","), &LatText, &LonText))
		{
			LatitudeAt = FMath::Clamp(FCString::Atod(*LatText), -90.0, 90.0);
			LongitudeAt = FMath::Clamp(FCString::Atod(*LonText), -180.0, 180.0);
		}
	}
	// Rain, splashes and tyre spray, drawn on each machine around its own camera.
	if (GetNetMode() != NM_DedicatedServer)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		Fx = GetWorld()->SpawnActor<ATorqueWeatherFx>(Params);
		// [tyre fx] Burnout and skid smoke and the darkies tyres lay on the road, for every bike here.
		TyreFx = GetWorld()->SpawnActor<ATorqueTyreFx>(Params);
		// The sky: sun, sky light, air, fog, clouds and the camera, from the weather (skies plan).
		Sky = GetWorld()->SpawnActor<ATorqueSky>(Params);
	}
	if (HasAuthority())
	{
		Weather = Mode >= 1 && Mode <= 3 ? Mode - 1 : 0;
		SetFromState(TorqueWeather::Preset(Weather));
		GoToMode(0.0f);
	}
	WeatherChangeIn = FMath::FRandRange(300.0, 720.0);
	Here = HereApplied = Fade.Now;
	FetchLat = LatitudeAt;
	FetchLon = LongitudeAt;
	if (GConfig)
	{
		int32 Saved = 0;
		if (GConfig->GetInt(TEXT("TorqueWeather"), TEXT("UtcOffset"), Saved, GGameUserSettingsIni)) { UtcOffset = Saved; bUtcKnown = true; }
	}
	// The clock where it was left (the level's own light until the player sets one).
	// (A test run keeps the level's light unless one of its steps set the clock.)
	if (HasAuthority() && (!bTest || bTestClockSet)) Hour = Set.TimeOfDay;
	if (HasAuthority() && !bTest) RideDay = FMath::Clamp(Set.RideDate, 0, 366);
	TorqueWorld::RidePlan::SeasonMonth = RideDay > 0 ? DateOfDay(RideDay).GetMonth() : 0;
	// (-TorqueHour=<0..24> sets it for a test: a night shot of Ride UK's lamps and windows)
	if (float ForcedHour = -1.0f; HasAuthority() && FParse::Value(FCommandLine::Get(), TEXT("TorqueHour="), ForcedHour) && ForcedHour >= 0.0f)
		Hour = FMath::Fmod(ForcedHour, 24.0f);
	ApplySun();   // (and the weather's light)

	UTorqueBuildSubsystem* Build = UTorqueBuildSubsystem::Of(this);
	if (!Build) return;
	// Whose bike a ridden pawn draws: its player's bay (ATorquePlayerState), so everyone's bikes
	// look as their owners built them. Our own pawn: this machine's MyBike.
	Build->BikeOfPawn.BindLambda([](const APawn* P) -> int32 {
		if (!P || P->IsLocallyControlled()) return -1;
		const ATorquePlayerState* PS = P->GetPlayerState<ATorquePlayerState>();
		return PS ? PS->Bay : -1;
	});
	// Hosting: send the shed now, and again whenever it changes.
	if (HasAuthority() && GetNetMode() != NM_Standalone)
	{
		SendShed();
		HostChangeHandle = Build->OnHostChange.AddUObject(this, &ATorqueGameState::QueueShed);
	}
}

void ATorqueGameState::EndPlay(const EEndPlayReason::Type Reason)
{
	// The host's clock carries on next time (once the player has settings of their own).
	FTorqueSettings& Set = FTorqueSettings::Get();
	if (HasAuthority() && Set.bSaved && Set.bDayNight && Hour >= 0.0f)
	{
		Set.TimeOfDay = Hour;
		Set.Save();
	}
	if (LiveRequest.IsValid())
	{
		LiveRequest->OnProcessRequestComplete().Unbind();
		LiveRequest->CancelRequest();
		LiveRequest.Reset();
	}
	if (UTorqueBuildSubsystem* Build = UTorqueBuildSubsystem::Of(this))
	{
		Build->OnHostChange.Remove(HostChangeHandle);
		Build->BikeOfPawn.Unbind();
	}
	Super::EndPlay(Reason);
}

void ATorqueGameState::SendShed()
{
	const UTorqueBuildSubsystem* Build = UTorqueBuildSubsystem::Of(this);
	if (!Build || !HasAuthority()) return;
	TArray<uint8> Data;
	if (!Build->SaveShed(Data)) return;
	Shed.Data = MoveTemp(Data);
	++Shed.Version;
	ForceNetUpdate();
	if (const UWorld* World = GetWorld()) ShedSentAt = World->GetRealTimeSeconds();
}

void ATorqueGameState::QueueShed()
{
	constexpr double Gap = 0.1;
	UWorld* World = GetWorld();
	if (!World) return;
	if (bShedQueued) return;   // already going out with the next one
	const double Since = World->GetRealTimeSeconds() - ShedSentAt;
	if (ShedSentAt < 0.0 || Since >= Gap)
	{
		SendShed();
		return;
	}
	bShedQueued = true;
	World->GetTimerManager().SetTimer(ShedTimer, FTimerDelegate::CreateUObject(this, &ATorqueGameState::FlushShed),
		(float)FMath::Max(Gap - Since, 0.01), false);
}

void ATorqueGameState::FlushShed()
{
	bShedQueued = false;
	SendShed();
}

void ATorqueGameState::OnRep_Shed()
{
	UTorqueBuildSubsystem* Build = UTorqueBuildSubsystem::Of(this);
	if (!Build || Shed.Version == 0 || Shed.Version == AppliedVersion) return;
	if (!Build->LoadShedFromHost(Shed.Data)) return;
	AppliedVersion = Shed.Version;
	// For the two-copy tests: where each bike stands on this (joined) copy and the paint bench's
	// state, when either changes.
	FString Where;
	const int32 OnRig = Build->DynoBay();
	for (int32 Bay = 0; Bay < UTorqueBuildSubsystem::Bays; ++Bay)
	{
		if (!Build->Exists(Bay)) continue;
		const FTorqueShedBike& Bike = Build->Bike(Bay);
		const FVector At = Build->BikeTransform(Bay).GetLocation();
		const TCHAR* Parked = Bike.Pusher != 0 ? TEXT("being wheeled") : OnRig == Bay ? TEXT("on the dyno rig") : !Bike.bAway ? TEXT("in its bay") : TEXT("on the floor");
		Where += FString::Printf(TEXT("%sbay %d %s %s at (%.0f, %.0f)"), Where.IsEmpty() ? TEXT("") : TEXT("; "), Bay + 1, *Bike.Name, Parked, At.X, At.Y);
	}
	// The paint mixing bench: who's at it, the tin on the scale (what's in it, how well stirred), the
	// scale's reading, the bottle being poured and the shaker.
	{
		const FTorquePaintBay& P = Build->PaintBay();
		FString Bench = FString::Printf(TEXT("paint bench: %s"), P.BenchBy != 0 ? *FString::Printf(TEXT("player %d at it"), P.BenchBy) : TEXT("no one at it"));
		if (const FTorqueTin* Tin = P.BenchTinPtr())
			Bench += FString::Printf(TEXT(", tin %d on the scale (base %d, %.0f g base + %d g of %d tints, stirred %d%%), scale %d g"), Tin->Id,
				Tin->Mix.Base, Tin->Mix.BaseGrams, FMath::RoundToInt(Tin->Mix.TintGrams() / 10.0f) * 10, Tin->Mix.Tints.Num(),
				FMath::RoundToInt(Tin->Mix.Stir * 10.0f) * 10, FMath::RoundToInt(P.ScaleGrams() / 10.0f) * 10);   // (rounded: a line per real change, not per gram)
		else
			Bench += TEXT(", scale empty");
		if (P.PourTint != INDEX_NONE) Bench += FString::Printf(TEXT(", pouring tint %d"), P.PourTint);
		Bench += P.ShakerTin != 0 ? FString::Printf(TEXT(", tin %d in the shaker"), P.ShakerTin) : FString(TEXT(", shaker empty"));
		Where += (Where.IsEmpty() ? TEXT("") : TEXT("; ")) + Bench;
	}
	if (Where != LoggedBikes)
	{
		LoggedBikes = Where;
		UE_LOG(LogTemp, Log, TEXT("Torque net: shed from the host (version %d): %s"), Shed.Version, Where.IsEmpty() ? TEXT("no bikes") : *Where);
	}
}

void ATorqueGameState::SetWeather(int32 NewWeather, float FadeSeconds)
{
	if (!HasAuthority()) return;
	const int32 Kind = ((NewWeather % 3) + 3) % 3;
	Fade.FadeTo(TorqueWeather::Preset(Kind), FadeSeconds);
	if (FadeSeconds <= 0.0f) Weather = Kind;   // (otherwise it changes as the fade passes halfway)
	// (Live never reached keeps saying so while it changes by itself; the V key on a live day holds
	// its kind until the next live answer.)
	if (!(Mode == FTorqueSettings::WeatherLive && Net.Source == (uint8)ETorqueWeatherSource::LiveOffline))
		Net.Source = (uint8)(Mode == 0 ? ETorqueWeatherSource::ByItself : ETorqueWeatherSource::Fixed);
	AppliedAt = -1.0;
	SendNet();           // the others get it through OnRep_Net
	TickWeather(0.0f);   // and here
}

ATorqueGameState::ATorqueGameState()
{
	PrimaryActorTick.bCanEverTick = true;
}

void ATorqueGameState::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TickWeather(DeltaSeconds);
	if (!HasAuthority()) return;
	TickAwards(DeltaSeconds);   // [ride awards] (Coop/TorqueAwards.cpp)
	bTrainsOn = FTorqueSettings::Get().bTrains;   // [trains] (the host's, for everyone)
	bTrafficOn = FTorqueSettings::Get().bTraffic;   // [AI traffic] (the host's, for everyone)
	bBikersOn = FTorqueSettings::Get().bAiBikers;
	TrafficAmount = FTorqueSettings::Get().TrafficAmount;
	TrafficSpeed = FTorqueSettings::Get().TrafficSpeed;
	const FTorqueSettings& Set = FTorqueSettings::Get();
	// The weather changing by itself (Torque Shed's "Changes by itself"): every few minutes, a step to
	// the next kind along (sunny, overcast, wet roads), never straight from sun to rain, fading over a
	// few minutes. Live does the same while it has never reached the weather service.
	const bool bByItself = Mode == 0 || (Mode == FTorqueSettings::WeatherLive && Net.Source == (uint8)ETorqueWeatherSource::LiveOffline);
	if (bByItself && (WeatherChangeIn -= DeltaSeconds) <= 0.0)
	{
		WeatherChangeIn = FMath::FRandRange(300.0, 720.0);
		const int32 Next = Weather == 0 ? 1 : Weather == 2 ? 1 : (FMath::RandBool() ? 0 : 2);
		SetWeather(Next, 180.0f);
	}
	// Live: asking again every 15 minutes (sooner after a failure), and when the host has ridden out
	// towards the grid's edge (no more than every two minutes).
	if (Mode == FTorqueSettings::WeatherLive && !bFetching && GridNow.Valid())
	{
		double VLat = 0.0, VLon = 0.0, VAsl = 0.0, East = 0.0, North = 0.0;
		ViewGeo(VLat, VLon, VAsl);
		TorqueWeather::MetresBetween(GridNow.Lat, GridNow.Lon, VLat, VLon, East, North);
		if (FMath::Max(FMath::Abs(East), FMath::Abs(North)) > 0.75 * GridNow.StepM && GetWorld()->GetTimeSeconds() - LastFetchAt > 120.0)
			NextFetchIn = 0.0;
	}
	if (Mode == FTorqueSettings::WeatherLive && !bFetching && (NextFetchIn -= DeltaSeconds) <= 0.0) FetchLive(0);
	if (Mode == FTorqueSettings::WeatherLive && HasAuthority() && !bFetchingWide && GridNow.Valid() && (NextWideIn -= DeltaSeconds) <= 0.0) FetchWide();
	if (Mode == FTorqueSettings::WeatherLive && !bFetchingKp && (NextKpIn -= DeltaSeconds) <= 0.0) FetchKp();
	if (Mode == FTorqueSettings::WeatherLive && !bFetchingDust && GridNow.Valid() && (NextDustIn -= DeltaSeconds) <= 0.0) FetchDust();
	// The real time of day, or the day going by: a whole day in Settings' Day length of real minutes.
	const bool bTestRun = FParse::Param(FCommandLine::Get(), TEXT("TorqueNoInput")) || FParse::Param(FCommandLine::Get(), TEXT("TorqueNoSettings"));
	const bool bRealClock = Set.bRealClock && (!bTestRun || bRealClockTest);
	// (The sky bench holds its own sun: a day and a place of its choosing.)
	if (!bSunHeld) bRealSunNow = bRealClock;
	if (!bSunHeld && bRealClock) TickRealClock();
	else if (!bSunHeld && HasAuthority())
	{
		// A clock set in Settings (or running by itself) is today's clock at the place the weather is from:
		// the sun stands as it does there today at that hour, so 05:00 on a November morning is dark and
		// the sun comes up when the info panel says (beenster, build 141: 05:00 with a 07:29 sunrise was
		// broad daylight, because the sun was a midsummer one). Test runs keep the fixed summer sun their
		// shots were taken with.
		float Shift = 0.0f, Dec = 15.0f, SLat = 54.35f;
		if (!bTestRun)
		{
			const FDateTime Utc = FDateTime::UtcNow();
			const int32 Day = DayOfYearNow();
			const int32 Off = bUtcKnown ? UtcOffset : FMath::RoundToInt((FDateTime::Now() - Utc).GetTotalSeconds() / 900.0) * 900;
			Dec = (float)TorqueWeather::SunDeclination(Day);
			SLat = (float)LatitudeAt;
			Shift = (float)(LongitudeAt / 15.0 + TorqueWeather::EquationOfTime(Day) / 60.0 - Off / 3600.0);
		}
		if (FMath::Abs(SunShift - Shift) > 1e-4f || FMath::Abs(SunDec - Dec) > 1e-3f || FMath::Abs(SunLat - SLat) > 1e-3f)
		{
			SunShift = Shift;
			SunDec = Dec;
			SunLat = SLat;
			ApplySun();
			ForceNetUpdate();
		}
	}
	if (Set.bDayNight && !bRealClock && !bSunHeld)
	{
		if (Hour < 0.0f) Hour = BuiltAt;
		Hour = FMath::Fmod(Hour + DeltaSeconds * 24.0f / (60.0f * (float)FMath::Max(Set.DayLength, 1)), 24.0f);
		ApplySun();
		// To the others a few times a second (they move their own sun between).
		if (const UWorld* World = GetWorld(); World && World->GetTimeSeconds() - HourSentAt > 0.25)
		{
			HourSentAt = World->GetTimeSeconds();
			ForceNetUpdate();
		}
	}
}

void ATorqueGameState::SetHour(float NewHour)
{
	if (!HasAuthority()) return;
	Hour = NewHour < 0.0f ? -1.0f : FMath::Fmod(NewHour, 24.0f);
	ApplySun();
	ForceNetUpdate();
}

void ATorqueGameState::OnRep_Hour()
{
	TorqueWorld::RidePlan::SeasonMonth = RideDay > 0 ? DateOfDay(RideDay).GetMonth() : 0;
	ApplySun();
}

void ATorqueGameState::SetRideDay(int32 Day)
{
	if (!HasAuthority()) return;
	RideDay = FMath::Clamp(Day, 0, 366);
	// (the land's season is set when a ride's ground is planned: the next ride takes it)
	TorqueWorld::RidePlan::SeasonMonth = RideDay > 0 ? DateOfDay(RideDay).GetMonth() : 0;
	UE_LOG(LogTemp, Display, TEXT("Torque clock: ride date %s (day %d)"), RideDay > 0 ? *DayMonthText(DateOfDay(RideDay), true) : TEXT("today"), RideDay);
	ApplySun();   // (the sun's day itself follows in the next tick's sun, by DayOfYearNow)
	ForceNetUpdate();
}

int32 ATorqueGameState::DayOfYearNow() const
{
	return RideDay > 0 ? RideDay : FDateTime::UtcNow().GetDayOfYear();
}

FDateTime ATorqueGameState::DateOfDay(int32 DayOfYear)
{
	// (the year picked with the date in Settings > Gameplay, else this one)
	const int32 Picked = FTorqueSettings::Get().RideYear;
	const int32 Year = Picked > 0 ? Picked : FDateTime::UtcNow().GetYear();
	return FDateTime(Year, 1, 1) + FTimespan::FromDays(FMath::Clamp(DayOfYear, 1, FDateTime::DaysInYear(Year)) - 1);
}

FString ATorqueGameState::DayMonthText(const FDateTime& Date, bool bShort)
{
	static const TCHAR* Months[12] = {TEXT("January"), TEXT("February"), TEXT("March"), TEXT("April"), TEXT("May"), TEXT("June"), TEXT("July"),
		TEXT("August"), TEXT("September"), TEXT("October"), TEXT("November"), TEXT("December")};
	const FString Month = Months[FMath::Clamp(Date.GetMonth(), 1, 12) - 1];
	return FString::Printf(TEXT("%d %s"), Date.GetDay(), bShort ? *Month.Left(3) : *Month);
}

FDateTime ATorqueGameState::RideDate() const
{
	return RideDay > 0 ? DateOfDay(RideDay) : FDateTime::Now();
}

FString ATorqueGameState::ClockText(float Hours)
{
	const int32 Mins = FMath::RoundToInt(FMath::Fmod(FMath::Max(Hours, 0.0f), 24.0f) * 60.0f) % (24 * 60);
	return FString::Printf(TEXT("%02d:%02d"), Mins / 60, Mins % 60);
}

namespace
{
// The sun over Swaledale (54.35 N) in late spring (declination 15 degrees), by solar time: its height
// and its bearing from north, clockwise, in degrees.
void SunAt(double Hours, double& Elevation, double& Bearing, double LatDeg = 54.35, double DecDeg = 15.0)
{
	const double Lat = FMath::DegreesToRadians(LatDeg), Dec = FMath::DegreesToRadians(DecDeg);
	const double H = FMath::DegreesToRadians(15.0 * (Hours - 12.0));
	const double SinE = FMath::Sin(Lat) * FMath::Sin(Dec) + FMath::Cos(Lat) * FMath::Cos(Dec) * FMath::Cos(H);
	Elevation = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(SinE, -1.0, 1.0)));
	Bearing = FMath::RadiansToDegrees(FMath::Atan2(-FMath::Cos(Dec) * FMath::Sin(H),
		FMath::Sin(Dec) * FMath::Cos(Lat) - FMath::Cos(Dec) * FMath::Sin(Lat) * FMath::Cos(H)));
}
// The light's yaw for a bearing: the levels have x east and y south, and the light shines away from the sun.
double LightYaw(double Bearing)
{
	const double B = FMath::DegreesToRadians(Bearing);
	return FMath::RadiansToDegrees(FMath::Atan2(FMath::Cos(B), -FMath::Sin(B)));
}
} // namespace

void ATorqueGameState::ApplySun()
{
	UWorld* W = GetWorld();
	if (!W) return;
	if (!SunActorPtr.IsValid())
		for (TActorIterator<ADirectionalLight> It(W); It && !SunActorPtr.IsValid(); ++It) SunActorPtr = *It;
	ADirectionalLight* SunActor = SunActorPtr.Get();
	if (!SunActor || !SunActor->GetLightComponent())
	{
		if (AppliedDayLight < 0.0f)
		{
			AppliedDayLight = DayLight;
			ApplyWeather();
		}
		return;
	}
	if (!bSunCaptured)
	{
		// The level's own sun: which afternoon hour has the sun that high, and how far its bearing is turned.
		bSunCaptured = true;
		BuiltSun = SunActor->GetActorRotation();
		const double Height = FMath::Clamp(-(double)BuiltSun.Pitch, 1.0, 50.0);
		BuiltAt = 12.0f;
		for (double Hr = 12.0; Hr <= 21.0; Hr += 1.0 / 60.0)
		{
			double E = 0.0, B = 0.0;
			SunAt(Hr, E, B);
			BuiltAt = (float)Hr;
			if (E <= Height) break;
		}
		double E0 = 0.0, B0 = 0.0;
		SunAt(BuiltAt, E0, B0);
		SunYawOffset = FRotator::NormalizeAxis(BuiltSun.Yaw - LightYaw(B0));
	}
	if (Hour < 0.0f)
	{
		SunActor->SetActorRotation(BuiltSun);
		SunElevationNow = -(double)BuiltSun.Pitch;
		DayLight = 1.0f;
	}
	else
	{
		double E = 0.0, B = 0.0;
		SunAt(FMath::Fmod(Hour + SunShift + 48.0, 24.0), E, B, SunLat, SunDec);
		SunElevationNow = E;
		// Below the horizon the light goes on pointing at the real sun (down to the sky's lowest): the
		// atmosphere stays lit from below the horizon, so the glow sits where the sun went down, and the
		// planet's shadow keeps it off the ground. Day light follows the real light, through twilight.
		double Points = Sky ? Sky->LightElevationAt(E) : FMath::Max(E, 2.0);
		double PointsBearing = B;
		// The night (skies stage 5): the moon and the stars for this hour, today, here; once the sun's
		// light is gone and the moon is up, the light is the moon's (ATorqueSky dims it to moonlight).
		if (Sky)
		{
			Sky->SetSkyClock(SkyUnixAt(Hour), SunLat, LongitudeAt);
			double MoonE = 0.0, MoonB = 0.0;
			if (Sky->MoonLightsNow(E, MoonE, MoonB))
			{
				Points = MoonE;
				PointsBearing = MoonB;
			}
		}
		SunActor->SetActorRotation(FRotator(-Points, LightYaw(PointsBearing) + SunYawOffset, BuiltSun.Roll));
		DayLight = Sky ? Sky->DayLightAt(E) : FMath::SmoothStep(-4.0f, 6.0f, (float)E);
	}
	// The sun's brightness and the exposure with it, when the light has changed enough to see.
	if (AppliedDayLight < 0.0f || FMath::Abs(DayLight - AppliedDayLight) > 0.01f || (DayLight != AppliedDayLight && (DayLight == 0.0f || DayLight == 1.0f))
		|| FMath::Abs(SunElevationNow - AppliedSunElevation) > 0.2)
	{
		AppliedDayLight = DayLight;
		AppliedSunElevation = SunElevationNow;
		ApplyWeather();
	}
}

void ATorqueGameState::OnRep_Weather()
{
	// (The light follows Net; the bikes read the kind.)
}

// --- The weather engine (stage 1): one State, fading; the host's sent to everyone -------------------

void ATorqueGameState::SetFromState(const TorqueWeather::State& S)
{
	Fade.Set(S);
	Weather = TorqueWeather::NearestKind(S);
	AppliedAt = -1.0;
}

void ATorqueGameState::WeatherModeChanged(float FadeSeconds)
{
	if (!HasAuthority()) return;
	Mode = FTorqueSettings::Get().WeatherMode;
	GoToMode(FadeSeconds);
}

void ATorqueGameState::GoToMode(float FadeSeconds)
{
	if (Mode != FTorqueSettings::WeatherPreset && SkyShiftDays != 0.0)
	{
		// (a preset sky's moon no more: the night sky back to today's)
		SkyShiftDays = 0.0;
		ApplySun();
	}
	if (Mode != FTorqueSettings::WeatherLive && (GridNow.Valid() || GridBefore.Valid()))
	{
		// (Not live: one weather for everyone again, the local differences fading out with the change.)
		SetGrid(TorqueWeather::Grid(), 0, FadeSeconds);
		SendGrid();
	}
	if (Mode != FTorqueSettings::WeatherLive && Mode != FTorqueSettings::WeatherPreset)
	{
		// (the space weather and the dust are the live feed's, or a preset's)
		SkyKp = -1.0f;
		SkyDust = -1.0f;
	}
	if (Mode != FTorqueSettings::WeatherPreset)
	{
		PresetDay = -1;
		PresetMeteors = -1.0f;
	}
	if (Mode == FTorqueSettings::WeatherLive)
	{
		NextKpIn = FMath::Min(NextKpIn, 15.0);
		NextDustIn = FMath::Min(NextDustIn, 25.0);
	}
	if (Mode != FTorqueSettings::WeatherLive && GridWide.Valid())
	{
		GridWide = TorqueWeather::Grid();
		GridWideAt = 0;
		NextWideIn = 20.0;
		SendWide();
	}
	if (Mode >= 1 && Mode <= 3)
	{
		SetWeather(Mode - 1, FadeSeconds);
		return;
	}
	if (Mode == FTorqueSettings::WeatherPreset)
	{
		HoldPreset(FadeSeconds);
		return;
	}
	if (Mode == 0)
	{
		Net.Source = (uint8)ETorqueWeatherSource::ByItself;
		WeatherChangeIn = FMath::FRandRange(300.0, 720.0);
		SendNet();
		return;
	}
	// Live: the last answer at once when it's recent (a start with no internet carries on with it), and ask now.
	FString Saved;
	FString SavedAt;
	TorqueWeather::State Last;
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	const bool bHave = GConfig && GConfig->GetString(TEXT("TorqueWeather"), TEXT("Last"), Saved, GGameUserSettingsIni)
		&& GConfig->GetString(TEXT("TorqueWeather"), TEXT("LastAt"), SavedAt, GGameUserSettingsIni)
		&& TorqueWeather::Load(TCHAR_TO_UTF8(*Saved), Last);
	const int64 Then = bHave ? FCString::Atoi64(*SavedAt) : 0;
	if (bHave && Now - Then < 3 * 3600)
	{
		Fade.FadeTo(Last, FadeSeconds > 0.0f ? 30.0 : 0.0);
		if (FadeSeconds <= 0.0f) Weather = TorqueWeather::NearestKind(Last);
		Net.Source = (uint8)ETorqueWeatherSource::LiveLastKnown;
		Net.FetchedAt = Then;
	}
	else
		Net.Source = (uint8)ETorqueWeatherSource::LiveWaiting;
	bLiveApplied = false;
	LiveFailures = 0;
	NextFetchIn = 0.0;
	if (!bFetching) FetchLive(0);
	AppliedAt = -1.0;
	SendNet();
}

void ATorqueGameState::SendNet()
{
	if (!HasAuthority()) return;
	const uint8 Source = Net.Source;
	const int64 FetchedAt = Net.FetchedAt;
	Net = NetOf(Fade.Now);
	Net.Source = Source;
	Net.FetchedAt = FetchedAt;
	if (const UWorld* World = GetWorld()) NetSentAt = World->GetRealTimeSeconds();
	ForceNetUpdate();
}

void ATorqueGameState::OnRep_Net()
{
	if (HasAuthority()) return;
	const TorqueWeather::State S = StateOf(Net);
	// The host sends a fade a couple of times a second: ease between, so it stays smooth here too.
	if (AppliedAt < 0.0) Fade.Set(S);
	else Fade.FadeTo(S, 0.6);
}

void ATorqueGameState::TickWeather(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	if (!World) return;
	const bool bMoved = Fade.Tick(DeltaSeconds);
	const double Now = World->GetRealTimeSeconds();
	// The weather here: the shared weather made local from the grid (every frame: it's cheap), shown
	// when it has changed enough to see.
	UpdateHere();
	// [OSM stage 5D] The traffic lights' clock, every frame: the server's seconds, so every rider sees the
	// same colour, kept under an hour (a whole number of cycles) for the float's sake.
	if (WeatherMpc && WeatherMpc->GetScalarParameterByName(FName(TEXT("Signals"))))
		UKismetMaterialLibrary::SetScalarParameterValue(World, WeatherMpc, FName(TEXT("Signals")), (float)FMath::Fmod((double)GetServerWorldTimeSeconds(), 3600.0));
	const bool bHereMoved = HereAt >= 0.0 && Now - AppliedAt >= 0.1 && (FMath::Abs(Here.Cloud - HereApplied.Cloud) > 0.01
		|| FMath::Abs(Here.Rain - HereApplied.Rain) > 0.03 || FMath::Abs(Here.RoadWet - HereApplied.RoadWet) > 0.01
		|| FMath::Abs(Here.Puddles - HereApplied.Puddles) > 0.01 || FMath::Abs(Here.SnowDepth - HereApplied.SnowDepth) > 0.002 || FMath::Abs(Here.Air - HereApplied.Air) > 0.2
		|| FMath::Abs(Here.Wind - HereApplied.Wind) > 0.2 || FMath::Abs(Here.LowCloud - HereApplied.LowCloud) > 0.01
		|| FMath::Abs(Here.MidCloud - HereApplied.MidCloud) > 0.01 || FMath::Abs(Here.HighCloud - HereApplied.HighCloud) > 0.01
		|| FMath::Abs(Here.Visibility - HereApplied.Visibility) > 0.03 * HereApplied.Visibility);
	if (HasAuthority())
	{
		const int32 Kind = TorqueWeather::NearestKind(Fade.Now);
		if (Kind != Weather) Weather = Kind;
		// To everyone: twice a second while it fades, and as it ends.
		if (bMoved && (!Fade.Fading() || NetSentAt < 0.0 || Now - NetSentAt >= 0.5)) SendNet();
	}
	// Riding up into low cloud (or out of it): the haze follows the camera's height, checked four
	// times a second.
	bool bHazeMoved = false;
	if (Now - HazeCheckAt >= 0.25)
	{
		HazeCheckAt = Now;
		bHazeMoved = FMath::Abs(HazeNow() - AppliedHaze) > 0.05f * FMath::Max(AppliedHaze, 1.0f);
	}
	// On the screen: ten times a second while it fades (the light moves slowly), and as it ends.
	// At night the exposure follows the camera in and out of the shed.
	const bool bOpenMoved = DayLight < 0.99f && FMath::Abs(WeatherOpen() - AppliedOpen) > 0.05f && Now - AppliedAt >= 0.1;
	if (AppliedAt < 0.0 || bHazeMoved || bHereMoved || bOpenMoved || (bMoved && (!Fade.Fading() || Now - AppliedAt >= 0.1)))
	{
		AppliedAt = Now;
		HereApplied = Here;
		ApplyWeather();
	}
}

FString ATorqueGameState::ComingText() const
{
	// [skies stage 6] From the near grid's forecast hours ("rain in about an hour").
	if (!GridNow.Valid()) return FString();
	const double Since = (double)FMath::Max<int64>(FDateTime::UtcNow().ToUnixTimestamp() - GridFetchedNow, 0);
	return UTF8_TO_TCHAR(TorqueWeather::ComingWords(GridNow, Since).c_str());
}

FString ATorqueGameState::WeatherText(bool bImperial) const
{
	static const TCHAR* Kinds[] = {TEXT("sunny"), TEXT("overcast"), TEXT("wet roads")};
	const FString Words = UTF8_TO_TCHAR(TorqueWeather::Describe(Here, bImperial).c_str());
	const int64 Mins = Net.FetchedAt > 0 ? FMath::Max<int64>((FDateTime::UtcNow().ToUnixTimestamp() - Net.FetchedAt) / 60, 0) : -1;
	const FString Ago = Mins < 0 ? FString() : Mins < 1 ? FString(TEXT("just now")) : Mins < 120 ? FString::Printf(TEXT("%lld min ago"), Mins)
		: FString::Printf(TEXT("%lld hours ago"), Mins / 60);
	switch ((ETorqueWeatherSource)Net.Source)
	{
	case ETorqueWeatherSource::Live:
	{
		const FString Coming = ComingText();
		return FString::Printf(TEXT("Live: %s (updated %s)%s%s"), *Words, *Ago, Coming.IsEmpty() ? TEXT("") : TEXT("; "), *Coming);
	}
	case ETorqueWeatherSource::LiveLastKnown: return FString::Printf(TEXT("Live, last known: %s (no connection; from %s)"), *Words, *Ago);
	case ETorqueWeatherSource::LiveWaiting: return TEXT("Live: asking the weather service...");
	case ETorqueWeatherSource::LiveOffline: return FString::Printf(TEXT("Live: no connection, changing by itself meanwhile (%s now)"), Kinds[FMath::Clamp(Weather, 0, 2)]);
	default:
		if (const FString Held = SkyPresetLabel(); !Held.IsEmpty()) return FString::Printf(TEXT("Preset sky: %s"), *Held);
		return Kinds[FMath::Clamp(Weather, 0, 2)];
	}
}

// --- Live (stage 2) -----------------------------------------------------------------------------------

void ATorqueGameState::FetchLive(int32 Feed)
{
	if (!HasAuthority()) return;
	// Open-Meteo: the grid round where the host is now (snapped, so riding about doesn't move it);
	// MET Norway, the backup, one place.
	double VLat = LatitudeAt, VLon = LongitudeAt, VAsl = 0.0;
	ViewGeo(VLat, VLon, VAsl);
	TorqueWeather::SnapCentre(VLat, VLon, GRID_STEP_M, FetchLat, FetchLon);
	if (const UWorld* World = GetWorld()) LastFetchAt = World->GetTimeSeconds();
	const std::string Url = Feed == 0 ? TorqueWeather::OpenMeteoGridUrl(FetchLat, FetchLon, GRID_N, GRID_STEP_M) : TorqueWeather::MetNoUrl(VLat, VLon);
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(UTF8_TO_TCHAR(Url.c_str()));
	Req->SetVerb(TEXT("GET"));
	// (MET Norway asks every app to name itself.)
	Req->SetHeader(TEXT("User-Agent"), TEXT("TorqueShedUE/0.1 (free hobby motorcycle game)"));
	Req->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Req->SetTimeout(15.0f);
	TWeakObjectPtr<ATorqueGameState> Self(this);
	Req->OnProcessRequestComplete().BindLambda([Self, Feed](FHttpRequestPtr, FHttpResponsePtr Resp, bool bConnected)
	{
		ATorqueGameState* GS = Self.Get();
		if (!GS) return;
		const bool bOk = bConnected && Resp.IsValid() && EHttpResponseCodes::IsOk(Resp->GetResponseCode());
		const FString Body = Resp.IsValid() ? Resp->GetContentAsString() : FString();
		if (!bOk && Resp.IsValid() && !Body.IsEmpty() && Feed == 0)
		{
			// (Open-Meteo says why in JSON.)
			TorqueWeather::State Ignored;
			std::string Why;
			TorqueWeather::ParseOpenMeteo(TCHAR_TO_UTF8(*Body), Ignored, nullptr, &Why);
			GS->LiveFailed(Feed, FString::Printf(TEXT("HTTP %d %s"), Resp->GetResponseCode(), UTF8_TO_TCHAR(Why.c_str())));
			return;
		}
		if (!bOk)
		{
			GS->LiveFailed(Feed, Resp.IsValid() ? FString::Printf(TEXT("HTTP %d"), Resp->GetResponseCode()) : FString(TEXT("no connection")));
			return;
		}
		GS->LiveAnswer(Feed, true, Body);
	});
	bFetching = true;
	LiveRequest = Req;
	UE_LOG(LogTemp, Log, TEXT("Torque weather: asking %s for %.4f, %.4f%s"), Feed == 0 ? TEXT("Open-Meteo") : TEXT("MET Norway"),
		Feed == 0 ? FetchLat : VLat, Feed == 0 ? FetchLon : VLon, Feed == 0 ? *FString::Printf(TEXT(" (%dx%d points %.1f km apart)"), GRID_N, GRID_N, GRID_STEP_M / 1000.0) : TEXT(""));
	Req->ProcessRequest();
}

void ATorqueGameState::FetchWide()
{
	// The wider ring: Open-Meteo for 49 points 12 km apart round the host, snapped as the near grid is.
	double VLat = LatitudeAt, VLon = LongitudeAt, VAsl = 0.0;
	ViewGeo(VLat, VLon, VAsl);
	TorqueWeather::SnapCentre(VLat, VLon, WIDE_STEP_M, WideLat, WideLon);
	const std::string Url = TorqueWeather::OpenMeteoGridUrl(WideLat, WideLon, WIDE_N, WIDE_STEP_M);
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(UTF8_TO_TCHAR(Url.c_str()));
	Req->SetVerb(TEXT("GET"));
	Req->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Req->SetTimeout(20.0f);
	TWeakObjectPtr<ATorqueGameState> Self(this);
	Req->OnProcessRequestComplete().BindLambda([Self](FHttpRequestPtr, FHttpResponsePtr Resp, bool bConnected)
	{
		ATorqueGameState* GS = Self.Get();
		if (!GS) return;
		GS->bFetchingWide = false;
		GS->WideRequest.Reset();
		const bool bOk = bConnected && Resp.IsValid() && EHttpResponseCodes::IsOk(Resp->GetResponseCode());
		TorqueWeather::Grid G;
		long long When = 0;
		std::string Why = bOk ? std::string() : std::string("no answer");
		if (bOk && TorqueWeather::ParseOpenMeteoGrid(TCHAR_TO_UTF8(*Resp->GetContentAsString()), GS->WideLat, GS->WideLon, WIDE_N, WIDE_STEP_M, G, &When, nullptr, &Why))
		{
			GS->GridWide = G;
			GS->GridWideAt = FDateTime::UtcNow().ToUnixTimestamp();
			GS->SendWide();
			GS->NextWideIn = 30.0 * 60.0;
			double Wettest = 0.0;
			for (const TorqueWeather::State& P : G.Points) Wettest = FMath::Max(Wettest, P.Rain);
			UE_LOG(LogTemp, Log, TEXT("Torque weather: wider ring %dx%d, %.0f km apart, round %.3f, %.3f: wettest %.1f mm/h; rain near %.1f mm/h"),
				WIDE_N, WIDE_N, WIDE_STEP_M / 1000.0, GS->WideLat, GS->WideLon, Wettest, GS->RainNearNow());
		}
		else
		{
			GS->NextWideIn = 10.0 * 60.0;
			UE_LOG(LogTemp, Warning, TEXT("Torque weather: wider ring failed: %s"), UTF8_TO_TCHAR(Why.c_str()));
		}
	});
	bFetchingWide = true;
	WideRequest = Req;
	Req->ProcessRequest();
}

void ATorqueGameState::FetchKp()
{
	// NOAA's planetary K index (free, public): a list of rows, a header first, the latest last.
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(TEXT("https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json"));
	Req->SetVerb(TEXT("GET"));
	Req->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Req->SetTimeout(20.0f);
	TWeakObjectPtr<ATorqueGameState> Self(this);
	Req->OnProcessRequestComplete().BindLambda([Self](FHttpRequestPtr, FHttpResponsePtr Resp, bool bConnected)
	{
		ATorqueGameState* GS = Self.Get();
		if (!GS) return;
		GS->bFetchingKp = false;
		GS->NextKpIn = 3.0 * 3600.0;
		TorqueFit::Json Root;
		std::string Why;
		float Kp = -1.0f;
		if (bConnected && Resp.IsValid() && EHttpResponseCodes::IsOk(Resp->GetResponseCode())
			&& TorqueFit::Json::Parse(TCHAR_TO_UTF8(*Resp->GetContentAsString()), Root, &Why) && Root.IsArray())
			for (const TorqueFit::Json& Row : Root.A)
			{
				// (rows are [time, Kp, ...] as text or numbers; older rows first; objects in newer versions)
				const TorqueFit::Json* V = Row.IsArray() && Row.A.size() > 1 ? &Row.A[1] : Row.IsObject() ? Row.Get("Kp") : nullptr;
				if (V && V->IsNumber()) Kp = (float)V->N;
				else if (V && V->IsString() && !V->S.empty() && (std::isdigit((unsigned char)V->S[0]) != 0)) Kp = (float)std::atof(V->S.c_str());
			}
		if (Kp >= 0.0f && GS->Mode == FTorqueSettings::WeatherLive)
		{
			GS->SkyKp = Kp;
			GS->ForceNetUpdate();
			UE_LOG(LogTemp, Log, TEXT("Torque sky: space weather Kp %.2f (NOAA)"), Kp);
		}
		else
		{
			GS->NextKpIn = 20.0 * 60.0;
			UE_LOG(LogTemp, Warning, TEXT("Torque sky: no Kp index (%s)"), Why.empty() ? TEXT("no answer") : UTF8_TO_TCHAR(Why.c_str()));
		}
	});
	bFetchingKp = true;
	Req->ProcessRequest();
}

void ATorqueGameState::FetchDust()
{
	// Open-Meteo's air quality (CAMS): the dust over the grid's centre, micrograms per cubic metre.
	char Buf[160];
	std::snprintf(Buf, sizeof(Buf), "https://air-quality-api.open-meteo.com/v1/air-quality?latitude=%.4f&longitude=%.4f&current=dust", GridNow.Lat, GridNow.Lon);
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(UTF8_TO_TCHAR(Buf));
	Req->SetVerb(TEXT("GET"));
	Req->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Req->SetTimeout(20.0f);
	TWeakObjectPtr<ATorqueGameState> Self(this);
	Req->OnProcessRequestComplete().BindLambda([Self](FHttpRequestPtr, FHttpResponsePtr Resp, bool bConnected)
	{
		ATorqueGameState* GS = Self.Get();
		if (!GS) return;
		GS->bFetchingDust = false;
		GS->NextDustIn = 3600.0;
		TorqueFit::Json Root;
		const TorqueFit::Json* Cur = nullptr;
		if (bConnected && Resp.IsValid() && EHttpResponseCodes::IsOk(Resp->GetResponseCode())
			&& TorqueFit::Json::Parse(TCHAR_TO_UTF8(*Resp->GetContentAsString()), Root) && Root.IsObject())
			Cur = Root.Get("current");
		const TorqueFit::Json* Dust = Cur ? Cur->Get("dust") : nullptr;
		if (Dust && Dust->IsNumber() && GS->Mode == FTorqueSettings::WeatherLive)
		{
			GS->SkyDust = (float)FMath::Max(Dust->N, 0.0);
			GS->ForceNetUpdate();
			UE_LOG(LogTemp, Log, TEXT("Torque sky: dust %.0f ug/m3 (Open-Meteo air quality)"), GS->SkyDust);
		}
		else
		{
			GS->NextDustIn = 20.0 * 60.0;
			UE_LOG(LogTemp, Warning, TEXT("Torque sky: no dust figure"));
		}
	});
	bFetchingDust = true;
	Req->ProcessRequest();
}

double ATorqueGameState::ValleyAslNow() const
{
	if (!GridNow.Valid()) return -1.0;
	double Lowest = 1e9;
	for (double E : GridNow.Elevation) Lowest = FMath::Min(Lowest, E);
	return Lowest;
}

double ATorqueGameState::RainNearNow() const
{
	// Each point's rain, carried on the low cloud's wind since it was asked, fading out by 35 km away.
	double VLat = LatitudeAt, VLon = LongitudeAt, VAsl = 0.0;
	ViewGeo(VLat, VLon, VAsl);
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	double Most = 0.0;
	auto Look = [&](const TorqueWeather::Grid& G, int64 At) {
		if (!G.Valid()) return;
		const double Since = (double)FMath::Max<int64>(Now - At, 0);
		const double Half = (G.N - 1) * 0.5;
		for (int32 Row = 0; Row < G.N; ++Row)
			for (int32 Col = 0; Col < G.N; ++Col)
			{
				const TorqueWeather::State& P = G.Points[Row * G.N + Col];
				if (P.Rain <= 0.0) continue;
				const double To = FMath::DegreesToRadians(P.Wind850From + 180.0);
				const double PE = (Col - Half) * G.StepM + FMath::Sin(To) * P.Wind850 * Since;
				const double PN = (Half - Row) * G.StepM + FMath::Cos(To) * P.Wind850 * Since;
				double E = 0.0, N = 0.0;
				TorqueWeather::MetresBetween(G.Lat, G.Lon, VLat, VLon, E, N);
				const double Dist = FMath::Sqrt(FMath::Square(PE - E) + FMath::Square(PN - N));
				Most = FMath::Max(Most, P.Rain * FMath::Clamp(1.0 - Dist / 35000.0, 0.0, 1.0));
			}
	};
	Look(GridNow, GridFetchedNow);
	Look(GridWide, GridWideAt);
	return Most;
}

void ATorqueGameState::LiveAnswer(int32 Feed, bool, const FString& Body)
{
	bFetching = false;
	LiveRequest.Reset();
	TorqueWeather::State S;
	TorqueWeather::Grid G;
	long long When = 0;
	int32 UtcGiven = 0;
	std::string Why;
	const std::string Text = TCHAR_TO_UTF8(*Body);
	const bool bParsed = Feed == 0 ? TorqueWeather::ParseOpenMeteoGrid(Text, FetchLat, FetchLon, GRID_N, GRID_STEP_M, G, &When, &UtcGiven, &Why)
		: TorqueWeather::ParseMetNo(Text, S, &When, &Why);
	if (bParsed && Feed == 0) S = G.Centre();
	if (!bParsed)
	{
		LiveFailed(Feed, UTF8_TO_TCHAR(Why.c_str()));
		return;
	}
	if (Mode != FTorqueSettings::WeatherLive) return;   // (switched off while it was asking)
	LiveFailures = 0;
	NextFetchIn = 15.0 * 60.0;
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	// The first answer of a ride shows at once if the ride has only just begun (you're still in the
	// shed); otherwise new data eases in over four minutes, so nothing pops.
	const UWorld* World = GetWorld();
	const bool bStart = !bLiveApplied && Net.Source != (uint8)ETorqueWeatherSource::LiveLastKnown && World && World->GetTimeSeconds() < 20.0;
	const double FadeFor = bStart ? 0.0 : !bLiveApplied ? 30.0 : 240.0;
	Fade.FadeTo(S, FadeFor);
	// The weather here from the grid (none from the backup, which gives one place).
	SetGrid(G, Now, FadeFor);
	SendGrid();
	if (Feed == 0)
	{
		UtcOffset = UtcGiven;
		bUtcKnown = true;
		if (GConfig) GConfig->SetInt(TEXT("TorqueWeather"), TEXT("UtcOffset"), UtcGiven, GGameUserSettingsIni);
	}
	if (bStart) Weather = TorqueWeather::NearestKind(S);
	bLiveApplied = true;
	Net.Source = (uint8)ETorqueWeatherSource::Live;
	Net.FetchedAt = Now;
	AppliedAt = -1.0;
	SendNet();
	if (GConfig)
	{
		GConfig->SetString(TEXT("TorqueWeather"), TEXT("Last"), UTF8_TO_TCHAR(TorqueWeather::Save(S).c_str()), GGameUserSettingsIni);
		GConfig->SetString(TEXT("TorqueWeather"), TEXT("LastAt"), *FString::Printf(TEXT("%lld"), Now), GGameUserSettingsIni);
		GConfig->SetString(TEXT("TorqueWeather"), TEXT("LastFrom"), Feed == 0 ? TEXT("Open-Meteo") : TEXT("MET Norway"), GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	UE_LOG(LogTemp, Log, TEXT("Torque weather: live from %s: %s (road wet %.2f, rain %.1f mm/h, cloud %.0f%%, visibility %.0f m, data time %lld)"),
		Feed == 0 ? TEXT("Open-Meteo") : TEXT("MET Norway"), UTF8_TO_TCHAR(TorqueWeather::Describe(S, false).c_str()), S.RoadWet, S.Rain, S.Cloud * 100.0,
		S.Visibility, (long long)When);
}

void ATorqueGameState::LiveFailed(int32 Feed, const FString& Why)
{
	bFetching = false;
	LiveRequest.Reset();
	UE_LOG(LogTemp, Warning, TEXT("Torque weather: %s failed: %s"), Feed == 0 ? TEXT("Open-Meteo") : TEXT("MET Norway"), *Why);
	if (Mode != FTorqueSettings::WeatherLive) return;
	// The backup service next, then a wait that grows: 2, 5, then 10 minutes.
	if (Feed == 0)
	{
		FetchLive(1);
		return;
	}
	++LiveFailures;
	NextFetchIn = LiveFailures <= 1 ? 120.0 : LiveFailures == 2 ? 300.0 : 600.0;
	// No internet: carry on with the last weather; never reached (or hours old): change by itself meanwhile.
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	if (Net.FetchedAt > 0 && Now - Net.FetchedAt < 3 * 3600)
		Net.Source = (uint8)ETorqueWeatherSource::LiveLastKnown;
	else if (Net.Source != (uint8)ETorqueWeatherSource::LiveOffline)
	{
		Net.Source = (uint8)ETorqueWeatherSource::LiveOffline;
		WeatherChangeIn = FMath::FRandRange(300.0, 720.0);
	}
	SendNet();
}

// --- Weather across distance and the real time of day (stage 5) -----------------------------------

namespace
{
FTorqueWeatherNet NetOf(const TorqueWeather::State& S)
{
	FTorqueWeatherNet N;
	N.Cloud = (float)S.Cloud; N.Rain = (float)S.Rain; N.Snow = (float)S.Snow; N.Wind = (float)S.Wind;
	N.WindFrom = (float)S.WindFrom; N.Gust = (float)S.Gust; N.Air = (float)S.Air; N.Visibility = (float)S.Visibility;
	N.RoadWet = (float)S.RoadWet; N.Code = S.Code; N.LowCloud = (float)S.LowCloud; N.CloudBase = (float)S.CloudBase;
	N.Puddles = (float)S.Puddles;
	N.SnowDepth = (float)S.SnowDepth;
	N.MidCloud = (float)S.MidCloud; N.HighCloud = (float)S.HighCloud; N.Humidity = (float)S.Humidity; N.Cape = (float)S.Cape;
	N.FreezingLevel = (float)S.FreezingLevel; N.DirectSun = (float)S.DirectSun; N.DiffuseSun = (float)S.DiffuseSun;
	N.Wind850 = (float)S.Wind850; N.Wind850From = (float)S.Wind850From; N.Wind700 = (float)S.Wind700; N.Wind700From = (float)S.Wind700From;
	N.Wind300 = (float)S.Wind300; N.Wind300From = (float)S.Wind300From;
	N.Rh300 = (float)S.Rh300; N.T300 = (float)S.T300;
	return N;
}

TorqueWeather::State StateOf(const FTorqueWeatherNet& N)
{
	TorqueWeather::State S;
	S.Cloud = N.Cloud; S.Rain = N.Rain; S.Snow = N.Snow; S.Wind = N.Wind; S.WindFrom = N.WindFrom; S.Gust = N.Gust;
	S.Air = N.Air; S.Visibility = N.Visibility; S.RoadWet = N.RoadWet; S.Code = N.Code; S.LowCloud = N.LowCloud;
	S.CloudBase = N.CloudBase; S.Puddles = N.Puddles; S.SnowDepth = N.SnowDepth;
	S.MidCloud = N.MidCloud; S.HighCloud = N.HighCloud; S.Humidity = N.Humidity; S.Cape = N.Cape; S.FreezingLevel = N.FreezingLevel;
	S.DirectSun = N.DirectSun; S.DiffuseSun = N.DiffuseSun; S.Wind850 = N.Wind850; S.Wind850From = N.Wind850From;
	S.Wind700 = N.Wind700; S.Wind700From = N.Wind700From; S.Wind300 = N.Wind300; S.Wind300From = N.Wind300From;
	S.Rh300 = N.Rh300; S.T300 = N.T300;
	return S;
}
} // namespace

void ATorqueGameState::ViewGeo(double& Lat, double& Lon, double& Asl) const
{
	// This machine's camera (the levels: cm, x east, y south, z up, the origin at the route's
	// origin_geo), as a place on Earth.
	FVector At = FVector::ZeroVector;
	if (const UWorld* W = GetWorld())
		if (const APlayerController* PC = W->GetFirstPlayerController(); PC && PC->PlayerCameraManager)
			At = PC->PlayerCameraManager->GetCameraLocation();
	TorqueWeather::Offset(LatitudeAt, LongitudeAt, At.X / 100.0, -At.Y / 100.0, Lat, Lon);
	Asl = OriginAsl + At.Z / 100.0;
}

void ATorqueGameState::GeoAt(const FVector& At, double& Lat, double& Lon, double& Asl) const
{
	TorqueWeather::Offset(LatitudeAt, LongitudeAt, At.X / 100.0, -At.Y / 100.0, Lat, Lon);
	Asl = OriginAsl + At.Z / 100.0;
}

void ATorqueGameState::SetGrid(const TorqueWeather::Grid& G, int64 FetchedAt, double FadeSeconds)
{
	// The grid before fades out as this one fades in (both over the shared weather's own fade).
	GridBefore = GridNow;
	GridFetchedBefore = GridFetchedNow;
	GridNow = G;
	GridFetchedNow = FetchedAt;
	GridFadeFrom = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	GridFadeSeconds = FadeSeconds;
	if (FadeSeconds <= 0.0) GridBefore = TorqueWeather::Grid();
	UpdateHere();
}

namespace
{
// A grid as it goes over the network and back: its points, their ground and its forecast hours.
void GridToNet(const TorqueWeather::Grid& G, int64 FetchedAt, FTorqueWeatherGridNet& Out)
{
	Out.N = G.Valid() ? G.N : 0;
	Out.Lat = G.Lat;
	Out.Lon = G.Lon;
	Out.StepM = (float)G.StepM;
	Out.Points.Reset();
	Out.Elevation.Reset();
	Out.Ahead.Reset();
	Out.AheadIn.Reset();
	Out.FetchedAt = FetchedAt;
	if (!G.Valid()) return;
	for (size_t I = 0; I < G.Points.size(); ++I)
	{
		Out.Points.Add(NetOf(G.Points[I]));
		Out.Elevation.Add((float)G.Elevation[I]);
	}
	for (size_t H = 0; H < G.Ahead.size() && H < G.AheadIn.size(); ++H)
	{
		if (G.Ahead[H].size() != G.Points.size()) break;
		for (const TorqueWeather::State& S : G.Ahead[H]) Out.Ahead.Add(NetOf(S));
		Out.AheadIn.Add((float)G.AheadIn[H]);
	}
}

TorqueWeather::Grid GridOfNet(const FTorqueWeatherGridNet& In)
{
	TorqueWeather::Grid G;
	if (In.N < 2 || In.Points.Num() != In.N * In.N || In.Elevation.Num() != In.Points.Num()) return G;
	G.N = In.N;
	G.Lat = In.Lat;
	G.Lon = In.Lon;
	G.StepM = In.StepM;
	for (int32 I = 0; I < In.Points.Num(); ++I)
	{
		G.Points.push_back(StateOf(In.Points[I]));
		G.Elevation.push_back(In.Elevation[I]);
	}
	const int32 Per = In.Points.Num();
	for (int32 H = 0; H < In.AheadIn.Num() && (H + 1) * Per <= In.Ahead.Num(); ++H)
	{
		std::vector<TorqueWeather::State> Hour;
		Hour.reserve(Per);
		for (int32 I = 0; I < Per; ++I) Hour.push_back(StateOf(In.Ahead[H * Per + I]));
		G.Ahead.push_back(std::move(Hour));
		G.AheadIn.push_back(In.AheadIn[H]);
	}
	return G;
}
} // namespace

void ATorqueGameState::SendGrid()
{
	if (!HasAuthority()) return;
	GridToNet(GridNow, GridFetchedNow, GridNet);
	ForceNetUpdate();
}

void ATorqueGameState::SendWide()
{
	if (!HasAuthority()) return;
	GridToNet(GridWide, GridWideAt, WideNet);
	ForceNetUpdate();
}

void ATorqueGameState::OnRep_WideGrid()
{
	if (HasAuthority()) return;
	GridWide = GridOfNet(WideNet);
	GridWideAt = WideNet.FetchedAt;
}

TorqueSky::MapGrids ATorqueGameState::SkyGrids() const
{
	TorqueSky::MapGrids G;
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	if (GridNow.Valid())
	{
		G.Near = &GridNow;
		G.NearDriftS = (double)FMath::Max<int64>(Now - GridFetchedNow, 0);
	}
	if (GridWide.Valid())
	{
		G.Wide = &GridWide;
		G.WideDriftS = (double)FMath::Max<int64>(Now - GridWideAt, 0);
	}
	return G;
}

void ATorqueGameState::OnRep_Grid()
{
	if (HasAuthority()) return;
	const TorqueWeather::Grid G = GridOfNet(GridNet);
	// (Joining: at once. Later: eased in, as the host's shared weather is.)
	SetGrid(G, GridNet.FetchedAt, HereAt < 0.0 ? 0.0 : 240.0);
}

void ATorqueGameState::UpdateHere()
{
	const UWorld* World = GetWorld();
	if (!World) return;
	if (!GridNow.Valid() && !GridBefore.Valid())
	{
		Here = Fade.Now;
		HereAt = World->GetRealTimeSeconds();
		bHereLightEased = false;
		return;
	}
	const double Now = World->GetRealTimeSeconds();
	const double Unix = (double)FDateTime::UtcNow().ToUnixTimestamp();
	const double W = GridFadeSeconds <= 0.0 ? 1.0 : FMath::SmoothStep(0.0, 1.0, FMath::Clamp((Now - GridFadeFrom) / GridFadeSeconds, 0.0, 1.0));
	if (W >= 1.0) GridBefore = TorqueWeather::Grid();
	double Lat = 0.0, Lon = 0.0, Asl = 0.0;
	ViewGeo(Lat, Lon, Asl);
	TorqueWeather::State S = Fade.Now;
	if (GridBefore.Valid())
		S = TorqueWeather::AddDifference(S, TorqueWeather::GridAt(GridBefore, Lat, Lon, Asl, Unix - (double)GridFetchedBefore), GridBefore.Centre(), 1.0 - W);
	if (GridNow.Valid())
		S = TorqueWeather::AddDifference(S, TorqueWeather::GridAt(GridNow, Lat, Lon, Asl, Unix - (double)GridFetchedNow), GridNow.Centre(), W);
	// [build 170] The light figures eased: only their difference from the shared weather (Fade.Now), so a
	// preset or the host's weather still fades in its own time. A jump (a new ride, a teleport, a pause)
	// snaps.
	{
		const TorqueWeather::State& Base = Fade.Now;
		double TorqueWeather::State::* const Fields[] = {&TorqueWeather::State::Cloud, &TorqueWeather::State::LowCloud,
			&TorqueWeather::State::MidCloud, &TorqueWeather::State::HighCloud, &TorqueWeather::State::Humidity,
			&TorqueWeather::State::Visibility, &TorqueWeather::State::DirectSun, &TorqueWeather::State::DiffuseSun};
		const double EaseS = (double)FMath::Max(CVarRideLightEaseS.GetValueOnGameThread(), 0.0f);
		const double Step = HereAt >= 0.0 ? Now - HereAt : -1.0;
		const bool bSnap = !bHereLightEased || EaseS <= 0.0 || Step < 0.0 || Step > 2.0;
		const double K = bSnap ? 1.0 : 1.0 - FMath::Exp(-Step / EaseS);
		for (double TorqueWeather::State::* F : Fields)
		{
			// (the sunshine figures are below 0 where not known: those go straight through)
			if ((F == &TorqueWeather::State::DirectSun || F == &TorqueWeather::State::DiffuseSun) && (S.*F < 0.0 || Base.*F < 0.0))
			{
				HereLightDiff.*F = 0.0;
				continue;
			}
			const double Want = S.*F - Base.*F;
			HereLightDiff.*F += (Want - HereLightDiff.*F) * K;
			S.*F = Base.*F + HereLightDiff.*F;
		}
		S.Cloud = FMath::Clamp(S.Cloud, 0.0, 1.0);
		S.LowCloud = FMath::Clamp(S.LowCloud, 0.0, 1.0);
		S.MidCloud = FMath::Clamp(S.MidCloud, 0.0, 1.0);
		S.HighCloud = FMath::Clamp(S.HighCloud, 0.0, 1.0);
		S.Humidity = FMath::Clamp(S.Humidity, 0.0, 100.0);
		S.Visibility = FMath::Max(S.Visibility, 20.0);
		bHereLightEased = true;
	}
	Here = S;
	HereAt = Now;
}

void ATorqueGameState::TickRealClock()
{
	// The host's clock follows the real local time where the weather is from (Open-Meteo's offset
	// for the place; this PC's own until it has one), and the sun stands as it really does there today.
	const FDateTime Utc = FDateTime::UtcNow();
	const int32 Off = bUtcKnown ? UtcOffset : FMath::RoundToInt((FDateTime::Now() - Utc).GetTotalSeconds() / 900.0) * 900;
	const double UtcHours = Utc.GetHour() + Utc.GetMinute() / 60.0 + Utc.GetSecond() / 3600.0;
	const int32 Day = DayOfYearNow();
	const float Clock = (float)FMath::Fmod(UtcHours + Off / 3600.0 + 48.0, 24.0);
	SunDec = (float)TorqueWeather::SunDeclination(Day);
	SunLat = (float)LatitudeAt;
	SunShift = (float)(LongitudeAt / 15.0 + TorqueWeather::EquationOfTime(Day) / 60.0 - Off / 3600.0);
	if (FMath::Abs(Clock - Hour) < 1.0f / 3600.0f) return;
	Hour = Clock;
	ApplySun();
	// To the others every few seconds (the sun hardly moves between).
	if (const UWorld* World = GetWorld(); World && World->GetTimeSeconds() - ClockSentAt > 5.0)
	{
		ClockSentAt = World->GetTimeSeconds();
		ForceNetUpdate();
	}
}

FString ATorqueGameState::WeatherHereText() const
{
	double Lat = 0.0, Lon = 0.0, Asl = 0.0;
	ViewGeo(Lat, Lon, Asl);
	const TorqueWeather::State& H = Here;
	const TorqueWeather::State& C = Fade.Now;
	FString GridText = TEXT("no grid");
	if (GridNow.Valid())
	{
		double East = 0.0, North = 0.0;
		TorqueWeather::MetresBetween(GridNow.Lat, GridNow.Lon, Lat, Lon, East, North);
		GridText = FString::Printf(TEXT("grid %dx%d round %.4f, %.4f (here %.0f m east, %.0f m north of its centre; drifted %lld s)"), GridNow.N, GridNow.N,
			GridNow.Lat, GridNow.Lon, East, North, (long long)(FDateTime::UtcNow().ToUnixTimestamp() - GridFetchedNow));
	}
	return FString::Printf(TEXT("here %.4f, %.4f, %.0f m up: air %.1f C (shared %.1f), rain %.2f mm/h (shared %.2f), cloud %.0f%%, wind %.1f m/s from %.0f, gusts %.1f, road wet %.2f, puddles %.2f, visibility %.0f m, grip %.2f; %s; clock %s (sun shift %+.2f h, declination %.1f)"),
		Lat, Lon, Asl, H.Air, C.Air, H.Rain, C.Rain, H.Cloud * 100.0, H.Wind, H.WindFrom, H.Gust, H.RoadWet, H.Puddles, H.Visibility,
		TorqueWeather::WetGrip(H), *GridText, Hour < 0.0f ? TEXT("level's own") : *ClockText(Hour), SunShift, SunDec);
}

float ATorqueGameState::WeatherOpen() const
{
	return Fx ? Fx->OpenToSky() : 1.0f;
}

float ATorqueGameState::HazeNow() const
{
	// The viewer's height: this machine's camera, metres above sea level.
	double Asl = OriginAsl;
	if (const UWorld* W = GetWorld())
		if (const APlayerController* PC = W->GetFirstPlayerController(); PC && PC->PlayerCameraManager)
			Asl = OriginAsl + PC->PlayerCameraManager->GetCameraLocation().Z / 100.0;
	return (float)TorqueWeather::HazeAt(Here, Asl);
}

// Weather: the level is built sunny. As the sky dulls the sun dims and softens, the sky greys and the
// haze thickens; a wet day darkens a little more; real cloud is drawn at its real height and cover;
// and the roads take their wetness (the materials' Wetness, MPC_Weather). All of the sky is
// ATorqueSky's (Weather/TorqueSky.h, its looks in Data/Sky/sky_looks.json); the three presets give
// exactly the light the three kinds always had (SimTest sky_test). The bikes take the grip from the
// weather where they are (stage 4).
void ATorqueGameState::ApplyWeather()
{
	UWorld* W = GetWorld();
	if (!W) return;
	const TorqueWeather::State& St = Here;
	AppliedHaze = HazeNow();   // 1, or more in poor visibility or up in low cloud
	const float Open = FMath::Clamp(WeatherOpen(), 0.0f, 1.0f);
	AppliedOpen = Open;
	if (Sky)
	{
		// The ground under the viewer: the camera's height above sea level, less a rider's eye.
		double Lat = 0.0, Lon = 0.0, Asl = OriginAsl;
		ViewGeo(Lat, Lon, Asl);
		Sky->Apply(St, SunElevationNow, bRealSunNow, AppliedHaze, Asl - 1.5, Open, Asl, ValleyAslNow(), RainNearNow());
	}
	if (!WeatherMpc) WeatherMpc = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Buttertubs/Materials/MPC_Weather.MPC_Weather"));
	if (WeatherMpc)
	{
		// (Only those the collection has: the level's build adds the wind and cloud ones. The cloud
		// shadows' CloudShadow is the sky's.)
		auto SetMpc = [this, W](const TCHAR* Name, float Value) {
			if (WeatherMpc->GetScalarParameterByName(FName(Name))) UKismetMaterialLibrary::SetScalarParameterValue(W, WeatherMpc, FName(Name), Value);
		};
		SetMpc(TEXT("Wetness"), (float)FMath::Clamp(St.RoadWet, 0.0, 1.0));
		// The grass and trees sway with the real wind (1 is the breeze they were made with), leaning the
		// way it blows: x east, y south, so wind from the south west blows towards +x, -y.
		const double To = FMath::DegreesToRadians(St.WindFrom + 180.0);
		SetMpc(TEXT("Wind"), (float)TorqueWeather::SwayFromWind(St));
		SetMpc(TEXT("WindX"), (float)FMath::Sin(To));
		SetMpc(TEXT("WindY"), (float)-FMath::Cos(To));
		SetMpc(TEXT("Rain"), (float)TorqueWeather::RainShow(St));
		// Standing water: the road's edges first (inside of bends most), the middle after hours of rain.
		SetMpc(TEXT("Puddles"), (float)FMath::Clamp(St.Puddles, 0.0, 1.0));
		SetMpc(TEXT("Snow"), (float)TorqueWeather::SnowCover(St));
		// (Ride UK stage 7: lamps and lit windows come on, cat's eyes catch the headlight, as the light goes)
		SetMpc(TEXT("Night"), 1.0f - DayLight);
		// ([seasonal trees] fresh, turned, dropped: from the ride's date, or forced to spring, summer, autumn,
		// winter or summer again by torque.RideTreeSeason)
		static const float SeasonLeaves[6][3] = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.35f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.85f, 0.2f}, {0.0f, 1.0f, 0.97f}, {0.0f, 0.0f, 0.0f}};
		const int32 Season = FMath::Clamp(CVarTreeSeason.GetValueOnGameThread(), 0, 5);
		float Fresh = SeasonLeaves[Season][0], Turn = SeasonLeaves[Season][1], Drop = SeasonLeaves[Season][2];
		if (Season == 0) LeavesOnDay(DayOfYearNow(), Fresh, Turn, Drop);
		// ([real water stage 9] the tide here, by the ride's date and clock: the sea's water rises and falls
		// by Tide times its own half range (M_RideWater's offset, UV1), the beach wet up to TideHigh's)
		{
			double TLat = 0.0, TLon = 0.0, TAsl = OriginAsl;
			ViewGeo(TLat, TLon, TAsl);
			const FDateTime Day = RideDate();
			const double TideHours = Hour >= 0.0f ? double(Hour) : FDateTime::UtcNow().GetTimeOfDay().GetTotalHours();
			const double When = TorqueWorld::Tide::UnixOf(Day.GetYear(), Day.GetDayOfYear(), TideHours) + CVarTideShiftHours.GetValueOnGameThread() * 3600.0;
			const bool bTides = CVarTides.GetValueOnGameThread() != 0;
			SetMpc(TEXT("Tide"), bTides ? (float)TorqueWorld::Tide::Height(TLat, TLon, When) : 0.0f);
			SetMpc(TEXT("TideHigh"), bTides ? (float)TorqueWorld::Tide::LastHigh(TLat, TLon, When) : 0.0f);
			SetMpc(TEXT("WaterWaves"), CVarWaterWaves.GetValueOnGameThread() != 0 ? 1.0f : 0.0f);
		}
		SetMpc(TEXT("LeafFresh"), Fresh);
		SetMpc(TEXT("LeafTurn"), Turn);
		SetMpc(TEXT("LeafDrop"), Drop);
		// [lighting pass, build 170] the light through the leaves, less under a dull sky (ATorqueSky)
		SetMpc(TEXT("LeafGlow"), Sky ? (float)Sky->Now().LeafGlow : 1.0f);
		TorqueLeafFall::SetDrop(Drop);   // ([build 165] near broadleaves keep their fallen leaves' offset further out)
		if (Season != LoggedSeason || FMath::Abs(Drop - LoggedDrop) > 0.05f)
		{
			LoggedSeason = Season;
			LoggedDrop = Drop;
			UE_LOG(LogTemp, Log, TEXT("Torque trees: season %d (day %d): fresh %.2f, turn %.2f, drop %.2f"), Season, DayOfYearNow(), Fresh, Turn, Drop);
		}
	}
	// The log: as the kind changes (the tests read it), not ten times a second.
	if (Weather != LoggedKind)
	{
		LoggedKind = Weather;
		UE_LOG(LogTemp, Log, TEXT("Torque: weather %d"), Weather);
		if (Sky) UE_LOG(LogTemp, Log, TEXT("Torque sky: %s"), *Sky->Describe());
	}
}

void ATorqueGameState::ShareSkyDrift(int32 Layer, double East, double North)
{
	if (!HasAuthority()) return;
	FVector2D& To = Layer == 0 ? SkyDriftLow : Layer == 1 ? SkyDriftMid : SkyDriftHigh;
	To = FVector2D(East, North);
	bSkyDriftSet = true;
}

bool ATorqueGameState::SharedSkyDrift(int32 Layer, double& East, double& North) const
{
	const FVector2D& From = Layer == 0 ? SkyDriftLow : Layer == 1 ? SkyDriftMid : SkyDriftHigh;
	East = From.X;
	North = From.Y;
	return bSkyDriftSet;
}

const std::vector<TorqueSky::NamedSky>& ATorqueGameState::SkyPresets()
{
	// (Plain data, so a function's own copy is safe; read again when the file is changed, so skies can be
	// added and tuned with the game running.)
	static std::vector<TorqueSky::NamedSky> Skies;
	static FDateTime ReadStamp = FDateTime::MinValue();
	const FString Path = FPaths::Combine(FPaths::ProjectDir(), TEXT("Data/Sky/presets.json"));
	const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*Path);
	if (Stamp == ReadStamp) return Skies;
	ReadStamp = Stamp;
	FString Text;
	TorqueFit::Json Root;
	if (!FFileHelper::LoadFileToString(Text, *Path) || !TorqueFit::Json::Parse(TCHAR_TO_UTF8(*Text), Root))
	{
		UE_LOG(LogTemp, Warning, TEXT("Torque weather: preset skies %s unreadable"), *Path);
		return Skies;
	}
	Skies = TorqueSky::SkiesFromJson(Root);
	UE_LOG(LogTemp, Log, TEXT("Torque weather: %d preset skies"), (int32)Skies.size());
	return Skies;
}

void ATorqueGameState::HoldPreset(float FadeSeconds)
{
	const std::vector<TorqueSky::NamedSky>& Skies = SkyPresets();
	const TorqueSky::NamedSky* Pick = TorqueSky::FindSky(Skies, TCHAR_TO_UTF8(*FTorqueSettings::Get().WeatherPresetKey));
	if (!Pick && !Skies.empty()) Pick = &Skies[0];
	TorqueWeather::State S = TorqueWeather::Preset(TorqueWeather::Sunny);
	if (Pick)
	{
		S = Pick->Weather;
		if (!Pick->Recorded.empty())
		{
			// A recorded day: the live feed's answer as it was.
			FString Text;
			std::string Why;
			const FString DayPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Data/Sky/days"), UTF8_TO_TCHAR((Pick->Recorded + ".json").c_str()));
			TorqueWeather::State Day;
			if (FFileHelper::LoadFileToString(Text, *DayPath) && TorqueWeather::ParseOpenMeteo(TCHAR_TO_UTF8(*Text), Day, nullptr, &Why))
				S = Day;
			else
				UE_LOG(LogTemp, Warning, TEXT("Torque weather: recorded day %s unreadable (%s)"), *DayPath, UTF8_TO_TCHAR(Why.c_str()));
		}
	}
	Fade.FadeTo(S, FadeSeconds);
	if (FadeSeconds <= 0.0f) Weather = TorqueWeather::NearestKind(S);
	Net.Source = (uint8)ETorqueWeatherSource::Fixed;
	AppliedAt = -1.0;
	// [skies stage 7] What a preset shows off: the space weather, dust, a day of the year, meteors.
	SkyKp = Pick ? (float)Pick->Kp : -1.0f;
	SkyDust = Pick ? (float)Pick->Dust : -1.0f;
	PresetMeteors = Pick ? (float)Pick->MeteorsPerHour : -1.0f;
	PresetDay = Pick ? Pick->Day : -1;
	// The moon it asks for: the night sky's clock moved (at most a fortnight) to the nearest such moon.
	SkyShiftDays = 0.0;
	if (PresetDay > 0)
	{
		// (a day of the year: the night sky's clock moved to it, this year)
		SkyShiftDays = (double)(PresetDay - DayOfYearNow());
		ApplySun();
	}
	if (Pick && !Pick->Moon.empty())
	{
		const double Want = Pick->Moon == "full" ? 0.0 : Pick->Moon == "new" ? 180.0 : 90.0;
		const double DayShift = SkyShiftDays;
		const double Base = SkyUnixAt(Hour < 0.0f ? 12.0f : Hour);
		double Best = 1e9;
		for (double Days = -15.0; Days <= 15.0; Days += 0.25)
		{
			const TorqueNight::Moon M = TorqueNight::MoonAt(Base + Days * 86400.0, SunLat, LongitudeAt);
			const double Off = FMath::Abs(M.PhaseAngle - Want) + (Pick->Moon == "half" && !M.bWaxing ? 90.0 : 0.0);
			if (Off < Best)
			{
				Best = Off;
				SkyShiftDays = DayShift + Days;
			}
		}
		UE_LOG(LogTemp, Log, TEXT("Torque weather: preset sky's %s moon: the night sky %+.2f days on"), UTF8_TO_TCHAR(Pick->Moon.c_str()), SkyShiftDays);
		ApplySun();
	}
	// Showers round about (made up, round the rider): the weather map and rain shafts show them.
	if (Pick && Pick->Showers > 0)
	{
		double VLat = LatitudeAt, VLon = LongitudeAt, VAsl = 0.0;
		ViewGeo(VLat, VLon, VAsl);
		GridWide = TorqueSky::ShowersAround(S, VLat, VLon, Pick->Showers, Pick->ShowerRainMm, (unsigned)GetTypeHash(FString(UTF8_TO_TCHAR(Pick->Key.c_str()))));
		GridWideAt = FDateTime::UtcNow().ToUnixTimestamp();
		SendWide();
	}
	SendNet();
	TickWeather(0.0f);
}

void ATorqueGameState::ChooseSkyPreset(const FString& Key, int32 Dir)
{
	if (!HasAuthority()) return;
	const std::vector<TorqueSky::NamedSky>& Skies = SkyPresets();
	if (Skies.empty()) return;
	FTorqueSettings& Set = FTorqueSettings::Get();
	std::string Want = TCHAR_TO_UTF8(*Key);
	if (Dir != 0)
	{
		const int32 N = (int32)Skies.size();
		int32 At = -1;
		for (int32 I = 0; I < N; ++I)
			if (Skies[I].Key == TCHAR_TO_UTF8(*Set.WeatherPresetKey)) At = I;
		// (Not holding one yet: the first, or the last going back.)
		At = Set.WeatherMode != FTorqueSettings::WeatherPreset || At < 0 ? (Dir > 0 ? 0 : N - 1) : ((At + Dir) % N + N) % N;
		Want = Skies[At].Key;
	}
	const TorqueSky::NamedSky* Pick = TorqueSky::FindSky(Skies, Want);
	if (!Pick) return;
	Set.WeatherMode = FTorqueSettings::WeatherPreset;
	Set.WeatherPresetKey = UTF8_TO_TCHAR(Pick->Key.c_str());
	if (Pick->HasSun() && !Set.bRealClock)
	{
		Set.TimeOfDay = HourForSun(Pick->Sun, Pick->bEvening);
		SetHour(Set.TimeOfDay);
	}
	Set.Save();
	UE_LOG(LogTemp, Log, TEXT("Torque weather: preset sky %s"), *Set.WeatherPresetKey);
	WeatherModeChanged(0.0f);
}

FString ATorqueGameState::SkyPresetLabel() const
{
	if (Mode != FTorqueSettings::WeatherPreset) return FString();
	const TorqueSky::NamedSky* Pick = TorqueSky::FindSky(SkyPresets(), TCHAR_TO_UTF8(*FTorqueSettings::Get().WeatherPresetKey));
	return Pick ? FString(UTF8_TO_TCHAR(Pick->Label.c_str())) : FString();
}

float ATorqueGameState::HourForSun(double Elevation, bool bEvening) const
{
	// By solar time (morning before noon, evening after), the nearest height, then as the clock has it.
	double BestSolar = bEvening ? 18.0 : 6.0, BestOff = 1e9;
	for (double Solar = bEvening ? 12.0 : 0.0; Solar <= (bEvening ? 24.0 : 12.0); Solar += 1.0 / 60.0)
	{
		double E = 0.0, B = 0.0;
		SunAt(Solar, E, B, SunLat, SunDec);
		if (FMath::Abs(E - Elevation) < BestOff)
		{
			BestOff = FMath::Abs(E - Elevation);
			BestSolar = Solar;
		}
	}
	return (float)FMath::Fmod(BestSolar - SunShift + 48.0, 24.0);
}

void ATorqueGameState::BenchSky(const TorqueWeather::State& S, double Lat, int32 Day, double SolarHour)
{
	// Held: no fetching, no changing by itself, no grid; the sun of that day and place, as the real one.
	Mode = 1;
	SetGrid(TorqueWeather::Grid(), 0, 0.0);
	SetFromState(S);
	Net.Source = (uint8)ETorqueWeatherSource::Fixed;
	bSunHeld = true;
	bRealSunNow = true;
	SunDec = (float)TorqueWeather::SunDeclination(Day);
	SunLat = (float)Lat;
	SunShift = 0.0f;
	SkyDay = Day;
	Hour = (float)FMath::Fmod(SolarHour + 24.0, 24.0);
	UpdateHere();
	HereApplied = Here;
	AppliedDayLight = -1.0f;
	ApplySun();
	ApplyWeather();
	AppliedAt = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
}

double ATorqueGameState::SkyUnixAt(float ClockHour) const
{
	// The clock's hour as a moment (UTC): the sun's shift turns the clock into solar time, the longitude
	// and the equation of time turn that into Greenwich's (so a made clock and the real one agree).
	const FDateTime Utc = FDateTime::UtcNow();
	const int32 Day = SkyDay > 0 ? SkyDay : DayOfYearNow();
	const double UtHours = ClockHour + SunShift - LongitudeAt / 15.0 - TorqueWeather::EquationOfTime(Day) / 60.0;
	return (double)FDateTime(Utc.GetYear(), 1, 1).ToUnixTimestamp() + (Day - 1 + SkyShiftDays) * 86400.0 + UtHours * 3600.0;
}

ATorqueSky* ATorqueGameState::GetSky() const
{
	return Sky.Get();
}
