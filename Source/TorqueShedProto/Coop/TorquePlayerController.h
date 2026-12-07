// The pause menu (Esc, or Options / Start on a pad) and the Settings menu: graphics, sound,
// controller, character, and the controls. Drawn over the game by ATorqueHUD, worked with the
// keys, an Xbox pad or a PlayStation pad, like the start menu.
//
// As in Torque Shed, the pause menu of a player hosting co-op says exactly which address friends
// join with. Alone, it pauses the game; in co-op the world carries on.
//
// While a page is up, the bike and the walker leave the controls alone (MenuUp).
//
// It also carries this player's shed actions to the host in co-op (TorqueShedNet.h): a joined
// player's fits, paints and new bikes as they happen, washing summed ten times a second.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "SonyPad.h"
#include "TorqueMenuMouse.h"
#include "TorqueShedNet.h"
#include "TorquePing.h"
#include "TorqueRoutePlanner.h"
#include "TorqueAwards.h"
#include "TorquePlayerController.generated.h"

class AHUD;
class UCanvas;
class ATorqueProfilePreview;

class ATorqueBikePawn;
class AGameStateBase;

UCLASS()
class ATorquePlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ATorquePlayerController();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void PlayerTick(float DeltaTime) override;

	// A menu page is up (and for the frame after it closes, so the key that closed it does nothing
	// else): the pawn ignores the controls.
	static bool MenuUp(const AController* Controller);
	bool IsMenuUp() const;

	void OpenPause();
	void OpenSettings();   // the start menu's Settings
	void CloseMenu();
	void DrawMenu(AHUD* Hud, UCanvas* Canvas);
	// A short note from the host (a part that didn't fit), under the middle of the screen.
	void DrawNote(AHUD* Hud, UCanvas* Canvas);

	// The shed in co-op: a joined player's actions, for the host to apply.
	UFUNCTION(Server, Reliable) void ServerShed(const FTorqueShedRequestNet& Request);
	UFUNCTION(Client, Reliable) void ClientNote(const FString& Text);
	// [decals stage 5] Own pictures on decals (TorqueDecals::ShareOwn, "p" + 8 hex): a joined player's
	// go to the host as they're saved, and the host passes them on to everyone; a machine drawing one
	// it hasn't got asks the host once. Sent in pieces of DecalPiece bytes.
	void SendDecalPicture(const FString& Id);
	void WantDecalPicture(const FString& Id);
	UFUNCTION(Server, Reliable) void ServerDecalPicture(const FString& Id, int32 Total, int32 Offset, const TArray<uint8>& Bytes);
	UFUNCTION(Server, Reliable) void ServerWantDecalPicture(const FString& Id);
	UFUNCTION(Client, Reliable) void ClientDecalPicture(const FString& Id, int32 Total, int32 Offset, const TArray<uint8>& Bytes);
	// A note under the middle of the screen from this machine (a ping's "nothing there").
	void ShowNote(const FString& Text, double Seconds);
	// [info] A place picked in the riding info panel (beenster, Nov 13: "makes us want to ride off and
	// see it"): it becomes the Route planner's journey as a waypoint, from here (HereName) to it, then
	// on to where the Ride UK journey being ridden ends. In co-op it goes to everyone's planner, as a
	// pin dropped there does; alone it's kept as the last journey. Returns what to tell the rider.
	FString AddWaypoint(double Lat, double Lon, const FString& Name, double HereLat, double HereLon, const FString& HereName);

	// [ping] Torque Shed's ping (TorquePing.h): to the host, which names it and sends it to everyone,
	// and on each player's machine, shown for TorquePing::Life seconds with its chime.
	UFUNCTION(Server, Reliable) void ServerPing(const FTorquePingNet& NewPing);
	UFUNCTION(Client, Reliable) void ClientPing(const FTorquePingNet& NewPing);
	void DrawPings(UCanvas* Canvas);

	// A walker put somewhere at once (stepping up to the paint bench, the tests' looks): on a joined
	// copy a pawn moved there alone is snapped back by the host's movement, so the host moves it too.
	static void PlaceOnHost(APawn* Pawn, const FVector& At, const FRotator& View);
	UFUNCTION(Server, Reliable) void ServerPlace(FVector At, FRotator View);

	// [yard] A joined player riding their bike out into the shed's yard, or parking it and walking
	// back in: the host swaps the pawns (Shed/TorqueYard.h).
	UFUNCTION(Server, Reliable) void ServerRideYard(int32 Bay, bool bAtBike);
	UFUNCTION(Server, Reliable) void ServerGetOffYard();
	UFUNCTION(Server, Reliable) void ServerWalkBackIn();

	// [co-op] On the road, on foot by a mate's parked bike (their rider off it too), F rides it
	// (beenster, build 141): the host swaps the two riders' bikes over, and tells each rider's machine
	// which bike is theirs now and which they let go of (the asker gets on; the other stays on foot,
	// their old bike gone and the asker's left ticking over where it stood).
	UFUNCTION(Server, Reliable) void ServerTakeBike(ATorqueBikePawn* Theirs);
	UFUNCTION(Client, Reliable) void ClientSwappedBike(ATorqueBikePawn* NowMine, ATorqueBikePawn* Was, bool bRide, const FString& Whose);

	// [co-op] Joining (or rejoining) while the host is out on the road (beenster, build 155): no bike
	// handed out at once. The host holds the new rider back (bJoinWaiting, ATorqueGameMode) and their
	// game shows the join page: which of the shed's bikes to ride (one nobody else is on), then join
	// the ride on it, or wait in their own shed with the ride kept to rejoin (UTorqueSession::WaitInShed).
	bool bJoinWaiting = false;   // (the host's copy)
	UFUNCTION(Client, Reliable) void ClientChooseRideBike(bool bChoose);
	UFUNCTION(Server, Reliable) void ServerJoinRide(int32 Bay);
	// [ride bike] Guests pick too (beenster, build 175: "my friends should also get the same choice as
	// guests"): the host's Ride sends every joined rider the WHICH BIKE? list (Ask: the host's count of
	// asks), and the host sets off once each has answered (a pick, or Back for the bike they have) or
	// RideBikeWaitS has passed. Answers come back with the bay picked.
	UFUNCTION(Client, Reliable) void ClientPickRideBike(int32 Ask);
	UFUNCTION(Server, Reliable) void ServerRideBikePicked(int32 Ask, int32 Bay);
	void AskGuestsForBikes();          // (the host's)
	int32 RideBikeAsk = 0;             // the host's: its latest ask; a guest's: the ask being answered (0 none)
	double RideBikeAskedAt = 0.0;
	static constexpr double RideBikeWaitS = 60.0;
	void AnswerRideBikeAsk();          // (a guest's: this ask answered, with the bike they have now)
	// [co-op join] How this machine's player stands (build 169: a friend joined, saw the shed and couldn't
	// move): the map, the pawn and whether it's ours to move, the page up, the game paused, what the
	// walker says stops it walking. Logged on a joined machine 3, 10 and 30 s into each map, and by
	// the co-op test steps (TorqueShedTest coop:check). Empty Problem: it can be played.
	FString JoinState(FString* Problem = nullptr) const;
	// The host's: who hasn't planned the shared Ride UK journey yet, or (once asked) picked their bike
	// ("" for everyone has).
	FString RideWaitingFor() const;

	// [shed test] The tests' way to the menus (-TorqueShedAction's key presses don't reach the game):
	// "pause", "profile", "settings", "credits" or "close" (the world isn't paused, so the test runs on), and a
	// profile slider set by its name's first word ("jaw", "chin", ... or "height", "avatar").
	FString TestMenu(const FString& Which);
	FString TestFace(const FString& Slider, float Value);
	// [settings test] "set:<field>:<value>" (fov, timeofday, telemetry, ...): changed for the run, not saved.
	FString TestSet(const FString& Field, const FString& Value);

private:
	static constexpr int32 DecalPiece = 16 * 1024;
	TMap<FString, TArray<uint8>> DecalPieces;   // pictures part way here
	bool TakeDecalPiece(const FString& Id, int32 Total, int32 Offset, const TArray<uint8>& Bytes);
	// [co-op] The bike picker (Ride UK's WHICH BIKE?, the join page): a bay's name ("Bay 3: Simon's cruiser"), the other
	// rider who has picked it (empty: free), and the next free bike from From in direction Dir.
	FString RideBikeName(int32 Bay) const;
	FString RideBikeTakenBy(int32 Bay) const;
	int32 NextRideBike(int32 From, int32 Dir) const;
	// [ride bike] Why a bay's bike can't set off on a Ride UK journey ("" when it can): parts
	// missing or loose, fabrication owed, up on the lift (the shed's own ride check).
	FString RideBikeNotReady(int32 Bay) const;
	// [ride bike] The WHICH BIKE? page: every bike in the shed's bays, ready or not. bForRide: opened
	// by the Route planner's Ride, which sets off once one is picked; else it only picks yours.
	void OpenRideBikes(bool bForRide);
	bool bRideBikesForRide = false;
	enum class EPage : uint8 { None, Pause, Settings, Graphics, Sound, Gameplay, Controller, Character, Profile, Keys, PadCheck, RideBike, Credits, Route, SkyPresets, JoinRide, Awards, HelmetDecals };
	bool bChoosingRide = false;   // [co-op] the join page is this player's until they pick
	int32 JoinBay = INDEX_NONE;
	struct FRow
	{
		FString Label, Value, Hint;
		TFunction<void()> Choose;           // Enter / Cross / A
		TFunction<void(int32)> Step;        // Left / Right: -1 or +1
		bool bTyping = false;               // the name: letters typed go into it
		// [profile] A slider: drawn as a track with a knob at Frac (0..1); dragging calls SetFrac.
		float Frac = -1.0f;
		TFunction<void(float)> SetFrac;
		bool bFace = false;                 // the Profile picture shows the face for this row
		bool bHelmet = false;               // [profile] ... or your helmet on its own (and its colour picker)
		bool bCentred = false;              // [profile] the slider fills out from its middle
		TFunction<void()> Commit;           // a slider let go: saved and put on the game
		bool bToggle = false, bOn = false;  // an on / off switch, and which
		bool bDisabled = false;             // shown but not changeable here (the host's, in co-op)
		// Key bindings: the keys in each slot, the slot picked, and what else uses one of them.
		TArray<FString> Caps;
		int32 CapOn = -1;
		FString Warning;
		// [ride date] Boxes along the row (beenster, build 155: day, month and year pull-downs with a reset
		// button on the same line): a pull-down has Options (Pick the one showing) and Set; a button Press.
		struct FCell
		{
			FString Text;
			TArray<FString> Options;
			int32 Pick = -1;
			TFunction<void(int32)> Set;
			TFunction<void()> Press;
			bool IsDrop() const { return Options.Num() > 0 && (bool)Set; }
		};
		TArray<FCell> Cells;
		bool Works() const { return Choose || Step; }
	};

	EPage Page = EPage::None;
	TArray<EPage> Stack;
	// The Gameplay page's place while its Preset sky list is open (back to the same row after).
	int32 SkyListBackRow = 0, SkyListBackFirst = 0;
	void OpenSkyPresets();
	// Ride UK's Route planner (stage 4), a page of its own drawn full screen.
	TUniquePtr<FTorqueRoutePlanner> Planner;
	void OpenPlanner();
	// [ride awards] (Coop/TorqueAwards.h) The vote, the dashboard and the podium, a page of their own
	// opened for everyone when the host starts the awards; the game state they were last opened for.
	TUniquePtr<FTorqueAwardsScreen> AwardsScreen;
	TWeakObjectPtr<AGameStateBase> AwardsGS;
	int32 AwardsSeen = INDEX_NONE;
	void CheckAwards();
	// [co-op] A joined rider's game plans the host's journey (ATorqueGameState::RideJourney) as it
	// changes, and tells the host once it is ready to set off.
	void SyncRideJourney();
	FString RidePlanningFor, RideReadySent;
	double RideReadyAt = 0.0;
	// [co-op route, Dec 3] The host: its road for the journey goes out (ATorqueGameState::RideFollow) once
	// planned (FollowSentFor: the plan it was sent from). A guest: waits up to RideFollowWaitS from when it
	// first saw the code (RideCodeSeen, at RideCodeSeenAt) for the host's road before saying it is ready.
	void SendRideFollow();
	const void* FollowSentFor = nullptr;
	const void* FollowCheckedFor = nullptr;   // (a guest: the last plan held up against the host's road, and whether it kept to it)
	bool bFollowCheckedOk = false;
	FString RideCodeSeen;
	double RideCodeSeenAt = 0.0;
	static constexpr double RideFollowWaitS = 45.0;
	// [co-op join] Seconds into this map on a joined machine, for JoinState's log lines.
	TWeakObjectPtr<UWorld> JoinWorld;
	double JoinClock = 0.0;
	int32 JoinLogged = 0;
	int32 Selected = 0;
	uint64 ClosedFrame = 0;
	bool bPausedGame = false;
	double Clock = 0.0;

	TUniquePtr<FSonyPad> Pad;
	uint32 PrevButtons = 0;
	int32 StickY = 0, StickX = 0;
	double RepeatY = 0.0, RepeatX = 0.0;
	TArray<FIntPoint> Resolutions;
	// Settings > Controller > Key bindings: the action waiting for a key (-1 for none), into which of
	// its two slots, and the frame it started (the click or Enter that started it isn't the key).
	int32 ListenAction = -1, ListenSlot = 0, KeySlot = 0;
	uint64 ListenFrame = 0;
	void ReadKeyToBind();
	// A long page scrolls: the first row drawn.
	int32 FirstRow = 0;
	// Settings > Graphics > Avatar shadows, for people who arrive later (checked now and then).
	double ShadowCheckIn = 0.0;

	void Open(EPage P);
	void Back();
	FString Title() const;
	int32 TabIndex() const;      // Settings' tab open (0 Graphics .. 4 Profile), -1 for none
	// [profile] Settings > Profile (EPage::Character; EPage::Profile opens it too): you, your avatar and helmet.
	bool IsProfilePage() const { return Page == EPage::Character || Page == EPage::Profile; }
	void SwitchTab(int32 Dir);
	TArray<FRow> Rows();
	void Changed();
public:
	// Typing into a text row (a name): letters (Shift for capitals), digits, space, - and _,
	// Backspace, Delete clears, Ctrl+V pastes. Shared with the start menu.
	static void TypeText(APlayerController* PC, FString& Text, int32 Max);
private:
	void ReadMenuInput(float Dt);
	// The mouse on the menus (TorqueMenuMouse.h): where the last drawing put things, the pointer's
	// last place (a row is picked only when it moves), and the cursor shown while a menu is up.
	FTorqueMenuHits Hits;
	FVector2D LastMouse = FVector2D(-1.0, -1.0);
	bool bCursorMine = false;
	void UpdateCursor();
public:
	// Whether the pointer moved this frame (and where it is): shared with the start menu.
	static bool MouseMoved(APlayerController* PC, FVector2D& Last, FVector2D& Now);
private:
	bool WantsPause();

	// The shed in co-op.
	bool ForwardShed(const FTorqueShedRequest& Request);
	// The host: what the shed says to this (joined) player about what they did.
	void TellPeer(int32 Peer, const FString& Text, bool bOk);
	FDelegateHandle TellHandle;
	void SyncPlayerState(float Dt);
	FString SentActivity;
	int32 SentPlaces = -1;   // [places stage 7] the visited count last sent to the player state
	int32 SentBay = -2;
	bool bLookSent = false;
	FString Note;
	double NoteFor = 0.0;
	TArray<TorquePing::FShown> Pings;   // [ping] showing on this machine

	// [profile] Torque Shed's profile picture, top right of the Esc menu: it opens the Profile page
	// (your MetaHuman, height and face; Shed/TorqueProfile.h), which shows you beside its sliders.
	TWeakObjectPtr<ATorqueProfilePreview> Preview;
	// [ride date] A row's pull-down open (its row and box), the option lit, and the first one shown.
	int32 DropRow = -1, DropCell = -1, DropHot = 0, DropFirst = 0;
	static constexpr int32 DropShown = 10;
	void OpenDrop(const FRow& Row, int32 RowIndex, int32 Cell);
	bool DropInput(TArray<FRow>& List, int32 MoveX, int32 MoveY, bool bChoose, bool bBack);
	int32 DragRow = -1;         // the slider being dragged, and its track's ends on screen
	double DragX0 = 0.0, DragX1 = 1.0;
	bool bProfileSent = false;
	// [profile] The helmet's colour picker under the picture (as the shop's): the square (richness
	// across, brightness up), the hue strip and the named colours, where the last drawing put them,
	// and which is being dragged (0 none, 1 the square, 2 the strip).
	FBox2D PickSquare = FBox2D(ForceInit), PickHue = FBox2D(ForceInit);
	TArray<FBox2D> PickSwatches;   // [0] as it came, then each named colour
	int32 PickDrag = 0;
	bool HelmetPickerMouse(const FVector2D& Mouse, bool bJustDown);   // true when the mouse was the picker's
	void DrawHelmetPicker(UCanvas* Canvas, float X, float Y, float W, float H, float Px);
	FString SentHelmetDecals;   // [decals stage 4]
	bool bHelmetDecalsSent = false;
	void ProfileChanged();
	void UpdateProfilePreview();
	void DrawProfile(AHUD* Hud, UCanvas* Canvas);
public:
	// [helmet decals] Settings > Profile > Helmet decals: the decal editor on your helmet alone
	// (ATorqueDecalMode::OpenHelmet), a page of its own that has the keys and mouse until it closes.
	void OpenHelmetDecals();
};
