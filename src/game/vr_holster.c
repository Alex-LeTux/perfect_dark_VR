/* Engine adapter for the VR body holsters. See vr_holster.h. */
#include <ultra64.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../port/vr/vr_input.h"
#include "../../port/vr/vr_openxr.h"
#include "input.h"

#define VR_ACTIVATE_GRIP     0
#define VR_ACTIVATE_A_BUTTON 1
#define VR_ACTIVATE_B_BUTTON 2
#include "constants.h"
/* The port headers above bring stdbool.h; the engine's types.h defines bool as s32, which
 * replaced it anyway: undefining first only drops the redefinition warning */
#undef bool
#include "game/activemenu.h"
#include "game/bg.h"
#include "game/bondgun.h"
#include "game/game_0b0fd0.h"
#include "game/gfxmemory.h"
#include "game/hudmsg.h"
#include "game/inv.h"
#include "game/lv.h"
#include "game/modeldef.h"
#include "game/mtxf2lbulk.h"
#include "game/playermgr.h"
#include "game/quaternion.h"
#include "game/setuputils.h"
#include "game/vr_holster.h"
#include "game/vr_holster_core.h"
#include "game/vr_reload.h"
#include "lib/main.h"
#include "lib/model.h"
#include "lib/mtx.h"
#include "lib/snd.h"
#include "bss.h"
#include "data.h"
#include "files.h"
#include "types.h"

/* The mark tool's holster line goes under the reload's PD-VRR tag */
#ifdef ANDROID
#include <android/log.h>
#define VRH_DIAG(...) __android_log_print(ANDROID_LOG_INFO, "PD-VRR", __VA_ARGS__)
#else
/* Takes the arguments, so the log's locals are used when it compiles to nothing */
static inline void vrhDiagNop(const char *fmt, ...)
{
	(void) fmt;
}

#define VRH_DIAG(...) vrhDiagNop(__VA_ARGS__)
#endif

extern bool VrManualReloading;
bool VrHolsterSpotShowModel[VRH_NUM_SPOTS] = { true, true, true, true, true };
extern int VrLeftHandedMode;
extern int VrLeftHandedPref;
extern int VrCtrlPoseMode;
extern bool vr_R_knife_sec_anim_run; /* bondgun.c: the knife's VR throw wind-up (in HANDSTATE_IDLE) */

/* Zones in the body frame (vrBodyPoint: cm, x right, y up, z back, from the head; x mirrored by
 * the left-handed setting): capsules, a segment from (_X _Y _Z) to (_X2 _Y2 _Z2) and a radius, and
 * the shoulder a point. The hip started as the smallest sphere around the three boundary marks the
 * user took in the headset at checkpoint A (left hand at (-16.8 -49.6 2.8), (-30.2 -60.7 22.5),
 * (-36.2 -61.0 22.2)), plus about 1 cm; at checkpoint C run 1 (2026-10-17) the user marked the
 * hip further forward and lower, at (-29.1 -67.8 -5.8), so the hip runs from that sphere's centre
 * to the mark. The right hip is its mirror. The chest ran from its first guess (0 -25 -10) down to
 * the average of the three chest marks of run 1, (-0.7 -36.5 -4.2), (-2.1 -42.9 -7.1) and
 * (-0.3 -42.7 -9.6), with x set to 0 for the left-handed mirror; at run 2 it reached too far
 * forward: the user marked (-4.2 -41.2 -17.4), inside but should not be, and (-1.1 -36.9 -14.5)
 * as where it should end (11.1 and 6.7 cm from that segment), so the segment moved 5 cm back (those
 * marks now 15.8 and 11.6 cm away; the run 1 marks 1.5 to 7.9 cm, inside). The shoulder is the
 * mirror of the reload's proven left-shoulder clip source (VRR_SHOULDER_*). Between the segments
 * the chest is 33.6 cm from either hip (radii 28): no overlap; it overlaps the shoulder (23.1 cm,
 * radii 32), where the nearest zone wins. On 2026-10-22 the user kept missing the hip on the body's
 * side and marked (-16.7 -49.6 -2.2) as inside (17.0 cm from the segment): the hip moved 5 cm in
 * toward the body, the direction stated (the mark now 14.3 cm away, inside), and the chest was
 * narrowed side to side (VRH_CHEST_XSCALE) to make up for it; the hip and the chest segments are
 * now 29.8 cm apart (radii 16 and 10.5 across). The right hip moved with it, as its mirror. Since
 * Task J4 the off-hand shoulder (VRH_LSHOULDER_*) is a zone too: the shoulder's mirror, the same
 * point as the reload's clip source when the gun is in the setting's gun hand (vrHolsterBuildInput
 * blanks it while the gun can take ammo there). The names below are those of the right-handed
 * setting; which slot each zone holds is the layout's (VrHolsterLayout, core rule 49). */
#define VRH_HIP_X      -21.5f
#define VRH_HIP_Y      -55.5f
#define VRH_HIP_Z       12.5f
#define VRH_HIP_X2     -24.1f
#define VRH_HIP_Y2     -67.8f
#define VRH_HIP_Z2      -5.8f
#define VRH_HIP_RAD     16.0f
#define VRH_SHOULDER_X  14.0f
#define VRH_SHOULDER_Y -12.0f
#define VRH_SHOULDER_Z   8.0f
#define VRH_SHOULDER_X2 VRH_SHOULDER_X
#define VRH_SHOULDER_Y2 (VRH_SHOULDER_Y + 20.0f) /* expanded 20cm up */
#define VRH_SHOULDER_Z2 (VRH_SHOULDER_Z + 20.0f) /* expanded 20cm back */
#define VRH_SHOULDER_RAD 12.0f /* reduced shoulder radius */
#define VRH_CHEST_X      0.0f /* the chest pouch */
#define VRH_CHEST_Y    -10.0f /* expanded 15cm up */
#define VRH_CHEST_Z      5.0f /* shifted 5cm back into chest */
#define VRH_CHEST_X2     0.0f
#define VRH_CHEST_Y2   -55.7f /* expanded 15cm down */
#define VRH_CHEST_Z2     8.0f
#define VRH_CHEST_RAD   12.0f
#define VRH_CHEST_XSCALE (12.0f / 20.5f) /* expanded 10cm on each side: 20.5 cm across */
#define VRH_CHEST_ZSCALE (12.0f / 14.8f) /* expanded 10cm forward: 4.8cm -> 14.8cm */
#define VRH_RHIP_X      21.5f /* the right hip (throwables): the hip's mirror, so with the x mirror */
#define VRH_RHIP_Y     -55.5f /* of vrBodyPoint it is the hip on the gun-hand side of the setting */
#define VRH_RHIP_Z      12.5f
#define VRH_RHIP_X2     24.1f
#define VRH_RHIP_Y2    -67.8f
#define VRH_RHIP_Z2     -5.8f
#define VRH_RHIP_RAD    16.0f
#define VRH_LSHOULDER_X  (-VRH_SHOULDER_X) /* the off-hand shoulder: the shoulder's mirror */
#define VRH_LSHOULDER_Y  VRH_SHOULDER_Y
#define VRH_LSHOULDER_Z  VRH_SHOULDER_Z
#define VRH_LSHOULDER_X2 (-VRH_SHOULDER_X2)
#define VRH_LSHOULDER_Y2 VRH_SHOULDER_Y2
#define VRH_LSHOULDER_Z2 VRH_SHOULDER_Z2
#define VRH_LSHOULDER_RAD VRH_SHOULDER_RAD

/* The holster layout (pd-vr.ini HolsterLayout, the Holster Layout page): the slot of each zone in
 * zone order (hip, shoulder, chest, right hip, left shoulder), relative to the gun hand of the
 * setting as the zones are. The core's default (rule 51): gun 1 on the gun-hand shoulder, gun 2 on
 * the other shoulder, gun 3 on the off-hand hip. */
s32 VrHolsterLayout[VRH_NUM_ZONES - 1] = { VRH_GUN2, VRH_POUCH, VRH_GUN3, VRH_GUN1, VRH_THROW };

/* Haptic pulses per physical hand: amplitude 0..1 (scaled by the rumble strength setting),
 * duration in seconds. Swap and empty are two pulses, VRH_PULSE_GAP60 apart. */
#define VRH_BUZZ_DRAW_AMP     0.6f
#define VRH_BUZZ_DRAW_SECS    0.05f
#define VRH_BUZZ_HOLSTER_AMP  0.4f
#define VRH_BUZZ_HOLSTER_SECS 0.04f
#define VRH_BUZZ_SWAP_AMP     0.6f
#define VRH_BUZZ_SWAP_SECS    0.04f
#define VRH_BUZZ_EMPTY_AMP    0.3f
#define VRH_BUZZ_EMPTY_SECS   0.03f
#define VRH_BUZZ_ZONE_AMP     0.25f /* as the reload's zone buzz */
#define VRH_BUZZ_ZONE_SECS    0.03f
#define VRH_PULSE_GAP60       5     /* in 60ths: one tick would merge the two pulses */

static struct vrhstate sState;
static s32 sInitPending = 1;   /* fill the holsters at the next entry point (vrHolsterEnsureFilled) */
static s32 sForceApply;        /* the next tick equips the core's weapon even if unchanged */
static s32 sWasOn;             /* holsters (VrManualReloading) seen on since the tick last saw them off */
static s32 sPausePending;      /* the game paused since the last tick */
static bool s_TuneOffsetsInit = false;

static s32 vrHolsterFullMenuOpen(void);
static s32 sPref;              /* VrLeftHandedPref at the last tick */
static s32 sLastWeapon;        /* the core's output last equipped */
static s32 sLastDual;
static s32 sModeSeen;          /* VrLeftHandedMode as the adapter last set or saw it */
static s32 sYFlipPending;      /* a Y press on the left gun of a pair, for the next tick */
static s32 sYFlipFrame;        /* g_Vars.lvframenum of that press */

/* A Y press older than this many frames is dropped: the gun ticks stopped (a cutscene, the eyespy) */
#define VRH_YFLIP_MAX_AGE 3

/* The lower face buttons (A, X: vrHolsterFaceButtons), per physical hand: the down time in 60ths,
 * 0 up, -1 acted or cancelled (waits for the release). The hand that opened the weapon menu, -1
 * when none is open, and its zone (after rules 18 and 52), or outside the five zones the zone of
 * the slot whose item that hand holds. */
static s32 sFaceDown[2];
static s32 sFaceFrame = -10;   /* g_Vars.lvframenum of the last call */
static s32 sMenuHand = -1;
static s32 sMenuZone;

/* Per physical hand: the zone blanked for the core this tick (VRH_ZONE_NONE: none): the shoulder
 * because the gun can take ammo there (vrReloadFreeHandAtAmmo), or the gun side's own holster while
 * its gun is mid-reload (Task H3d); and the zone the face buttons read (vrHolsterButtonZone): the
 * core's, or the zone the core did not see. The blank is for the core's grip press only: an A or X
 * tap there still steps the slot or opens its menu (Task F11g review) */
static s32 sZoneBlank[2];
static s32 sButtonZone[2];

/* The grab (vrHolsterGrabEdge): each physical hand's grip last call, and the hand whose press
 * asked for the grab, -1 none */
static s32 sGrabPrev[2] = { 1, 1 };
static s32 sUseGripPrev[2] = { 1, 1 };
static s32 sGrabHand = -1;
static s32 sGrabTryFrame = -1;
int VrActivateButton = VR_ACTIVATE_B_BUTTON;
f32 VrHolsterChestZ = 0.0f;
f32 VrHolsterShouldersZ = 0.0f;
f32 VrHolsterHipsY = 0.0f;
static s32 sCrateHintShown;    /* the grab hint was shown this level (vrHolsterCrateHint) */
static s32 sBikeHintShown;     /* the hoverbike hint was shown this level (vrHolsterBikeHint) */
static s32 sHudId = -1;         /* the holster's last HUD message (vrHolsterHud), -1 none */

/* The grab hint looks for a grabbable object every this many frames */
#define VRH_CRATE_HINT_FRAMES 4

static s32 sPulse2[2];         /* per physical hand: a second pulse is due */
static s32 sPulse2Frame[2];    /* g_Vars.lvframe60 it is due at */
static f32 sPulse2Amp[2];
static f32 sPulse2Secs[2];

/* The swing hold-back (vrHolsterSwingSettling): lvframe60 of the last switch request or raise, and
 * the window after it in 60ths */
#define VRH_SWING_SETTLE60 30
static s32 sSettleFrom60 = -100000;

/* The PD-VRR switch line (vrHolsterNoteFrame): the weapon last asked of the engine, -1 when its
 * line is out, and the frame (lvframenum) and 60ths (lvframe60) it was asked at. The commit, the
 * load's end and the draw sound in frames after that (-1: not yet, or no draw sound), and the
 * synchronous load's time (-1: none). Then the follow-up lines: what each hand draws, and the
 * triangle counts the frame after. */
static s32 sDiagWeapon = -1;
static s32 sDiagFrame;
static s32 sDiag60;
static s32 sDiagCommit;
static s32 sDiagLoaded;
static s32 sDiagSound;
static s32 sDiagLoadUs;
static s32 sDiagModelsAt = -1; /* lvframenum of the follow-up line of what each hand draws, -1: none */
static s32 sDiagModelsWeapon;
static const char *sDiagModelsLabel = "holster switch"; /* what the models line follows */
static s32 sDiagTrisAt = -1;   /* lvframenum of the triangle count line (the frame after the dump) */

/* The PD-VRR lines after a drawn switch: its weapon (-1 when none is watched), the frame it was
 * drawn and whether a held-back swing was logged */
static s32 sShotWeapon = -1;
static s32 sShotFrom;
static s32 sShotFrom60;
static s32 sShotHeldLogged;

bool vrHolsterFastSwitch(void)
{
	return vrHolsterActive();
}

bool vrHolsterActive(void)
{
	/* Only the VR player draws from holsters */
	return VrManualReloading && g_Vars.currentplayernum == 0 && g_Vars.currentplayer != NULL;
}

bool vrHolsterIsGun(s32 weaponnum)
{
	return weaponnum > WEAPON_UNARMED && weaponnum <= WEAPON_PSYCHOSISGUN
		&& weaponnum != WEAPON_COMBATBOOST
		&& !weaponHasFlag(weaponnum, WEAPONFLAG_THROWABLE);
}

/* The inventory holds the gun: as a single, or only as a pair (a stage can start with a pair) */
static s32 vrHolsterOwns(s32 weaponnum)
{
	return weaponnum != WEAPON_NONE
		&& (invHasSingleWeaponIncAllGuns(weaponnum) || invHasDoubleWeaponIncAllGuns(weaponnum, weaponnum));
}

/* G5 Building gives the player a remote mine with no rounds, renamed "Detonator" (setupdepo.c), to
 * set off the two mines the level places on the fire escape doors. On that stage only, the remote
 * mine is a gadget (the chest pouch) that a 0 count does not take away, and its trigger detonates
 * (vrHolsterDeviceTrigger); drawn, it is the detonator alone at the hand (bondgun.c). Everywhere else,
 * and with holsters off, it stays a throwable that leaves its slot at 0 rounds. */
bool vrHolsterIsG5Detonator(s32 weaponnum)
{
	return weaponnum == WEAPON_REMOTEMINE && mainGetStageNum() == STAGE_G5BUILDING && vrHolsterActive();
}

s32 vrHolsterSlotOf(s32 weaponnum)
{
	if (vrHolsterIsGun(weaponnum)) {
		return weaponHasFlag(weaponnum, WEAPONFLAG_DUALWIELD) ? VRH_GUN1 : VRH_GUN3;
	}

	if (vrHolsterIsG5Detonator(weaponnum)) {
		return VRH_POUCH;
	}

	switch (weaponnum) {
	case WEAPON_DATAUPLINK:
	case WEAPON_DOORDECODER:
	case WEAPON_EXPLOSIVES:
	case WEAPON_SKEDARBOMB:
	case WEAPON_SUITCASE:
	case WEAPON_AUTOSURGEON:
	case WEAPON_DISGUISE40:
	case WEAPON_DISGUISE41:
	case WEAPON_COMBATBOOST:
	case WEAPON_HORIZONSCANNER:
	case WEAPON_ECMMINE: /* thrown, but a mission gadget: the chest (user, checkpoint C run 2) */
	case WEAPON_COMMSRIDER: /* the same, held at the hand as the door decoder (g_VrHeldFits) */
	case WEAPON_NIGHTVISION: /* the devices (vrHolsterIsDevice): held, the trigger toggles them */
	case WEAPON_XRAYSCANNER:
	case WEAPON_IRSCANNER:
	case WEAPON_RTRACKER:
	case WEAPON_PRESIDENTSCANNER:
	case WEAPON_CLOAKINGDEVICE:
	case WEAPON_EYESPY:
	case WEAPON_TRACERBUG:
	case WEAPON_TARGETAMPLIFIER:
	case WEAPON_SUICIDEPILL:
	case WEAPON_MPSHIELD:
#if VERSION >= VERSION_NTSC_1_0
	case WEAPON_SHIELDTECHITEM:
#endif
		return VRH_POUCH;
	}

	if (weaponnum > WEAPON_UNARMED && weaponnum <= WEAPON_SUICIDEPILL
			&& weaponHasFlag(weaponnum, WEAPONFLAG_THROWABLE)) {
		return VRH_THROW;
	}

	return -1;
}

/* Slot i takes weaponnum: one-handed dual-wield guns for GUN1/GUN2, heavy guns for GUN3, else item's own kind */
static s32 vrHolsterFitsSlot(s32 weaponnum, s32 i)
{
	if (i == VRH_GUN1 || i == VRH_GUN2) {
		return vrHolsterIsGun(weaponnum) && weaponHasFlag(weaponnum, WEAPONFLAG_DUALWIELD);
	}
	if (i == VRH_GUN3) {
		return vrHolsterIsGun(weaponnum) && !weaponHasFlag(weaponnum, WEAPONFLAG_DUALWIELD);
	}

	s32 kind = vrHolsterSlotOf(weaponnum);

	return kind >= 0 && kind == i;
}

/* The inventory lists weaponnum (the menus' list: invGetWeaponNumByIndex, props with a weapon's
 * text override included) */
static s32 vrHolsterInvLists(s32 weaponnum)
{
	s32 n = invGetCount();
	s32 i;

	for (i = 0; i < n; i++) {
		if (invGetWeaponNumByIndex(i) == weaponnum) {
			return 1;
		}
	}

	return 0;
}

/* The inventory has weaponnum and it can be used: a gun as vrHolsterOwns; a gadget or throwable
 * listed in the inventory, except the timed, proximity and remote mines at 0 rounds (the engine
 * keeps those in the inventory, but the hand is empty after the last throw: fists detonate remote
 * mines; G5 Building's Detonator is the exception: vrHolsterIsG5Detonator). The round in the hand
 * counts (AMMOFLAG_EQUIPPEDISRESERVE: bgunGetAmmoCount adds the hands' loaded rounds to the
 * reserve, as the used-up check in bgunTickGameplay does). For the fill
 * and sync of the item slots, the A/X steps and the hold-A/X menus. */
static s32 vrHolsterCountPlacedRemoteMines(struct prop *prop);

static s32 vrHolsterUsable(s32 weaponnum)
{
	struct weapon *weapon;

	if (vrHolsterIsGun(weaponnum)) {
		return vrHolsterOwns(weaponnum);
	}

	if (weaponnum == WEAPON_NONE || !vrHolsterInvLists(weaponnum)) {
		return 0;
	}

	if ((weaponnum == WEAPON_TIMEDMINE || weaponnum == WEAPON_PROXIMITYMINE || weaponnum == WEAPON_REMOTEMINE)
			&& !vrHolsterIsG5Detonator(weaponnum)) {
		weapon = weaponFindById(weaponnum);

		if (weapon && weapon->ammos[0] && bgunGetAmmoCount(weapon->ammos[0]->type) <= 0) {
			if (weaponnum == WEAPON_REMOTEMINE && vrHolsterCountPlacedRemoteMines(g_Vars.activeprops) > 0) {
				return 1;
			}
			return 0;
		}
	}

	return 1;
}

static s32 vrHolsterPrefSide(void)
{
	return VrLeftHandedPref ? VRH_L : VRH_R;
}

/* A gun side change remaps the face buttons, and one held through it reads as up from the next
 * poll (inputVrFaceButton). That drop must not count as a release: a B or A whose down timer runs
 * is cancelled as the mine detonation does (no activate, eject or cycle on release). A hold that
 * already acted (the function toggle, the weapon menu) has a timer of -1 or less and is left. */
static void vrHolsterCancelTaps(void)
{
	struct player *player = g_Vars.currentplayer;

	if (!VrManualReloading || player == NULL || g_Vars.currentplayernum != 0) {
		return;
	}

	if (player->usedowntime > 0) {
		player->usedowntime = -2;
	}

	if (player->invdowntime > 0) {
		player->invdowntime = -2;
	}

	/* The A and X timers (vrHolsterFaceButtons): the same for a tap still counting */
	if (sFaceDown[VRH_L] > 0) {
		sFaceDown[VRH_L] = -1;
	}

	if (sFaceDown[VRH_R] > 0) {
		sFaceDown[VRH_R] = -1;
	}
}

/* Every gun side change goes through here, so the reload's grabs end with it */
static void vrHolsterSetMode(s32 left)
{
	VrLeftHandedMode = left ? 1 : 0;

	if (VrLeftHandedMode != sModeSeen) {
		sModeSeen = VrLeftHandedMode;
		vrReloadSideChanged();
		bgunFistReset(); /* the fists' swing history is per controller */
		vrHolsterCancelTaps();
	}
}

/* Logical controller index for physical hand p (0 left, 1 right) in get_button_state and the
 * haptics, which flip their index by the gun side at the call */
static s32 vrHolsterLogical(s32 p)
{
	return p ^ (VrLeftHandedMode ? 1 : 0);
}

/* Index of physical hand p in gCtrlPos and vrCtrlPoseGood: the logical controller as the last
 * controller_pose mapped it (VrCtrlPoseMode), which differs from VrLeftHandedMode for the rest of
 * a frame in which a draw flipped the gun side */
static s32 vrHolsterPoseIndex(s32 p)
{
	return p ^ (VrCtrlPoseMode ? 1 : 0);
}

/* PD-VRR name of a slot */
static const char *vrHolsterSlotName(s32 i)
{
	return i == VRH_GUN1 ? "one-handed 1" : i == VRH_GUN2 ? "one-handed 2" : i == VRH_GUN3 ? "two-handed"
		: i == VRH_POUCH ? "gadgets" : i == VRH_THROW ? "throwables" : "none";
}

/* A zone by its physical side (HUD and PD-VRR): the zones are the setting's gun hand's (vrBodyPoint
 * mirrors them), so left-handed the off-hand side is the right */
static const char *vrHolsterZoneName(s32 zone)
{
	s32 lh = VrLeftHandedPref != 0;

	switch (zone) {
	case VRH_ZONE_HIP:
		return lh ? "right hip" : "left hip";
	case VRH_ZONE_SHOULDER:
		return lh ? "left shoulder" : "right shoulder";
	case VRH_ZONE_CHEST:
		return "chest";
	case VRH_ZONE_RHIP:
		return lh ? "left hip" : "right hip";
	case VRH_ZONE_LSHOULDER:
		return lh ? "right shoulder" : "left shoulder";
	}

	return "none";
}

/* The zone of a slot in the layout (core rule 49), VRH_ZONE_NONE for none */
static s32 vrHolsterSlotZone(s32 i)
{
	s32 z;

	for (z = VRH_ZONE_NONE + 1; z < VRH_NUM_ZONES; z++) {
		if (sState.layout[z] == i) {
			return z;
		}
	}

	return VRH_ZONE_NONE;
}

/* The slot of a zone in the layout, -1 for none */
static s32 vrHolsterZoneSlot(s32 zone)
{
	return zone > VRH_ZONE_NONE && zone < VRH_NUM_ZONES ? sState.layout[zone] : -1;
}

/* The core gets the setting's layout (after every vrhInit, and when the Holster Layout page changes
 * it). A layout that is not a permutation of the slots is refused there, and the core keeps its
 * own. */
static void vrHolsterApplyLayout(const char *why)
{
	if (vrhSetLayout(&sState, VrHolsterLayout)) {
		s_TuneOffsetsInit = false;
		VRH_DIAG("holster layout: %s: hip %d shoulder %d chest %d rhip %d lshoulder %d", why,
				sState.layout[VRH_ZONE_HIP], sState.layout[VRH_ZONE_SHOULDER], sState.layout[VRH_ZONE_CHEST],
				sState.layout[VRH_ZONE_RHIP], sState.layout[VRH_ZONE_LSHOULDER]);
	}
}

/* An empty item slot gets the first usable item of its kind in inventory order (core rule 47). why
 * names the caller for PD-VRR. */
static void vrHolsterFillItems(const char *why)
{
	s32 n = invGetCount();
	s32 i, j, w;

	for (i = VRH_POUCH; i <= VRH_THROW; i++) {
		if (sState.holster[i] != WEAPON_NONE) {
			continue;
		}

		for (j = 0; j < n; j++) {
			w = invGetWeaponNumByIndex(j);

			if (vrHolsterFitsSlot(w, i) && vrHolsterUsable(w)) {
				if (vrhSetItem(&sState, i, w)) {
					VRH_DIAG("holster item: %s: %s gets weapon %d", why, vrHolsterSlotName(i), w);
				}

				break;
			}
		}
	}
}

/* The starting weapon in gun 1 (else the lowest-numbered gun), the next two guns after it by weapon
 * number (wrapping) in gun 2 and gun 3 (core rule 53's fill order), the first gadget and throwable
 * in inventory order in their slots. Hands empty, the gun side as the setting, the setting's layout
 * (rule 51: vrhInit gives the default). */
static void vrHolsterFill(void)
{
	s32 guns[VRH_NUM_GUNS] = { WEAPON_NONE, WEAPON_NONE, WEAPON_NONE };
	s32 w;

	if (vrHolsterIsGun(g_DefaultWeapons[HAND_RIGHT]) && weaponHasFlag(g_DefaultWeapons[HAND_RIGHT], WEAPONFLAG_DUALWIELD) && vrHolsterOwns(g_DefaultWeapons[HAND_RIGHT])) {
		guns[0] = g_DefaultWeapons[HAND_RIGHT];
	} else {
		for (w = WEAPON_FALCON2; w <= WEAPON_PSYCHOSISGUN; w++) {
			if (vrHolsterIsGun(w) && weaponHasFlag(w, WEAPONFLAG_DUALWIELD) && vrHolsterOwns(w)) {
				guns[0] = w;
				break;
			}
		}
	}

	if (guns[0] != WEAPON_NONE && invHasDoubleWeaponIncAllGuns(guns[0], guns[0])) {
		guns[1] = guns[0];
	} else {
		guns[1] = WEAPON_NONE;
	}

	if (vrHolsterIsGun(g_DefaultWeapons[HAND_RIGHT]) && !weaponHasFlag(g_DefaultWeapons[HAND_RIGHT], WEAPONFLAG_DUALWIELD) && vrHolsterOwns(g_DefaultWeapons[HAND_RIGHT])) {
		guns[2] = g_DefaultWeapons[HAND_RIGHT];
	} else {
		for (w = WEAPON_FALCON2; w <= WEAPON_PSYCHOSISGUN; w++) {
			if (vrHolsterIsGun(w) && !weaponHasFlag(w, WEAPONFLAG_DUALWIELD) && vrHolsterOwns(w)) {
				guns[2] = w;
				break;
			}
		}
	}

	vrhInit(&sState, guns[0], guns[1], vrHolsterPrefSide());
	sState.holster[VRH_GUN3] = guns[2];
	vrHolsterApplyLayout("fill");
	vrHolsterFillItems("fill");
	vrHolsterSetMode(VrLeftHandedPref);
	sPref = VrLeftHandedPref;
	sLastWeapon = 0;
	sLastDual = 0;
	sForceApply = 1;
	sInitPending = 0;
}

/* Every entry point (tick, menu pick, pickup, engine switch) fills first when the holsters were
 * turned on, or not filled since the last reset, so a pick or pickup applies on top of the fill */
static void vrHolsterEnsureFilled(void)
{
	if (!sWasOn) {
		sWasOn = 1;
		sInitPending = 1;
	}

	if (sInitPending) {
		vrHolsterFill();
	}
}

/* PD-VRR: arms the models line of what each hand draws, a few frames from now (vrHolsterNoteFrame),
 * after the line tagged label. The park, switch and single lines share this one pending line: one
 * still pending is replaced, and a short note says which. */
static void vrHolsterArmModels(s32 weapon, const char *label)
{
	if (sDiagModelsAt >= 0) {
		VRH_DIAG("%s: models line replaced by %s", sDiagModelsLabel, label);
	}

	sDiagModelsAt = g_Vars.lvframenum + 3;
	sDiagModelsWeapon = weapon;
	sDiagModelsLabel = label;
}

/* PD-VRR: a park or unpark (rule 9) by the core call named why, against the parked state old,
 * then the park's models line of what each hand draws, a few frames later (vrHolsterNoteFrame) */
static void vrHolsterNoteParks(const s32 *old, const char *why)
{
	if (sState.parked[VRH_L] == old[VRH_L] && sState.parked[VRH_R] == old[VRH_R]) {
		return;
	}

	VRH_DIAG("holster park: %s: parked L/R %d/%d -> %d/%d, gun side %c", why, old[VRH_L], old[VRH_R],
			sState.parked[VRH_L], sState.parked[VRH_R], "LR"[sState.gunside]);
	vrHolsterArmModels(g_Vars.currentplayer->gunctrl.weaponnum, "holster park");
}

static void vrHolsterEquip(s32 weapon, s32 dual);
static s32 vrHolsterIsPair(const s32 *held);

/* A gun that left the inventory (a deployed laptop gun or Dragon, a stage taking the weapons), a
 * used-up throwable or a worn disguise, or a mine at 0 rounds (vrHolsterUsable) leaves its slot,
 * and a hand holding it is empty (core rules 28 and 43). Then the empty item slots refill from the
 * inventory, which also takes item pickups and gifts. A lost item can move the gun side (rule 43:
 * a gun parked behind it whose grip is held comes back as the gun side), so the gun side and the
 * weapon follow here, for the callers that do not run the core after this. */
static void vrHolsterSyncInventory(void)
{
	s32 i, w, weapon, dual;
	s32 lost = 0;
	s32 old[2];

	for (i = 0; i < VRH_NUM_SLOTS; i++) {
		w = sState.holster[i];

		if (w == WEAPON_NONE || vrHolsterUsable(w)) {
			continue;
		}

		old[VRH_L] = sState.parked[VRH_L];
		old[VRH_R] = sState.parked[VRH_R];

		if (i >= VRH_NUM_GUNS) {
			VRH_DIAG("holster item: lost: %s weapon %d, held %d/%d", vrHolsterSlotName(i), w,
					sState.held[VRH_L], sState.held[VRH_R]);
		}

		vrhOnLost(&sState, w);
		vrHolsterNoteParks(old, i >= VRH_NUM_GUNS ? "lost item" : "lost");
		lost = 1;
	}

	if (sState.held[VRH_L] == VRH_THROW && sState.held[VRH_R] == VRH_THROW
			&& sState.holster[VRH_THROW] == WEAPON_COMBATKNIFE) {
		if (bgunGetAmmoCount(AMMOTYPE_KNIFE) < 2) {
			struct player *player = g_Vars.currentplayer;
			s32 emptyHand = -1;
			if (player->hands[HAND_RIGHT].loadedammo[0] == 0) {
				emptyHand = sState.gunside;
			} else if (player->hands[HAND_LEFT].loadedammo[0] == 0) {
				emptyHand = 1 - sState.gunside;
			} else {
				emptyHand = 1 - sState.gunside;
			}
			sState.held[emptyHand] = -1;
			lost = 1;
		}
	}

	// Keep One-Handed 2 in sync with One-Handed 1 pair availability
	if (sState.holster[VRH_GUN1] != WEAPON_NONE && invHasDoubleWeaponIncAllGuns(sState.holster[VRH_GUN1], sState.holster[VRH_GUN1])) {
		sState.holster[VRH_GUN2] = sState.holster[VRH_GUN1];
	} else {
		if (sState.held[VRH_L] != VRH_GUN2 && sState.held[VRH_R] != VRH_GUN2) {
			sState.holster[VRH_GUN2] = WEAPON_NONE;
		}
	}

	vrHolsterFillItems("sync");

	if (lost) {
		vrHolsterSetMode(sState.gunside == VRH_L);
		vrhWeapon(&sState, &weapon, &dual);

		if (weapon != sLastWeapon || dual != sLastDual) {
			vrHolsterEquip(weapon, dual);
		}
	}
}

/* A switch to weapon starts its PD-VRR line. One still out (the engine had not drawn it yet: a hand
 * was busy, or a re-grip came first) gets its own line first. */
static void vrHolsterDiagStart(s32 weapon)
{
	if (sDiagWeapon >= 0) {
		VRH_DIAG("holster switch: weapon %d replaced by %d before it was drawn: commit +%d load +%d"
				" after %d frames", sDiagWeapon, weapon, sDiagCommit, sDiagLoaded,
				g_Vars.lvframenum - sDiagFrame);
	}

	sDiagWeapon = weapon;
	sShotWeapon = -1;
	sDiagFrame = g_Vars.lvframenum;
	sDiag60 = g_Vars.lvframe60;
	sDiagCommit = -1;
	sDiagLoaded = -1;
	sDiagLoadUs = -1;
	sDiagSound = -1;
}

/* Equips the core's weapon unless the engine already has it current or pending. Fists are the
 * engine's unarmed, which always fills both hands (bgunTickSwitch2), so the left hand asks for
 * fists too: WEAPON_NONE there would free the left fist when unarmed is already current. A gadget
 * or throwable is never dual: HAND_LEFT gets WEAPON_NONE (a gun parked behind it is not in the
 * engine). With holsters the remote mine is a single too, with no detonator in HAND_LEFT
 * (bgunTickSwitch2): a B tap detonates (vrHolsterBTapDetonates), which does not need it. */
static void vrHolsterEquip(s32 weapon, s32 dual)
{
	struct gunctrl *ctrl = &g_Vars.currentplayer->gunctrl;
	s32 target = weapon != WEAPON_NONE ? weapon : WEAPON_UNARMED;
	s32 cur = ctrl->switchtoweaponnum >= 0 ? ctrl->switchtoweaponnum : ctrl->weaponnum;

	if (!vrHolsterIsGun(target) && target != WEAPON_COMBATKNIFE) {
		dual = 0;
	}

	if (cur != target) {
		sSettleFrom60 = g_Vars.lvframe60;
		vrHolsterDiagStart(target);
		bgunEquipWeapon2(HAND_RIGHT, target);
	}

	/* PD-VRR: dual wield off with the same gun kept changes only the engine's left hand, so the
	 * switch line does not cover it: log it, then the models line once the left hand is out of
	 * use. Two cases: a pair down to a single (rule 7: a copy let go; or a copy holstered), left
	 * hand use1; or a pair draw cancelled before the left hand came up, left hand use0. */
	if (cur == target && (vrHolsterIsGun(target) || target == WEAPON_COMBATKNIFE) && ctrl->dualwielding && !dual) {
		VRH_DIAG("holster single: weapon %d dual wield off (pair let go, or pair draw cancelled),"
				" gun side %c, left hand use%d st%d/%d",
				target, "LR"[sState.gunside], g_Vars.currentplayer->hands[HAND_LEFT].inuse,
				g_Vars.currentplayer->hands[HAND_LEFT].state,
				g_Vars.currentplayer->hands[HAND_LEFT].stateminor);
		vrHolsterArmModels(target, "holster single");
	}

	if (target == WEAPON_UNARMED) {
		bgunEquipWeapon2(HAND_LEFT, WEAPON_UNARMED);
	} else {
		bgunEquipWeapon2(HAND_LEFT, dual ? target : WEAPON_NONE);
	}

	sLastWeapon = weapon;
	sLastDual = dual;
}

/* A pulse on physical hand p now; twice: a second one is queued for vrHolsterPlayFx, which a new
 * event replaces */
static void vrHolsterPulse(s32 p, f32 amp, f32 secs, s32 twice)
{
	vrReloadBuzz(vrHolsterLogical(p), amp, secs);
	sPulse2[p] = twice;
	sPulse2Frame[p] = g_Vars.lvframe60 + VRH_PULSE_GAP60;
	sPulse2Amp[p] = amp;
	sPulse2Secs[p] = secs;
}

/* One pulse per physical hand per tick: the strongest of its fx bits. A two-pulse event queues its
 * second pulse; any new event replaces a queued one. */
static void vrHolsterPlayFx(s32 fx)
{
	s32 p;

	for (p = 0; p < 2; p++) {
		f32 amp = 0.0f, secs = 0.0f;
		s32 twice = 0;

		/* No zone buzz for the free hand while the gun side's gun is mid-reload (vrReloadBusy: the
		 * clip out with rounds to fetch, or the free hand at work): on its way to the clip it passes
		 * the holster zones, which rule 30 muted while the core's reloading input covered the clip
		 * out (before Task H3d; H3 review) */
		if (p != sState.gunside && vrReloadBusy()) {
			fx &= ~(VRH_FX_ZONE << VRH_FX_SHIFT(p));
		}

		if (VRH_FX_HAS(fx, p, VRH_FX_SWAP)) {
			amp = VRH_BUZZ_SWAP_AMP;
			secs = VRH_BUZZ_SWAP_SECS;
			twice = 1;
		} else if (VRH_FX_HAS(fx, p, VRH_FX_DRAW)) {
			amp = VRH_BUZZ_DRAW_AMP;
			secs = VRH_BUZZ_DRAW_SECS;
		} else if (VRH_FX_HAS(fx, p, VRH_FX_HOLSTER)) {
			amp = VRH_BUZZ_HOLSTER_AMP;
			secs = VRH_BUZZ_HOLSTER_SECS;
		} else if (VRH_FX_HAS(fx, p, VRH_FX_EMPTY)) {
			amp = VRH_BUZZ_EMPTY_AMP;
			secs = VRH_BUZZ_EMPTY_SECS;
			twice = 1;
		} else if (VRH_FX_HAS(fx, p, VRH_FX_ZONE)) {
			amp = VRH_BUZZ_ZONE_AMP;
			secs = VRH_BUZZ_ZONE_SECS;
		}

		if (amp > 0.0f) {
			vrHolsterPulse(p, amp, secs, twice);
		} else if (sPulse2[p] && g_Vars.lvframe60 >= sPulse2Frame[p]) {
			vrReloadBuzz(vrHolsterLogical(p), sPulse2Amp[p], sPulse2Secs[p]);
			sPulse2[p] = 0;
		}
	}
}


/* Distance from pos to the segment a..b (a point when a == b) */
static f32 vrHolsterSegmentDist(const f32 *pos, const f32 *a, const f32 *b)
{
	f32 ab[3], ap[3], d[3];
	f32 len2 = 0.0f, t = 0.0f;
	s32 j;

	for (j = 0; j < 3; j++) {
		ab[j] = b[j] - a[j];
		ap[j] = pos[j] - a[j];
		len2 += ab[j] * ab[j];
		t += ap[j] * ab[j];
	}

	t = len2 > 0.0f ? t / len2 : 0.0f;
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;

	for (j = 0; j < 3; j++) {
		d[j] = ap[j] - ab[j] * t;
	}

	return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

static const f32 sHolsterStarts[VRH_NUM_ZONES - 1][3] = {
	{ VRH_HIP_X, VRH_HIP_Y, VRH_HIP_Z },
	{ VRH_SHOULDER_X, VRH_SHOULDER_Y, VRH_SHOULDER_Z },
	{ VRH_CHEST_X, VRH_CHEST_Y, VRH_CHEST_Z },
	{ VRH_RHIP_X, VRH_RHIP_Y, VRH_RHIP_Z },
	{ VRH_LSHOULDER_X, VRH_LSHOULDER_Y, VRH_LSHOULDER_Z },
};

/* Visual anchors for holster rendering in vrHolsterRender: keeps weapon positions intact
 * even when detection zone segments are adjusted. */
static const f32 sHolsterVisualStarts[VRH_NUM_ZONES - 1][3] = {
	{ VRH_HIP_X, VRH_HIP_Y, VRH_HIP_Z },
	{ VRH_SHOULDER_X, VRH_SHOULDER_Y, VRH_SHOULDER_Z },
	{ 0.0f, -25.0f, -5.0f },
	{ VRH_RHIP_X, VRH_RHIP_Y, VRH_RHIP_Z },
	{ VRH_LSHOULDER_X, VRH_LSHOULDER_Y, VRH_LSHOULDER_Z },
};

/* The zone of a controller origin (gCtrlPos frame): the nearest zone (distance to its segment, or
 * a shoulder's point) within its own radius. dist, if not NULL, gets the distance to the hip,
 * shoulder, chest, right hip and left shoulder (zone order). */
static s32 vrHolsterZone(const f32 *pos, f32 *dist)
{
	static const f32 ends[VRH_NUM_ZONES - 1][3] = {
		{ VRH_HIP_X2, VRH_HIP_Y2, VRH_HIP_Z2 },
		{ VRH_SHOULDER_X2, VRH_SHOULDER_Y2, VRH_SHOULDER_Z2 },
		{ VRH_CHEST_X2, VRH_CHEST_Y2, VRH_CHEST_Z2 },
		{ VRH_RHIP_X2, VRH_RHIP_Y2, VRH_RHIP_Z2 },
		{ VRH_LSHOULDER_X2, VRH_LSHOULDER_Y2, VRH_LSHOULDER_Z2 },
	};
	static const s32 zones[VRH_NUM_ZONES - 1] = {
		VRH_ZONE_HIP, VRH_ZONE_SHOULDER, VRH_ZONE_CHEST, VRH_ZONE_RHIP, VRH_ZONE_LSHOULDER,
	};
	static const f32 radii[VRH_NUM_ZONES - 1] = {
		VRH_HIP_RAD, VRH_SHOULDER_RAD, VRH_CHEST_RAD, VRH_RHIP_RAD, VRH_LSHOULDER_RAD,
	};
	f32 best = 0.0f;
	s32 zone = VRH_ZONE_NONE;
	s32 i;

	for (i = 0; i < VRH_NUM_ZONES - 1; i++) {
		f32 a[3], b[3], len;

		/* vrBodyPoint is linear (a mirror and a rotation), so the segment's ends map to the
		 * segment's ends */
		if (zones[i] == VRH_ZONE_CHEST) {
			/* In the body frame with x and forward z scaled: the chest's segment is at x 0, so the mirror
			 * does not move it */
			f32 body[3];
			f32 cstart[3] = { sHolsterStarts[i][0], sHolsterStarts[i][1], sHolsterStarts[i][2] - VrHolsterChestZ };
			f32 cend[3]   = { ends[i][0], ends[i][1], ends[i][2] - VrHolsterChestZ };

			vrBodyLocal(pos, body);
			body[0] *= VRH_CHEST_XSCALE;
			if (body[2] < cstart[2]) {
				body[2] = cstart[2] + (body[2] - cstart[2]) * VRH_CHEST_ZSCALE;
			}
			len = vrHolsterSegmentDist(body, cstart, cend);
		} else {
			f32 sa[3] = { sHolsterStarts[i][0], sHolsterStarts[i][1], sHolsterStarts[i][2] };
			f32 sb[3] = { ends[i][0], ends[i][1], ends[i][2] };

			if (zones[i] == VRH_ZONE_SHOULDER || zones[i] == VRH_ZONE_LSHOULDER) {
				sa[2] -= VrHolsterShouldersZ;
				sb[2] -= VrHolsterShouldersZ;
			} else if (zones[i] == VRH_ZONE_HIP || zones[i] == VRH_ZONE_RHIP) {
				sa[1] += VrHolsterHipsY;
				sb[1] += VrHolsterHipsY;
			}

			vrBodyPoint(sa, a);
			vrBodyPoint(sb, b);
			len = vrHolsterSegmentDist(pos, a, b);
		}

		if (dist != NULL) {
			dist[i] = len;
		}

		if (len <= radii[i] && (zone == VRH_ZONE_NONE || len <= best)) {
			best = len;
			zone = zones[i];
		}
	}

	return zone;
}

/* The engine's HAND_RIGHT holds a gadget or throwable that is mid-attack: a throw's wind-up or
 * release (HANDSTATE_ATTACK, the empty one too), the redraw after a throw or a cancelled grenade
 * (HANDSTATE_RELOAD), or the knife's VR throw wind-up, which runs in HANDSTATE_IDLE. A weapon switch
 * starts only from the idle state (bgunTickIncIdle), so the engine keeps the item until the attack
 * ends; the knife's wind-up is the exception: a switch takes the knife away at once and drops the
 * wind-up (bgunTickSwitch2 clears its flags). */
static s32 vrHolsterItemBusy(void)
{
	struct hand *hand = &g_Vars.currentplayer->hands[HAND_RIGHT];
	s32 w = hand->gset.weaponnum;

	if (vrHolsterSlotOf(w) < VRH_NUM_GUNS) {
		return 0;
	}

	if (w == WEAPON_COMBATKNIFE && vrHolsterIsPair(sState.held)) {
		return 0;
	}

	return hand->state == HANDSTATE_ATTACK || hand->state == HANDSTATE_ATTACKEMPTY
		|| hand->state == HANDSTATE_RELOAD || (w == WEAPON_COMBATKNIFE && vr_R_knife_sec_anim_run);
}

/* The core's reloading input means "the gun side's weapon is busy": the free hand in the middle of
 * a manual reload of its gun (vrReloadHoldsSwitch: a clip or round in it, a rack or a slap under
 * way), or its item mid-throw (vrHolsterItemBusy). While the item is mid-throw the gun side must not
 * move: the throw reads the gun side's trigger and motion samples. So the free hand neither draws
 * nor buzzes (rules 29, 30), its gun stays parked behind the item (rule 33, a no-op then), no parked
 * gun comes back (rules 9, 41) and a step or pick does not change the item in the hand (rules 34,
 * 35). A gun mid-reload with nothing in the free hand (its clip out, the Rocket Launcher's hatch
 * open) is not busy: a draw, a step or a pick switches it away and its state is saved with it (Task
 * H3d, the user: "rocket launcher ... cannot be swapped away in the middle of a reload anymore"). */
static s32 vrHolsterGunSideBusy(void)
{
	return vrReloadHoldsSwitch() || vrHolsterItemBusy();
}

/* The tick's reloading input: vrHolsterGunSideBusy */
static s32 vrHolsterTickReloading(void)
{
	return vrHolsterGunSideBusy();
}

static void vrHolsterBuildInput(struct vrhinput *in, s32 forcepause)
{
	struct player *player = g_Vars.currentplayer;
	s32 p, i;

	for (p = 0; p < 2; p++) {
		in->grip[p] = get_button_state(vrHolsterLogical(p), "grip") ? 1 : 0;
		in->tracked[p] = vrCtrlPoseGood(vrHolsterPoseIndex(p)) ? 1 : 0;
		in->zone[p] = vrHolsterZone(gCtrlPos[vrHolsterPoseIndex(p)], NULL);

		/* The free hand (the off controller's pose, logical 0) inside the rack area of a gun waiting
		 * for a grip's rack: the rack wins, so no zone sees the press (vrReloadBusy does not close the
		 * shoulder for that wait, and the RC-P120's knob can sit in it) */
		if (vrHolsterPoseIndex(p) == 0 && in->zone[p] != VRH_ZONE_NONE && vrReloadFreeHandInRack()) {
			in->zone[p] = VRH_ZONE_NONE;
		}

		/* The free hand at the reload's shoulder while the gun can take ammo there: the ammo wins,
		 * whatever holster zone the hand is also in. The reload's shoulder is the free hand's own
		 * (mirrored by the gun side), the holster zones the left-handed setting's, so it is the
		 * off-hand shoulder zone with the gun in the setting's gun hand (Task J4) and the gun-hand
		 * shoulder zone with the gun in the other hand. A gun that is not busy (the Shotgun never
		 * is: vrReloadBusy) left the press to the holster too, which moved the shoulder gun (Task
		 * F11g, the user: "if you gripping a shot gun the right shoulder needs to be the ammo").
		 * Where the chest pouch's zone reaches the clip source, a squeeze for a clip also drew the
		 * pouch item, on every clip gun since Task H3d no longer closes the holsters with the clip
		 * out (H3 review). With the tube or magazine full, or no reserve, the zone gives its gun or
		 * item as before */
		sZoneBlank[p] = VRH_ZONE_NONE;

		if (vrHolsterPoseIndex(p) == 0 && in->zone[p] != VRH_ZONE_NONE && vrReloadFreeHandAtAmmo()) {
			sZoneBlank[p] = in->tracked[p] ? in->zone[p] : VRH_ZONE_NONE;
			in->zone[p] = VRH_ZONE_NONE;
		}

		/* The free hand at the holster of the gun side's gun while that gun is mid-reload: a press
		 * there would draw the pair's other copy (rule 3), which would park at once (rule 33). Only
		 * a single gun's reload gets here: with a pair the free hand's copy is parked */
		if (p != sState.gunside && in->zone[p] != VRH_ZONE_NONE && sState.held[sState.gunside] >= 0
				&& in->zone[p] == vrHolsterSlotZone(sState.held[sState.gunside]) && vrReloadBusy()) {
			sZoneBlank[p] = in->tracked[p] ? in->zone[p] : VRH_ZONE_NONE;
			in->zone[p] = VRH_ZONE_NONE;
		}
	}

	for (i = 0; i < VRH_NUM_GUNS; i++) {
		s32 w = sState.holster[i];

		in->haspair[i] = w != WEAPON_NONE && invHasDoubleWeaponIncAllGuns(w, w);
	}

	in->hasknifepair = bgunGetAmmoCount(AMMOTYPE_KNIFE) >= 2
		|| invHasDoubleWeaponIncAllGuns(WEAPON_COMBATKNIFE, WEAPON_COMBATKNIFE);

	in->reloading = vrHolsterTickReloading() ? 1 : 0;
	in->paused = forcepause || player->pausemode != PAUSEMODE_UNPAUSED || lvIsPaused();
}

/* Two weak pulses on physical hand p: a refused Y, holster step or menu pick */
static void vrHolsterBuzzRefused(s32 p)
{
	vrHolsterPulse(p, VRH_BUZZ_EMPTY_AMP, VRH_BUZZ_EMPTY_SECS, 1);
}

/* Engine hand h is mid-shot: an attack (a dry fire included) under way. (hand->firing is no use
 * here: bgunTickInc clears the right hand's before the holster tick runs.) */
static s32 vrHolsterHandShooting(s32 h)
{
	struct hand *hand = &g_Vars.currentplayer->hands[h];

	return hand->state == HANDSTATE_ATTACK || hand->state == HANDSTATE_ATTACKEMPTY;
}

/* A Y press on the left gun of a pair (vrReloadEjectButton), at the top of the tick: that gun
 * reloads as the right one does. The flip makes its hand the gun side (rule 32) and the swap
 * makes it the engine's HAND_RIGHT with its own rounds; the eject then waits for the poses to
 * follow the new gun side (vrReloadBuildInput). Refused with two weak pulses while the gun side's
 * gun is mid-reload or waits for its rack or slap (one reload at a time: vrReloadBusy does not
 * count the wait, which holsters), during a weapon change (the engine's hands are not yet
 * the pair), mid-shot (the engine hand's attack would go on with the other gun) or with a hand
 * parked. Dropped when the tick holsters the guns (paused), the pair is gone or the press is more
 * than VRH_YFLIP_MAX_AGE frames old. */
static void vrHolsterApplyYFlip(s32 paused)
{
	struct player *player = g_Vars.currentplayer;
	s32 oldside = sState.gunside;
	const char *why = NULL;

	if (!sYFlipPending) {
		return;
	}

	sYFlipPending = 0;

	if (paused || !vrReloadOwnsGun(HAND_LEFT) || g_Vars.lvframenum - sYFlipFrame > VRH_YFLIP_MAX_AGE) {
		VRH_DIAG("holster reload Y: dropped, %s", paused ? "paused"
				: !vrReloadOwnsGun(HAND_LEFT) ? "the left gun is gone" : "too old");
		return;
	}

	if (vrReloadHoldsSwitch()) {
		why = "the gun side's gun is mid-reload";
	} else if (vrReloadWaitsForRack(HAND_RIGHT)) {
		why = "the gun side's gun waits for its rack or slap";
	} else if (player->gunctrl.switchtoweaponnum >= 0
			|| player->hands[HAND_RIGHT].state == HANDSTATE_CHANGEGUN
			|| player->hands[HAND_LEFT].state == HANDSTATE_CHANGEGUN) {
		why = "weapon change";
	} else if (vrHolsterHandShooting(HAND_RIGHT) || vrHolsterHandShooting(HAND_LEFT)) {
		why = "mid-shot";
	} else if (!vrReloadCanSwapHands()) {
		why = "the engine has one gun";
	} else if (!vrhFlipGunSide(&sState)) {
		why = "no unparked pair";
	} else if (!vrReloadSwapHands()) {
		vrhFlipGunSide(&sState); /* checked above: cannot happen */
		why = "swap failed";
	}

	if (why != NULL) {
		VRH_DIAG("holster reload Y: refused (%s): gun side %c held %d/%d parked %d/%d states %d/%d",
				why, "LR"[oldside], sState.held[VRH_L], sState.held[VRH_R], sState.parked[VRH_L],
				sState.parked[VRH_R], player->hands[HAND_RIGHT].state, player->hands[HAND_LEFT].state);
		/* The left gun's controller: logical 0 (the xor is its own inverse, so vrHolsterLogical
		 * also gives the physical hand) */
		vrHolsterBuzzRefused(vrHolsterLogical(0));
		return;
	}

	/* After the swap, which drops any eject request */
	vrHolsterSetMode(sState.gunside == VRH_L);
	vrReloadRequestEject(HAND_RIGHT);
	VRH_DIAG("holster reload Y: gun side %c -> %c, hands swapped, eject requested", "LR"[oldside],
			"LR"[sState.gunside]);
}

/* Copies each physical hand's held and parked before a core call (a tick, a step, a menu pick) */
static void vrHolsterSaveHands(s32 *oldheld, s32 *oldparked)
{
	oldheld[VRH_L] = sState.held[VRH_L];
	oldheld[VRH_R] = sState.held[VRH_R];
	oldparked[VRH_L] = sState.parked[VRH_L];
	oldparked[VRH_R] = sState.parked[VRH_R];
}

/* Both hands hold copies of the same gun: a pair. Both hands holding is not enough since Stage C:
 * it can be an item and a gun parked behind it (core rule 39). */
static s32 vrHolsterIsPair(const s32 *held)
{
	return held[VRH_L] >= 0 && (held[VRH_L] == held[VRH_R]
		|| (held[VRH_L] == VRH_GUN1 && held[VRH_R] == VRH_GUN2)
		|| (held[VRH_L] == VRH_GUN2 && held[VRH_R] == VRH_GUN1));
}

/* An item slot: gadgets or throwables */
static s32 vrHolsterIsItemSlot(s32 i)
{
	return i == VRH_POUCH || i == VRH_THROW;
}

/* PD-VRR: each hand that drew an item or let one go (home, or sent back by the other hand's draw
 * or a pause) since oldheld, by the core call named why */
static void vrHolsterNoteItems(const s32 *oldheld, const char *why)
{
	s32 p;

	for (p = 0; p < 2; p++) {
		s32 was = oldheld[p];
		s32 now = sState.held[p];

		if (was == now) {
			continue;
		}

		/* Let go mid-throw (only the item hand can, rule 29): the core sends the item home at
		 * once. In an attack (a throw's wind-up or release) the engine finishes it first (the
		 * throw still reads this gun side's trigger and motion, which vrHolsterGunSideBusy
		 * keeps), and the switch starts from idle; the thrown round is the engine's one
		 * decrement, and the slot keeps the item. The knife's wind-up runs in the idle state, so
		 * the switch takes the knife at once: no knife is thrown, and bgunTickSwitch2 clears the
		 * wind-up's flags. */
		if (vrHolsterIsItemSlot(was)) {
			struct hand *hand = &g_Vars.currentplayer->hands[HAND_RIGHT];

			/* Busy in the idle state is only the knife's wind-up */
			VRH_DIAG("holster item: %s: %c releases %s weapon %d, gun side %c, engine R weapon %d"
					" state %d/%d%s", why, "LR"[p], vrHolsterSlotName(was), sState.holster[was],
					"LR"[sState.gunside], hand->gset.weaponnum, hand->state, hand->stateminor,
					!vrHolsterItemBusy() ? "" : hand->state == HANDSTATE_IDLE ? ", knife wind-up dropped"
					: ", mid-throw: the switch waits for the attack's end");
		}

		if (vrHolsterIsItemSlot(now)) {
			VRH_DIAG("holster item: %s: %c draws %s weapon %d, other hand held %d parked %d",
					why, "LR"[p], vrHolsterSlotName(now), sState.holster[now], sState.held[1 - p],
					sState.parked[1 - p]);
		}
	}
}

/* The park line's reason: "behind an item" is added when either hand held an item before or
 * after (core rules 37, 39, 41 and 43) */
static const char *vrHolsterParkWhy(const s32 *oldheld, const char *why, const char *itemwhy)
{
	if (vrHolsterIsItemSlot(oldheld[VRH_L]) || vrHolsterIsItemSlot(oldheld[VRH_R])
			|| vrHolsterIsItemSlot(sState.held[VRH_L]) || vrHolsterIsItemSlot(sState.held[VRH_R])) {
		return itemwhy;
	}

	return why;
}

/* One core tick and its output: the gun side first (the reload reads it next), then the weapon on
 * a change of the core's output (or when forced), then haptics */
static void vrHolsterRun(s32 forcepause, s32 forceapply)
{
	struct vrhinput in;
	struct vrhoutput out;
	s32 prefchanged = VrLeftHandedPref != sPref;
	s32 paused = forcepause || sPausePending || prefchanged || vrHolsterFullMenuOpen();
	s32 oldside, waspair;
	s32 oldheld[2], oldparked[2];
	s32 left, i;

	/* Left-handed toggled (the menu already set the gun side to it): holster as for a pause, and
	 * the core's gun side follows the setting */
	sPref = VrLeftHandedPref;

	/* The gun side changed outside the adapter (the left-handed menu): the reload's grabs end too */
	vrHolsterSetMode(VrLeftHandedMode);

	vrHolsterApplyYFlip(paused || g_Vars.currentplayer->pausemode != PAUSEMODE_UNPAUSED || lvIsPaused());

	/* After the Y flip, which swaps the hands itself. An item and the gun parked behind it are not
	 * a pair: when the item goes home and the gun comes back as the gun side (rule 41), the engine
	 * holds only the item, so nothing swaps. */
	oldside = sState.gunside;
	waspair = vrHolsterIsPair(sState.held);

	vrHolsterBuildInput(&in, paused);
	sPausePending = 0;
	vrHolsterSaveHands(oldheld, oldparked);
	vrhTick(&sState, &in, &out);

	/* The face buttons read the zone the core would have seen without the blanks, but for the
	 * shoulders while reloading, which the core counts as no zone (core rules 18 and 52) */
	for (i = 0; i < 2; i++) {
		s32 shoulder = sZoneBlank[i] == VRH_ZONE_SHOULDER || sZoneBlank[i] == VRH_ZONE_LSHOULDER;

		sButtonZone[i] = sZoneBlank[i] == VRH_ZONE_NONE ? sState.prevzone[i]
			: in.reloading && shoulder ? VRH_ZONE_NONE : sZoneBlank[i];
	}

	vrHolsterNoteParks(oldparked, vrHolsterParkWhy(oldheld, "tick", "tick, behind an item"));
	vrHolsterNoteItems(oldheld, in.paused ? "pause" : "tick");

	/* The gun side moved while both hands held a copy (rule 7): the gun the engine keeps as
	 * HAND_RIGHT is the one in the other hand, so the two engine hands trade their rounds and reload
	 * state before the gun side follows. A copy let go then leaves from HAND_LEFT, and its shape is
	 * saved under that hand by the switch (vrReloadTick). The engine may not hold the second copy
	 * yet (its draw held back): then it has only the one gun and nothing moves. A release cannot be
	 * refused, so this swaps mid-shot too: at most one shot carries over to the other gun.
	 * Only when the new gun-side hand kept its copy: it gets VRH_FX_HOLSTER only when its copy went
	 * home (rule 31, or both grips in one tick), and then nothing swaps, whatever it draws in the
	 * same tick (rule 31 makes it the gun side before the presses, so rule 29 no longer blocks
	 * it; a redraw of the same gun is a fresh copy). Each engine hand then saves its own gun, and a
	 * gun let go mid-reload keeps its shape under HAND_RIGHT, as a single gun does, so its next
	 * single draw resumes that reload. */
	if (waspair && sState.gunside != oldside
			&& !VRH_FX_HAS(out.fx, sState.gunside, VRH_FX_HOLSTER)) {
		s32 swapped = vrReloadSwapHands();

		VRH_DIAG("holster side: core gun side %c -> %c from a pair, hands %s", "LR"[oldside],
				"LR"[sState.gunside], swapped ? "swapped" : "not swapped (engine has one gun)");
	}

	if (prefchanged) {
		sState.gunside = vrHolsterPrefSide();
		out.gunside = sState.gunside;
	}

	/* The core moves the gun side only at a draw (rules 2, 4) and when the gun-side hand lets go
	 * of one copy of a pair (rule 7): the gun the engine keeps must follow the hand still holding
	 * it */
	left = out.gunside == VRH_L;

	/* With a menu open the controllers are the setting's (vrHolsterMenuSide) */
	if (vrHolsterFullMenuOpen()) {
		left = VrLeftHandedPref;
	}

	vrHolsterSetMode(left);

	if (forceapply || out.weapon != sLastWeapon || out.dual != sLastDual) {
		vrHolsterEquip(out.weapon, out.dual);
	}

	vrHolsterPlayFx(out.fx);
}

void vrHolsterTick(void)
{
	if (g_Vars.currentplayernum != 0 || g_Vars.currentplayer == NULL) {
		return;
	}

	if (!VrManualReloading) {
		/* Turned off: the gun side goes back to the setting, and turning them on refills */
		if (sWasOn) {
			sWasOn = 0;
			sInitPending = 1;
			vrHolsterSetMode(VrLeftHandedPref);
		}

		sYFlipPending = 0;

		return;
	}

	vrHolsterEnsureFilled();
	vrHolsterSyncInventory();
	vrHolsterRun(0, sForceApply);
	sForceApply = 0;
}

void vrHolsterReset(void)
{
	s32 p;

	if (g_Vars.currentplayernum != 0) {
		return;
	}

	vrHolsterResetModels();
	vrHolsterSetMode(VrLeftHandedPref);
	vrhInit(&sState, WEAPON_NONE, WEAPON_NONE, vrHolsterPrefSide());
	vrHolsterApplyLayout("reset");
	sInitPending = 1;
	sForceApply = 0;
	sPausePending = 0;
	sYFlipPending = 0;
	sPref = VrLeftHandedPref;
	sLastWeapon = 0;
	sLastDual = 0;
	sDiagWeapon = -1;
	sDiagModelsAt = -1;
	sDiagTrisAt = -1;
	sShotWeapon = -1;
	sSettleFrom60 = -100000;

	for (p = 0; p < 2; p++) {
		sPulse2[p] = 0;
		sFaceDown[p] = 0;
		sGrabPrev[p] = 1; /* a grip held through a level start or death is not a press */
		sUseGripPrev[p] = 1;
		sZoneBlank[p] = VRH_ZONE_NONE;
		sButtonZone[p] = VRH_ZONE_NONE;
	}

	sMenuHand = -1;
	sFaceFrame = -10;
	sGrabHand = -1;
	sCrateHintShown = 0;
	sBikeHintShown = 0;
	/* hudmsgsReset restarts the ids at a level start. A new life (playerStartNewLife) clears it too,
	 * mid-level: the first holster message after a respawn may wait once behind the last one. */
	sHudId = -1;
}

/* A holster HUD message (the grab hint, a step's name, a pause-menu item pick): it replaces the
 * holster's previous one at once, queued or showing, instead of waiting for it to time out.
 * duration60: 0 for the default type's own (80 ticks); colournum: -1 for its own green */
static void vrHolsterHudFor(char *text, s32 duration60, s32 colournum)
{
	sHudId = hudmsgCreateReplacing(text, HUDMSGTYPE_DEFAULT, HUDMSGFLAG_ONLYIFALIVE | HUDMSGFLAG_ALLOWDUPES,
			sHudId, duration60, colournum);
}

static void vrHolsterHud(char *text)
{
	vrHolsterHudFor(text, 0, -1);
}

void vrHolsterHudLine(char *text, s32 duration60, s32 colournum)
{
	vrHolsterHudFor(text, duration60, colournum);
}

bool vrHolsterCrateHintDue(void)
{
	return vrHolsterActive() && !sCrateHintShown && g_Vars.lvframenum % VRH_CRATE_HINT_FRAMES == 0;
}

void vrHolsterCrateHint(void)
{
	static char text[] = "Grip with an empty hand to grab and push";

	if (!vrHolsterActive() || sCrateHintShown) {
		return;
	}

	sCrateHintShown = 1;
	vrHolsterHud(text);
	VRH_DIAG("hint: crate");
}

bool vrHolsterBikeHintDue(void)
{
	return vrHolsterActive() && !sBikeHintShown && g_Vars.lvframenum % VRH_CRATE_HINT_FRAMES == 0;
}

void vrHolsterBikeHint(void)
{
	static char text[96];
	const char *btn = (VrActivateButton == VR_ACTIVATE_B_BUTTON) ? "B"
	                : (VrActivateButton == VR_ACTIVATE_A_BUTTON) ? "A"
	                                                             : "Grip";

	if (!vrHolsterActive() || sBikeHintShown) {
		return;
	}

	sBikeHintShown = 1;
	sprintf(text, "Double-press the %s button to get on the hoverbike.", btn);
	vrHolsterHud(text);
	VRH_DIAG("hint: bike (%s)", btn);
}

void vrHolsterDiagLine(const char *text)
{
	VRH_DIAG("%s", text);
}

void vrHolsterDiagText(const char *text)
{
	VRH_DIAG("%s: render %s", sDiagModelsLabel, text);
}

void vrHolsterNoteRaised(s32 handnum)
{
	if (handnum == HAND_RIGHT && vrHolsterActive()) {
		sSettleFrom60 = g_Vars.lvframe60;
	}
}

bool vrHolsterSwingSettling(void)
{
	return vrHolsterActive() && g_Vars.lvframe60 - sSettleFrom60 < VRH_SWING_SETTLE60;
}

void vrHolsterNoteDrawSound(s32 handnum)
{
	if (handnum == HAND_RIGHT && sDiagWeapon >= 0 && g_Vars.currentplayernum == 0) {
		sDiagSound = g_Vars.lvframenum - sDiagFrame;
	}
}

void vrHolsterNoteShot(s32 handnum)
{
	if (handnum != HAND_RIGHT || sShotWeapon < 0 || g_Vars.currentplayernum != 0) {
		return;
	}

	VRH_DIAG("holster switch: weapon %d first trigger attack +%d frames (%d 60ths) after the draw, func %d",
			sShotWeapon, g_Vars.lvframenum - sShotFrom, g_Vars.lvframe60 - sShotFrom60,
			g_Vars.currentplayer->hands[HAND_RIGHT].gset.weaponfunc);
	sShotWeapon = -1;
}

void vrHolsterNoteSwing(s32 handnum, bool started)
{
	if (sShotWeapon < 0 || g_Vars.currentplayernum != 0) {
		return;
	}

	if (started) {
		VRH_DIAG("holster switch: weapon %d swing attack by hand %d +%d frames after the draw",
				sShotWeapon, handnum, g_Vars.lvframenum - sShotFrom);
	} else if (!sShotHeldLogged) {
		VRH_DIAG("holster switch: weapon %d swing held back by hand %d +%d frames after the draw",
				sShotWeapon, handnum, g_Vars.lvframenum - sShotFrom);
		sShotHeldLogged = 1;
	}
}

void vrHolsterNoteLoad(s32 micros)
{
	if (sDiagWeapon >= 0) {
		sDiagLoadUs = micros;
	}
}

void vrHolsterNoteFrame(void)
{
	struct gunctrl *ctrl;
	struct hand *hand;
	s32 frames;

	if (g_Vars.currentplayernum != 0 || g_Vars.currentplayer == NULL) {
		return;
	}

	/* The follow-up: what each hand draws once the switch has settled */
	if (sDiagModelsAt >= 0 && g_Vars.lvframenum >= sDiagModelsAt) {
		char buf[640];

		bgunDescribeHandModels(buf, sizeof(buf));
		VRH_DIAG("%s: weapon %d models: %s", sDiagModelsLabel, sDiagModelsWeapon, buf);
		sDiagModelsAt = -1;
		bgunRequestHandRenderDump();
		memset(gVrHandTris, 0, sizeof(gVrHandTris));
		sDiagTrisAt = g_Vars.lvframenum + 1;
	}

	/* The dumped frame's gun model triangles per hand, counted by gfx_sp_tri1 once that frame was
	 * drawn: total, hidden, clipped, culled, drawn */
	if (sDiagTrisAt >= 0 && g_Vars.lvframenum >= sDiagTrisAt) {
		VRH_DIAG("%s: weapon %d tris R %d hid %d clip %d cull %d drawn %d"
				" | L %d hid %d clip %d cull %d drawn %d", sDiagModelsLabel, sDiagModelsWeapon,
				gVrHandTris[0][0], gVrHandTris[0][1], gVrHandTris[0][2], gVrHandTris[0][3],
				gVrHandTris[0][4], gVrHandTris[1][0], gVrHandTris[1][1], gVrHandTris[1][2], gVrHandTris[1][3],
				gVrHandTris[1][4]);
		sDiagTrisAt = -1;
	}

	/* No attack from the switched-to weapon within 10 s: stop watching */
	if (sShotWeapon >= 0 && g_Vars.lvframe60 - sShotFrom60 > 600) {
		sShotWeapon = -1;
	}

	if (sDiagWeapon < 0) {
		return;
	}

	ctrl = &g_Vars.currentplayer->gunctrl;
	hand = &g_Vars.currentplayer->hands[HAND_RIGHT];
	frames = g_Vars.lvframenum - sDiagFrame;

	if (sDiagCommit < 0 && ctrl->switchtoweaponnum < 0 && ctrl->weaponnum == sDiagWeapon) {
		sDiagCommit = frames;
	}

	if (sDiagCommit >= 0 && sDiagLoaded < 0 && bgunIsLoaded()) {
		sDiagLoaded = frames;
	}

	/* The gun hand's model is drawn this frame (bgun0f0a5550 set visible just before bgunRender) */
	if (sDiagLoaded >= 0 && hand->visible && hand->state != HANDSTATE_CHANGEGUN) {
		char sound[16];

		if (sDiagSound >= 0) {
			snprintf(sound, sizeof(sound), "+%d", sDiagSound);
		} else {
			snprintf(sound, sizeof(sound), "none");
		}

		VRH_DIAG("holster switch: weapon %d commit +%d load +%d drawn +%d frames (%d 60ths), load %d us, sound %s",
				sDiagWeapon, sDiagCommit, sDiagLoaded, frames, g_Vars.lvframe60 - sDiag60, sDiagLoadUs, sound);
		sShotWeapon = sDiagWeapon;
		sShotFrom = g_Vars.lvframenum;
		sShotFrom60 = g_Vars.lvframe60;
		sShotHeldLogged = 0;
		vrHolsterArmModels(sDiagWeapon, "holster switch");
		sDiagWeapon = -1;
	} else if (g_Vars.lvframe60 - sDiag60 > 600) {
		VRH_DIAG("holster switch: weapon %d not drawn after 10 s: commit +%d load +%d state %d/%d mode %d",
				sDiagWeapon, sDiagCommit, sDiagLoaded, hand->state, hand->stateminor, hand->mode);
		sDiagWeapon = -1;
	}
}

void vrHolsterNotePause(void)
{
	sPausePending = 1;
}

/* A full menu (a pause, a training's end, an endscreen; not the hold menu) is open */
static s32 vrHolsterFullMenuOpen(void)
{
	return g_MenuData.count > 0;
}

void vrHolsterMenuSide(void)
{
	if (!VrManualReloading || !vrHolsterFullMenuOpen()) {
		return;
	}

	if (VrLeftHandedMode != VrLeftHandedPref) {
		VRH_DIAG("holster side: a menu is open: gun side %c -> the setting's %c", "RL"[VrLeftHandedMode],
				"RL"[VrLeftHandedPref]);
		vrHolsterSetMode(VrLeftHandedPref);
	}

	/* The hands empty as for a pause when play resumes */
	sPausePending = 1;
}

void vrHolsterOnPickup(s32 weaponnum)
{
	if (!vrHolsterActive() || !vrHolsterIsGun(weaponnum) || !vrHolsterOwns(weaponnum)) {
		return;
	}

	vrHolsterEnsureFilled();
	if (weaponHasFlag(weaponnum, WEAPONFLAG_DUALWIELD)) {
		if (sState.holster[VRH_GUN1] == WEAPON_NONE) {
			sState.holster[VRH_GUN1] = weaponnum;
		}
		if (sState.holster[VRH_GUN1] == weaponnum && invHasDoubleWeaponIncAllGuns(weaponnum, weaponnum)) {
			sState.holster[VRH_GUN2] = weaponnum;
		}
	} else {
		if (sState.holster[VRH_GUN3] == WEAPON_NONE) {
			sState.holster[VRH_GUN3] = weaponnum;
		}
	}
}

/* The HUD line "<name>: <what>" for a pause-menu item pick: the body spot of the slot it went to
 * ("chest", "right hip": vrHolsterZoneName), or why it did not (the weapon names end in a
 * newline) */
static void vrHolsterItemHud(s32 weaponnum, const char *what)
{
	char text[80];
	const char *name = bgunGetName(weaponnum);
	s32 len = 0;

	while (name[len] != '\0' && name[len] != '\n' && len < 48) {
		len++;
	}

	snprintf(text, sizeof(text), "%.*s: %s", len, name, what);
	vrHolsterHud(text);
}

bool vrHolsterOnMenuPick(s32 weaponnum)
{
	s32 weapon, dual, slot;
	s32 old[2];

	slot = vrHolsterSlotOf(weaponnum);

	if (!vrHolsterActive()) {
		return false;
	}

	/* Fists, keys and other items (device toggles never get here) keep the vanilla equip, which
	 * the core does not see: the next tick equips the core's weapon again, so the hands never stay
	 * on the vanilla pick (a key equips no weapon) until the core's output next changes */
	if (slot < 0) {
		sForceApply = 1;
		return false;
	}

	vrHolsterEnsureFilled();
	vrHolsterSyncInventory();

	/* The pause menu: the core holsters the guns and items (rule 11) before the pick, as the first
	 * tick after the pause would have */
	if (sPausePending || g_Vars.currentplayer->pausemode != PAUSEMODE_UNPAUSED || lvIsPaused()) {
		vrHolsterRun(1, 0);
	}

	/* A gadget or throwable goes to its slot and not into a hand (user decision): the next grip
	 * there takes it. The hands are empty after the pause. A mine at 0 rounds is not taken. */
	if (slot == VRH_POUCH || slot == VRH_THROW) {
		s32 from = sState.holster[slot];
		s32 ok = vrHolsterUsable(weaponnum) && vrhSetItem(&sState, slot, weaponnum);

		VRH_DIAG("holster item: menu pick: %s weapon %d -> %d: %s, held %d/%d", vrHolsterSlotName(slot),
				from, weaponnum, ok ? "done" : sState.holster[slot] == weaponnum ? "already there"
				: "refused", sState.held[VRH_L], sState.held[VRH_R]);

		if (sState.holster[slot] == weaponnum) {
			vrHolsterItemHud(weaponnum, vrHolsterZoneName(vrHolsterSlotZone(slot)));
		} else {
			vrHolsterItemHud(weaponnum, vrHolsterUsable(weaponnum) ? "not taken" : "none left");
		}

		return true;
	}

	old[VRH_L] = sState.parked[VRH_L];
	old[VRH_R] = sState.parked[VRH_R];
	if (slot == VRH_GUN1) {
		sState.holster[VRH_GUN1] = weaponnum;
		sState.holster[VRH_GUN2] = invHasDoubleWeaponIncAllGuns(weaponnum, weaponnum) ? weaponnum : WEAPON_NONE;
	} else if (slot == VRH_GUN3) {
		sState.holster[VRH_GUN3] = weaponnum;
	}
	vrHolsterNoteParks(old, "menu pick");
	vrhWeapon(&sState, &weapon, &dual);
	vrHolsterEquip(weapon, dual);

	return true;
}

/* After a holster step or a hold-menu pick by physical hand p changed the state: as vrHolsterRun,
 * the engine's hands trade their guns' state when the gun side moved while both hands held a copy,
 * then the gun side and the weapon follow. The core gives no fx: hand p gets the draw buzz when
 * draw is set or the core unparked it, and a pair's other copy that went back gets the holster
 * buzz. */
static void vrHolsterApplyHand(s32 p, s32 oldside, const s32 *oldheld, const s32 *oldparked,
		s32 draw, const char *why)
{
	s32 o = 1 - p;
	s32 weapon, dual;
	s32 fx = 0;

	if (vrHolsterIsPair(oldheld) && sState.gunside != oldside) {
		s32 swapped = vrReloadSwapHands();

		VRH_DIAG("holster side: core gun side %c -> %c from a pair (%s), hands %s", "LR"[oldside],
				"LR"[sState.gunside], why, swapped ? "swapped" : "not swapped (engine has one gun)");
	}

	vrHolsterSetMode(sState.gunside == VRH_L);
	vrHolsterNoteParks(oldparked, why);
	vrhWeapon(&sState, &weapon, &dual);
	vrHolsterEquip(weapon, dual);

	if (draw || (oldparked[p] && !sState.parked[p])) {
		fx |= VRH_FX_DRAW << VRH_FX_SHIFT(p);
	}

	if (oldheld[o] >= 0 && sState.held[o] < 0) {
		fx |= VRH_FX_HOLSTER << VRH_FX_SHIFT(o);
	}

	vrHolsterPlayFx(fx);
}

/* The next weapon of slot i's kind in inventory order (invGetWeaponNumByIndex: bgunGetCycleWeapon
 * stops at NUM_CYCLEABLE_WEAPONS, before most gadgets), after the slot's weapon (after the engine's
 * weapon when the slot is empty), wrapping: a gun for the gun holsters, skipping the guns in the
 * other two gun holsters; a usable gadget or throwable (vrHolsterUsable) for the item slots. 0 when
 * there is none. */
static s32 vrHolsterNextItem(s32 i)
{
	s32 n = invGetCount();
	if (i == VRH_GUN2) {
		i = VRH_GUN1;
	}
	s32 start = sState.holster[i] != WEAPON_NONE ? sState.holster[i] : g_Vars.currentplayer->gunctrl.weaponnum;
	s32 from = -1;
	s32 j, k, w, g, other;

	if (n <= 0) {
		return WEAPON_NONE;
	}

	for (j = 0; j < n; j++) {
		if (invGetWeaponNumByIndex(j) == start) {
			from = j;
			break;
		}
	}

	for (k = 1; k <= n; k++) {
		w = invGetWeaponNumByIndex((from + k + n) % n);

		/* A gun in another gun holster: the core refuses the step (rules 34 and 56) */
		other = 0;

		for (g = VRH_GUN1; g < VRH_NUM_GUNS && i < VRH_NUM_GUNS; g++) {
			if (g != i && !(i == VRH_GUN1 && g == VRH_GUN2) && !(i == VRH_GUN2 && g == VRH_GUN1) && w == sState.holster[g]) {
				other = 1;
			}
		}

		if (vrHolsterFitsSlot(w, i) && vrHolsterUsable(w) && w != sState.holster[i] && !other) {
			return w;
		}
	}

	return WEAPON_NONE;
}

/* A tap of physical hand p's lower button in slot i's zone: the slot steps to the next gun or item
 * of its kind (rules 34 and 45), with a firm buzz and its name on the HUD; refused with two weak
 * pulses */
static void vrHolsterStep(s32 p, s32 i)
{
	if (i == VRH_GUN2) {
		i = VRH_GUN1;
	}
	s32 from = sState.holster[i];
	s32 weapon = vrHolsterNextItem(i);
	s32 oldside = sState.gunside;
	s32 zone = vrHolsterSlotZone(i);
	s32 oldheld[2], oldparked[2];

	vrHolsterSaveHands(oldheld, oldparked);

	if (!vrhStepHolster(&sState, p, i, weapon, vrHolsterGunSideBusy() ? 1 : 0)) {
		VRH_DIAG("button: %c tap, zone %s: step refused (holster %d, next %d, held %d/%d, reloading %d,"
				" item busy %d)", "LR"[p], vrHolsterZoneName(zone), from, weapon, sState.held[VRH_L],
				sState.held[VRH_R], vrReloadHoldsSwitch(), vrHolsterItemBusy());
		vrHolsterBuzzRefused(p);
		return;
	}

	if (i == VRH_GUN1) {
		sState.holster[VRH_GUN2] = invHasDoubleWeaponIncAllGuns(weapon, weapon) ? weapon : WEAPON_NONE;
	}

	VRH_DIAG("button: %c tap, zone %s: step %d -> %d, held %d/%d -> %d/%d, gun side %c -> %c",
			"LR"[p], vrHolsterZoneName(zone), from, weapon, oldheld[VRH_L], oldheld[VRH_R],
			sState.held[VRH_L], sState.held[VRH_R], "LR"[oldside], "LR"[sState.gunside]);
	vrHolsterApplyHand(p, oldside, oldheld, oldparked, 1, "step");
	vrHolsterHud(bgunGetName(weapon));
}

/* Physical hand p's lower face button (A on the right controller, X on the left), through
 * inputVrFaceButton: logical hand p ^ gun side, whose lower button get_button_state names "a" on
 * logical 1 and "x" on logical 0 */
static s32 vrHolsterLowerButton(s32 p)
{
	s32 l = vrHolsterLogical(p);

	return inputVrFaceButton(l, l ? "a" : "x") ? 1 : 0;
}

/* The kind of a zone's menu and slot (the layout's): an item slot's own, else guns (VRH_GUN1, also
 * for no zone) */
static s32 vrHolsterZoneKind(s32 zone)
{
	s32 i = vrHolsterZoneSlot(zone);

	if (i == VRH_GUN2) {
		return VRH_GUN1;
	}

	return i >= 0 ? i : VRH_GUN1;
}

/* PD-VRR name of a kind (vrHolsterZoneKind) */
static const char *vrHolsterKindName(s32 kind)
{
	return kind == VRH_POUCH ? "gadget" : kind == VRH_THROW ? "throwable" : kind == VRH_GUN3 ? "two-handed" : "one-handed";
}

/* The inventory has a usable weapon of a kind (a slot, VRH_GUN1 for guns): the menu of that kind
 * would not be empty */
static s32 vrHolsterHasKind(s32 kind)
{
	s32 n = invGetCount();
	s32 i, w;

	for (i = 0; i < n; i++) {
		w = invGetWeaponNumByIndex(i);

		if (vrHolsterFitsSlot(w, kind) && vrHolsterUsable(w)) {
			return 1;
		}
	}

	return 0;
}

bool vrHolsterFaceButtons(bool allowed, bool detonating)
{
	struct player *player = g_Vars.currentplayer;
	bool use = false;
	s32 p;

	if (!vrHolsterActive()) {
		sFaceDown[VRH_L] = 0;
		sFaceDown[VRH_R] = 0;
		sUseGripPrev[VRH_L] = 1;
		sUseGripPrev[VRH_R] = 1;
		sMenuHand = -1;
		return false;
	}

	if (player->activemenumode == AMMODE_CLOSED) {
		sMenuHand = -1;
	}

	/* A tick without this call (a cutscene) counts as not allowed: a button held through it waits */
	if (g_Vars.lvframenum - sFaceFrame > 1) {
		allowed = false;
	}

	sFaceFrame = g_Vars.lvframenum;
	vrHolsterEnsureFilled();
	vrHolsterSyncInventory();

	for (p = 0; p < 2; p++) {
		s32 zone = sButtonZone[p];

		if (!vrHolsterLowerButton(p)) {
			if (allowed && !detonating && sFaceDown[p] > 0) {
				if (vrHolsterZoneSlot(zone) >= 0) {
					vrHolsterStep(p, vrHolsterZoneSlot(zone));
				} else if (VrActivateButton == VR_ACTIVATE_A_BUTTON) {
					VRH_DIAG("button: %c tap, zone %s: use", "LR"[p], vrHolsterZoneName(zone));
					use = true;
				}
			}

			sFaceDown[p] = 0;
		} else if (!allowed || detonating || player->activemenumode != AMMODE_CLOSED) {
			/* Held while buttons are not handled (a detonation by A + B or a B tap, the other
			 * hand's menu): it does nothing until it is let go */
			sFaceDown[p] = -1;
		} else if (sFaceDown[p] >= 0) {
			if (sFaceDown[p] > TICKS(15)) {
				/* Outside the five zones a hand holding an item opens the menu of that item's kind,
				 * as if in its slot's zone, so a pick replaces the item in the hand (rule 45); in a
				 * zone, the zone's kind */
				s32 menuzone = zone;
				const char *why = zone == VRH_ZONE_NONE ? "default" : "the zone's kind";

				if (zone == VRH_ZONE_NONE && vrHolsterIsItemSlot(sState.held[p])) {
					menuzone = vrHolsterSlotZone(sState.held[p]);
					why = "the item in hand's kind";
				}

				/* A menu of a kind the inventory has none of would be an empty wheel: refused
				 * as a step is */
				if (!vrHolsterHasKind(vrHolsterZoneKind(menuzone))) {
					VRH_DIAG("button: %c hold, zone %s: %s menu (%s) refused (nothing of its"
							" kind)", "LR"[p], vrHolsterZoneName(zone),
							vrHolsterKindName(vrHolsterZoneKind(menuzone)), why);
					vrHolsterBuzzRefused(p);
				} else {
					sMenuHand = p;
					sMenuZone = menuzone;
					VRH_DIAG("button: %c hold, zone %s: %s menu (%s), held %d/%d", "LR"[p],
							vrHolsterZoneName(zone), vrHolsterKindName(vrHolsterZoneKind(menuzone)), why,
							sState.held[VRH_L], sState.held[VRH_R]);
					amOpen();

					/* Not opened (passive mode): no menu inherits this hand and zone */
					if (player->activemenumode == AMMODE_CLOSED) {
						vrHolsterMenuClosed();
					}
				}

				sFaceDown[p] = -1;
			} else {
				sFaceDown[p] += g_Vars.lvupdate60;
			}
		}

		{
			s32 grip = get_button_state(vrHolsterLogical(p), "grip") ? 1 : 0;

			if (VrActivateButton == VR_ACTIVATE_GRIP && grip && !sUseGripPrev[p]
					&& !(player->bondmovemode == MOVEMODE_BIKE && sGrabTryFrame == g_Vars.lvframe60)) {
				if (allowed && !detonating && player->activemenumode == AMMODE_CLOSED
						&& vrHolsterZoneSlot(zone) < 0
						&& sZoneBlank[p] == VRH_ZONE_NONE
						&& player->bondmovemode != MOVEMODE_GRAB
						&& !(vrHolsterPoseIndex(p) == 0 && (vrReloadFreeHandInRack() || vrReloadFreeHandAtAmmo()))) {
					VRH_DIAG("grip: %c press, zone %s: use", "LR"[p], vrHolsterZoneName(zone));
					use = true;
				}
			}

			sUseGripPrev[p] = grip;
		}
	}

	return use;
}

s32 vrHolsterMenuHand(void)
{
	if (!vrHolsterActive() || g_Vars.currentplayer->activemenumode == AMMODE_CLOSED) {
		return -1;
	}

	return sMenuHand;
}

s32 vrHolsterMenuButton(void)
{
	s32 p = vrHolsterMenuHand();

	return p < 0 ? -1 : vrHolsterLowerButton(p);
}

/* The kind the hold-A/X menu shows (a slot, VRH_GUN1 for guns): a menu opened by
 * vrHolsterFaceButtons in an item slot's zone, or outside the zones by a hand holding an item,
 * shows that slot's kind; anywhere else, and a menu opened by the vanilla code path, shows guns */
static s32 vrHolsterMenuKind(void)
{
	return vrHolsterMenuHand() >= 0 ? vrHolsterZoneKind(sMenuZone) : VRH_GUN1;
}

void vrHolsterMenuClosed(void)
{
	sMenuHand = -1;
	sMenuZone = VRH_ZONE_NONE;
}

bool vrHolsterMenuOffers(s32 weaponnum)
{
	return vrHolsterActive() && vrHolsterFitsSlot(weaponnum, vrHolsterMenuKind()) && vrHolsterUsable(weaponnum);
}

bool vrHolsterOnMenuPickHand(s32 weaponnum)
{
	s32 p = vrHolsterMenuHand();
	s32 oldside, ok;
	s32 oldheld[2], oldparked[2];

	if (p < 0) {
		return vrHolsterOnMenuPick(weaponnum);
	}

	/* Fists, keys and other items keep the vanilla equip (the menu with holsters does not show
	 * them) */
	if (vrHolsterSlotOf(weaponnum) < 0) {
		return false;
	}

	vrHolsterEnsureFilled();
	vrHolsterSyncInventory();

	oldside = sState.gunside;
	vrHolsterSaveHands(oldheld, oldparked);

	/* The core takes the zone as the slot (rule 45): a weapon of another kind than the menu's
	 * (which shows only its own) would land in the wrong slot */
	ok = vrHolsterFitsSlot(weaponnum, vrHolsterMenuKind()) && vrHolsterUsable(weaponnum)
		&& vrhOnMenuPickHand(&sState, p, sMenuZone, weaponnum, vrHolsterGunSideBusy() ? 1 : 0);

	VRH_DIAG("holster menu pick: %c, zone %s, weapon %d: %s, slots %d/%d/%d/%d/%d, held %d/%d -> %d/%d,"
			" gun side %c -> %c, gun side busy %d", "LR"[p], vrHolsterZoneName(sMenuZone), weaponnum,
			ok ? "done" : "refused", sState.holster[VRH_GUN1], sState.holster[VRH_GUN2],
			sState.holster[VRH_GUN3], sState.holster[VRH_POUCH], sState.holster[VRH_THROW],
			oldheld[VRH_L], oldheld[VRH_R], sState.held[VRH_L], sState.held[VRH_R], "LR"[oldside],
			"LR"[sState.gunside], vrHolsterGunSideBusy());

	if (ok) {
		if (weaponHasFlag(weaponnum, WEAPONFLAG_DUALWIELD)) {
			sState.holster[VRH_GUN2] = invHasDoubleWeaponIncAllGuns(weaponnum, weaponnum) ? weaponnum : WEAPON_NONE;
		}
		vrHolsterApplyHand(p, oldside, oldheld, oldparked, 0, "menu pick");
	} else {
		vrHolsterBuzzRefused(p);
	}

	return true;
}

bool vrHolsterCtrlInZone(s32 ctrl)
{
	if (!vrHolsterActive() || ctrl < 0 || ctrl > 1) {
		return false;
	}

	return vrHolsterZone(gCtrlPos[ctrl], NULL) != VRH_ZONE_NONE;
}

s32 vrHolsterGrabEdge(void)
{
	s32 edge = 0;
	s32 p;

	if (!vrHolsterActive()) {
		sGrabHand = -1;
		sGrabPrev[VRH_L] = 1;
		sGrabPrev[VRH_R] = 1;
		return 0;
	}

	vrHolsterEnsureFilled();

	for (p = 0; p < 2; p++) {
		s32 grip = get_button_state(vrHolsterLogical(p), "grip") ? 1 : 0;

		if (grip && !sGrabPrev[p]) {
			s32 zone = vrHolsterZone(gCtrlPos[vrHolsterPoseIndex(p)], NULL);

			/* Not a press that draws, swaps or buzzes empty (any press in one of the five zones,
			 * the shoulders too while they are the reload's), nor one by a hand holding a gun or an
			 * item (parked counts) or one during a reload (the free hand's grip is the reload's,
			 * as it is while the gun waits for a grip's rack, which vrReloadBusy no longer counts) */
			if (sGrabHand < 0 && edge == 0 && sState.held[p] < 0 && !vrReloadBusy()
					&& !vrReloadNeedsGripRack(HAND_RIGHT)
					&& g_Vars.currentplayer->bondmovemode == MOVEMODE_WALK
					&& vrCtrlPoseGood(vrHolsterPoseIndex(p)) && zone == VRH_ZONE_NONE) {
				sGrabHand = p;
				sGrabTryFrame = g_Vars.lvframe60;
				edge = 1;
			}
		} else if (!grip && sGrabPrev[p] && p == sGrabHand) {
			sGrabHand = -1;
			edge = -1;
		}

		sGrabPrev[p] = grip;
	}

	return edge;
}

void vrHolsterGrabResult(bool grabbed)
{
	if (!grabbed) {
		sGrabHand = -1;
	}
}

s32 vrHolsterGrabPose(void)
{
	return vrHolsterActive() && sGrabHand >= 0 ? vrHolsterPoseIndex(sGrabHand) : -1;
}

bool vrHolsterEngineSwitch(void)
{
	s32 weapon, dual;

	if (!vrHolsterActive()) {
		return false;
	}

	vrHolsterEnsureFilled();
	vrHolsterSyncInventory();
	vrhWeapon(&sState, &weapon, &dual);
	vrHolsterEquip(weapon, dual);

	return true;
}

/* The remote mines thrown by the current player in the prop list from prop on (and their children:
 * a mine stuck to a chr or an object is its child) that have not gone off: a weapon prop marked at
 * the throw (OBJFLAG3_00000008, bgunCreateThrownProjectile) with the player's owner bits, which the
 * detonation matches (weaponTick). A remote mine lying in the level as a pickup has no such mark. */
static s32 vrHolsterCountPlacedRemoteMines(struct prop *prop)
{
	s32 n = 0;

	for (; prop != NULL; prop = prop->next) {
		if (prop->type == PROPTYPE_WEAPON && prop->weapon != NULL) {
			struct weaponobj *weapon = prop->weapon;
			struct defaultobj *obj = &weapon->base;

			if (weapon->weaponnum == WEAPON_REMOTEMINE && (obj->flags3 & OBJFLAG3_00000008)
					&& (obj->hidden & OBJHFLAG_DELETING) == 0 && weapon->timer240 != -1
					&& (s32) ((obj->hidden & 0xf0000000) >> 28) == g_Vars.currentplayernum) {
				n++;
			}
		}

		if (prop->child != NULL) {
			n += vrHolsterCountPlacedRemoteMines(prop->child);
		}
	}

	return n;
}

bool vrHolsterBTapDetonates(void)
{
	s32 weapon, mines;

	if (!vrHolsterActive()) {
		return false;
	}

	weapon = bgunGetWeaponNum(HAND_RIGHT);

	if (weapon != WEAPON_REMOTEMINE && weapon != WEAPON_UNARMED) {
		return false;
	}

	/* The whole list: the active props, then the paused ones (activepropstail->next) */
	mines = vrHolsterCountPlacedRemoteMines(g_Vars.activeprops);

	if (weapon == WEAPON_UNARMED && mines == 0) {
		return false;
	}

	VRH_DIAG("button: B tap: detonate, weapon %d, remote mines placed %d", weapon, mines);

	return true;
}

bool vrHandParked(s32 h)
{
	s32 p;

	if (!vrHolsterActive() || (h != HAND_RIGHT && h != HAND_LEFT)) {
		return false;
	}

	/* Only a pair's copy is the engine's: a gun parked behind an item, or after it until its grip
	 * closes (rule 41), is not in the engine at all (it holds the item, or fists), so the hide,
	 * fire and copy-weapon gates must not act on the item hand or a fist */
	if (!vrHolsterIsPair(sState.held)) {
		return false;
	}

	p = h == HAND_RIGHT ? sState.gunside : 1 - sState.gunside;

	return sState.parked[p] != 0;
}

bool vrReloadEjectButton(s32 h)
{
	if ((h != HAND_RIGHT && h != HAND_LEFT) || !vrReloadOwnsGun(h)) {
		return false;
	}

	/* A function's ammo with no row is the engine's (vrReloadOwnsAmmo; none today: the SuperDragon's
	 * grenade launcher has its own row since Task F9e, so B ejects its magazine): B does the engine's
	 * reload of it (the caller's bgunReloadIfPossible), except while the free hand is busy with the
	 * row's clip or rack, when the press is refused with the two weak pulses of a refused Y flip, on
	 * the gun hand's controller (logical 1). The left gun of a pair (no row's gun with a second ammo
	 * dual wields) keeps the Y flip */
	if (h == HAND_RIGHT && !vrReloadOwnsSelectedFunc(HAND_RIGHT)) {
		if (vrReloadFreeHandBusy(HAND_RIGHT)) {
			VRH_DIAG("holster reload B: refused, the selected function's reload waits for the free hand");
			vrHolsterBuzzRefused(vrHolsterLogical(1));
			return true;
		}

		return false;
	}

	/* The left gun of a pair (owned, so manual reload and the holsters are on): the flip waits for
	 * the next tick, where every gun side change happens (vrHolsterApplyYFlip) */
	if (h == HAND_LEFT) {
		sYFlipPending = 1;
		sYFlipFrame = g_Vars.lvframenum;
	} else if (vrReloadEjectRefused()) {
		/* A gun that opens itself after the shot (the Rocket Launcher's hatch) keeps its round: the
		 * two weak pulses of a refused Y flip, on the gun hand's controller */
		VRH_DIAG("holster reload B: refused, the gun opens after its shot and has its round in");
		vrHolsterBuzzRefused(vrHolsterLogical(1));
	} else {
		vrReloadRequestEject(HAND_RIGHT);
	}

	return true;
}

bool vrHolsterGripAimBlocked(void)
{
	struct gunctrl *ctrl;

	if (!vrHolsterActive()) {
		return false;
	}

	/* A pending draw counts: the grip is already holding the gun or item that is coming. An item
	 * blocks too (the horizon scanner is in sight mode while equipped anyway). */
	ctrl = &g_Vars.currentplayer->gunctrl;

	return vrHolsterSlotOf(ctrl->weaponnum) >= 0
		|| (ctrl->switchtoweaponnum >= 0 && vrHolsterSlotOf(ctrl->switchtoweaponnum) >= 0);
}

void vrHolsterLogMark(void)
{
	static const char names[2] = { 'L', 'R' };
	s32 p;

	/* The sounds started in the last 10 s, to name one heard in the headset */
	sndDumpRecent();

	VRH_DIAG("holster mark: body frame cm (x right, y up, z back, unmirrored); pref=%d side=%d"
			" hip(%.1f %.1f %.1f)-(%.1f %.1f %.1f) r%.0f shoulder(%.1f %.1f %.1f) r%.0f"
			" chest(%.1f %.1f %.1f)-(%.1f %.1f %.1f) r%.0f rhip(%.1f %.1f %.1f)-(%.1f %.1f %.1f) r%.0f"
			" lshoulder(%.1f %.1f %.1f) r%.0f, x negated when pref=1, distances to the segments;"
			" layout hip %d shoulder %d chest %d rhip %d lshoulder %d",
			VrLeftHandedPref, VrLeftHandedMode,
			VRH_HIP_X, VRH_HIP_Y, VRH_HIP_Z, VRH_HIP_X2, VRH_HIP_Y2, VRH_HIP_Z2, VRH_HIP_RAD,
			VRH_SHOULDER_X, VRH_SHOULDER_Y, VRH_SHOULDER_Z, VRH_SHOULDER_RAD,
			VRH_CHEST_X, VRH_CHEST_Y, VRH_CHEST_Z, VRH_CHEST_X2, VRH_CHEST_Y2, VRH_CHEST_Z2, VRH_CHEST_RAD,
			VRH_RHIP_X, VRH_RHIP_Y, VRH_RHIP_Z, VRH_RHIP_X2, VRH_RHIP_Y2, VRH_RHIP_Z2, VRH_RHIP_RAD,
			VRH_LSHOULDER_X, VRH_LSHOULDER_Y, VRH_LSHOULDER_Z, VRH_LSHOULDER_RAD,
			sState.layout[VRH_ZONE_HIP], sState.layout[VRH_ZONE_SHOULDER], sState.layout[VRH_ZONE_CHEST],
			sState.layout[VRH_ZONE_RHIP], sState.layout[VRH_ZONE_LSHOULDER]);

	for (p = 0; p < 2; p++) {
		f32 body[3], dist[VRH_NUM_ZONES - 1];
		const f32 *pos = gCtrlPos[vrHolsterPoseIndex(p)];
		s32 zone = vrHolsterZone(pos, dist);

		const f32 *q = gCtrlQuat[vrHolsterPoseIndex(p)];

		vrBodyLocal(pos, body);
		VRH_DIAG("holster mark %c pos(%.1f %.1f %.1f) zone=%d hip=%.1f shoulder=%.1f chest=%.1f rhip=%.1f"
				" lshoulder=%.1f tracked=%d raw(%.2f %.2f %.2f) q(%.4f %.4f %.4f %.4f)", names[p], body[0],
				body[1], body[2], zone, dist[0], dist[1], dist[2], dist[3], dist[4],
				vrCtrlPoseGood(vrHolsterPoseIndex(p)), pos[0], pos[1], pos[2], q[0], q[1], q[2], q[3]);
	}
}

/* The layout index (zone - 1) of a Holster Layout spot by its physical side: the zones are the
 * setting's gun hand's, so left-handed the left side is the gun hand's. -1 for a bad spot. */
static s32 vrHolsterSpotIndex(s32 spot)
{
	static const s32 right[VRH_NUM_SPOTS] = {
		VRH_ZONE_LSHOULDER, VRH_ZONE_SHOULDER, VRH_ZONE_CHEST, VRH_ZONE_HIP, VRH_ZONE_RHIP,
	};
	static const s32 left[VRH_NUM_SPOTS] = {
		VRH_ZONE_SHOULDER, VRH_ZONE_LSHOULDER, VRH_ZONE_CHEST, VRH_ZONE_RHIP, VRH_ZONE_HIP,
	};

	if (spot < 0 || spot >= VRH_NUM_SPOTS) {
		return -1;
	}

	return (VrLeftHandedPref ? left : right)[spot] - 1;
}

s32 vrHolsterZoneSpot(s32 zone)
{
	s32 spot;

	for (spot = 0; spot < VRH_NUM_SPOTS; spot++) {
		if (vrHolsterSpotIndex(spot) == zone - 1) {
			return spot;
		}
	}

	return -1;
}

bool vrHolsterSpotShowModelGet(s32 spot)
{
	if (spot >= 0 && spot < VRH_NUM_SPOTS) {
		return VrHolsterSpotShowModel[spot];
	}

	return true;
}

void vrHolsterSpotShowModelSet(s32 spot, bool show)
{
	if (spot >= 0 && spot < VRH_NUM_SPOTS) {
		VrHolsterSpotShowModel[spot] = show;
	}
}

s32 vrHolsterLayoutGet(s32 spot)
{
	s32 k = vrHolsterSpotIndex(spot);

	return k < 0 ? 0 : VrHolsterLayout[k];
}

void vrHolsterLayoutSet(s32 spot, s32 slot)
{
	s32 k = vrHolsterSpotIndex(spot);
	s32 j;

	if (k < 0 || slot < 0 || slot >= VRH_NUM_SLOTS || VrHolsterLayout[k] == slot) {
		return;
	}

	/* The spot that had slot takes this spot's old one, so the layout stays a permutation */
	for (j = 0; j < VRH_NUM_ZONES - 1; j++) {
		if (VrHolsterLayout[j] == slot) {
			VrHolsterLayout[j] = VrHolsterLayout[k];
		}
	}

	VrHolsterLayout[k] = slot;
	vrHolsterApplyLayout("menu");
}

void vrHolsterLayoutReset(void)
{
	struct vrhstate def;
	s32 j;

	/* The core's default (rule 51) */
	vrhInit(&def, WEAPON_NONE, WEAPON_NONE, VRH_R);

	for (j = 0; j < VRH_NUM_ZONES - 1; j++) {
		VrHolsterLayout[j] = def.layout[j + 1];
	}

	vrHolsterApplyLayout("default");
}

bool vrHolsterIsDevice(s32 weaponnum)
{
	switch (weaponnum) {
	case WEAPON_NIGHTVISION:
	case WEAPON_XRAYSCANNER:
	case WEAPON_IRSCANNER:
	case WEAPON_RTRACKER:
	case WEAPON_CLOAKINGDEVICE:
	case WEAPON_EYESPY:
		return true;
	}

	return false;
}

bool vrHolsterIsTriggerItem(s32 weaponnum)
{
	return vrHolsterIsDevice(weaponnum) || weaponnum == WEAPON_DISGUISE40 || weaponnum == WEAPON_DISGUISE41;
}

bool vrHolsterHoldsDevice(void)
{
	s32 weaponnum = bgunGetWeaponNum(HAND_RIGHT);

	return vrHolsterActive() && (vrHolsterIsTriggerItem(weaponnum) || vrHolsterIsG5Detonator(weaponnum));
}

bool vrHolsterDeviceTrigger(void)
{
	s32 weaponnum = bgunGetWeaponNum(HAND_RIGHT);
	s32 state;
	s32 on;

	if (!vrHolsterHoldsDevice()) {
		return false;
	}

	/* The diagnostic mark is trigger + stick click (vrReloadTick): not a use */
	if (get_button_state(VrLeftHandedPref ? 1 : 0, "thumbstick_click")) {
		return false;
	}

	/* G5 Building's Detonator: the caller detonates, as a B tap does */
	if (vrHolsterIsG5Detonator(weaponnum)) {
		VRH_DIAG("device: G5 detonator: detonate by the trigger");
		vrHolsterPulse(sState.gunside, VRH_BUZZ_DRAW_AMP, VRH_BUZZ_DRAW_SECS, 0);
		return true;
	}

	/* The disguise goes on and leaves the hand (bgunWearDisguise), as the original's draw does */
	if (weaponnum == WEAPON_DISGUISE40 || weaponnum == WEAPON_DISGUISE41) {
		VRH_DIAG("device: disguise %d worn by the trigger", weaponnum);
		vrHolsterPulse(sState.gunside, VRH_BUZZ_DRAW_AMP, VRH_BUZZ_DRAW_SECS, 0);
		bgunWearDisguise(weaponnum);
		return false;
	}

	state = currentPlayerGetDeviceState(weaponnum);

	if (state == DEVICESTATE_UNEQUIPPED) {
		return false;
	}

	/* As the pause Inventory's pick: the vision modes stay exclusive, and the CamSpy turned on
	 * launches next tick (playerTick: eyespyTryLaunch), or takes control of one already out */
	on = state == DEVICESTATE_INACTIVE;
	currentPlayerSetDeviceActive(weaponnum, on);
	vrHolsterItemHud(weaponnum, on ? "on" : "off");
	vrHolsterPulse(sState.gunside, VRH_BUZZ_DRAW_AMP, VRH_BUZZ_DRAW_SECS, 0);
	VRH_DIAG("device: weapon %d %s by the trigger", weaponnum, on ? "on" : "off");

	return false;
}

struct vrholstermodel {
	s32 weaponnum;
	u16 fileid;
	struct model model;
	u32 *rwdatas;
	s32 rwdatalen;
};

static struct vrholstermodel sHolsterModels[VRH_NUM_SLOTS];
static struct modeldef *sCachedModeldefs[128];

void vrHolsterResetModels(void)
{
	s32 i;
	for (i = 0; i < VRH_NUM_SLOTS; i++) {
		if (sHolsterModels[i].rwdatas != NULL) {
			free(sHolsterModels[i].rwdatas);
			sHolsterModels[i].rwdatas = NULL;
		}
		sHolsterModels[i].weaponnum = WEAPON_NONE;
		sHolsterModels[i].fileid = 0;
		sHolsterModels[i].rwdatalen = 0;
		memset(&sHolsterModels[i].model, 0, sizeof(struct model));
	}
	memset(sCachedModeldefs, 0, sizeof(sCachedModeldefs));
}

static u16 vrHolsterGetFileIdOfWeapon(s32 weaponnum)
{
	struct weapon *weapon;

	if (weaponnum <= WEAPON_NONE) {
		return 0;
	}

	weapon = weaponFindById(weaponnum);

	if (weaponnum == WEAPON_MAULER) {
		return FILE_GSKPISTOL;
	}

	if (weaponnum == WEAPON_ROCKETLAUNCHER) {
		return FILE_GDYROCKET;
	}

	if (weapon != NULL && weapon->hi_model != 0) {
		return weapon->hi_model;
	}

	switch (weaponnum) {
	case WEAPON_FARSIGHT:        return FILE_GZ2020;
	case WEAPON_ROCKETLAUNCHER:  return FILE_GDYROCKET;
	case WEAPON_COMBATBOOST:
	case WEAPON_SUICIDEPILL:     return FILE_PCHRSPEEDPILL;
	case WEAPON_BRIEFCASE:
	case WEAPON_BRIEFCASE2:
	case WEAPON_SUITCASE:        return FILE_PCHRBRIEFCASE;
	case WEAPON_NIGHTVISION:
	case WEAPON_XRAYSCANNER:     return FILE_PXRAYSPECS;
	case WEAPON_IRSCANNER:       return FILE_GIRSCANNER;
	case WEAPON_EYESPY:          return FILE_CEYESPY;
	case WEAPON_DOORDECODER:     return FILE_PCHRDOORDECODER;
	case WEAPON_DATAUPLINK:      return FILE_GCOMMSUPLINK;
	case WEAPON_TRACERBUG:       return FILE_PCHRBUG;
	case WEAPON_ECMMINE:         return FILE_GECMMINE;
	case WEAPON_CLOAKINGDEVICE:  return FILE_PCHRCLOAKER;
	case WEAPON_HORIZONSCANNER:  return FILE_PBINOCULARS;
	case WEAPON_COMMSRIDER:      return FILE_PCHRBUG;
	case WEAPON_TARGETAMPLIFIER: return FILE_PTARGETAMP;
	default:
		break;
	}
	return 0;
}

static void vrHolsterGetWeaponGripOffset(s32 weaponnum, struct coord *out)
{
	out->x = 0.0f;
	out->y = 0.0f;
	out->z = 0.0f;

	switch (weaponnum) {
	// 20 cm plus bas
	case WEAPON_MAGSEC4:
	case WEAPON_DY357MAGNUM:
	case WEAPON_DY357LX:
	case WEAPON_RCP120:
	case WEAPON_SHOTGUN:
	case WEAPON_SNIPERRIFLE:
	case WEAPON_FARSIGHT:
	case WEAPON_DEVASTATOR:
	case WEAPON_TRANQUILIZER:
	case WEAPON_PSYCHOSISGUN:
	case WEAPON_LASER:
	case WEAPON_PP9I:
	case WEAPON_CC13:
	case WEAPON_KL01313:
	case WEAPON_KF7SPECIAL:
	case WEAPON_ZZT:
	case WEAPON_DMC:
	case WEAPON_AR53:
	case WEAPON_RCP45:
		out->z = -20.0f;
		break;

	// 20 cm plus haut
	case WEAPON_CMP150:
	case WEAPON_CYCLONE:
		out->z = 20.0f;
		break;

	// 30 cm plus haut
	case WEAPON_DRAGON:
	case WEAPON_SUPERDRAGON:
		out->z = 30.0f;
		break;

	// 20 cm vers la gauche
	case WEAPON_K7AVENGER:
		out->x = -20.0f;
		break;

	case WEAPON_EYESPY:
		out->x = -14.5f;
		out->y = 73.5f;
		out->z = -0.5f;
		break;

	default:
		break;
	}
}

#if 0 // Disabled: holster keyboard tuning (F1-F5)
static s32 s_TuneSelectedSlot = VRH_GUN3; // default selection: Two-Handed (Chest)
#endif
static struct coord s_HolsterTuneOffsets[VRH_NUM_SLOTS][128];
static struct coord s_HolsterTuneRot[VRH_NUM_SLOTS][128];

static void vrHolsterGetDefaultTuneRot(s32 slot, s32 weaponnum, struct coord *out)
{
	s32 zone = vrHolsterSlotZone(slot);

	out->x = 0.0f;
	out->y = 0.0f;
	out->z = 0.0f;

	// Gadgets placed in hip holsters (left or right)
	if (slot == VRH_POUCH && (zone == VRH_ZONE_HIP || zone == VRH_ZONE_RHIP)) {
		bool isRightHip = (VrLeftHandedPref == 0) ? (zone == VRH_ZONE_RHIP) : (zone == VRH_ZONE_HIP);
		if (isRightHip) {
			switch (weaponnum) {
			case WEAPON_EYESPY:
				out->x = (f32)M_PI;         // 180 deg
				out->y = (f32)M_PI;         // 180 deg
				out->z = (f32)M_PI * 1.25f; // 225 deg
				return;
			case WEAPON_COMMSRIDER:
			case WEAPON_TRACERBUG:
			case WEAPON_TARGETAMPLIFIER:
				out->x = (f32)M_PI * 1.5f;  // 270 deg
				out->z = (f32)M_PI * 0.25f; // 45 deg
				return;
			case WEAPON_EXPLOSIVES:
			case WEAPON_ECMMINE:
				out->x = (f32)M_PI * 0.5f;  // 90 deg
				out->y = (f32)M_PI * 1.5f;  // 270 deg
				out->z = (f32)M_PI * 1.75f; // 315 deg
				return;
			case WEAPON_AUTOSURGEON:
				out->x = (f32)M_PI * 1.5f;  // 270 deg
				out->z = (f32)M_PI * 0.25f; // 45 deg
				return;
			case WEAPON_HORIZONSCANNER:
			case WEAPON_PRESIDENTSCANNER:
			case WEAPON_CLOAKINGDEVICE:
			case WEAPON_XRAYSCANNER:
			case WEAPON_NIGHTVISION:
			case WEAPON_IRSCANNER:
			case WEAPON_RTRACKER:
				out->z = (f32)M_PI * 0.25f; // 45 deg
				return;
			case WEAPON_SKEDARBOMB:
				out->x = (f32)M_PI * 1.5f;  // 270 deg
				return;
			case WEAPON_DATAUPLINK:
				out->x = (f32)M_PI;         // 180 deg
				out->y = (f32)M_PI;         // 180 deg
				out->z = (f32)M_PI * 1.25f; // 225 deg
				return;
			default:
				break;
			}
		}
		switch (weaponnum) {
		case WEAPON_COMBATBOOST:
			out->x = (f32)M_PI * 0.5f;  // 90 deg
			out->y = (f32)M_PI;         // 180 deg
			out->z = (f32)M_PI * 0.75f; // 135 deg
			break;
		case WEAPON_XRAYSCANNER:
		case WEAPON_NIGHTVISION:
		case WEAPON_IRSCANNER:
			out->z = (f32)M_PI * 1.75f; // 315 deg
			break;
		case WEAPON_CLOAKINGDEVICE:
			out->z = (f32)M_PI * 1.75f; // 315 deg
			break;
		case WEAPON_RTRACKER:
		case WEAPON_PRESIDENTSCANNER:
			out->z = (f32)M_PI * 1.75f; // 315 deg
			break;
		case WEAPON_COMMSRIDER:
		case WEAPON_TRACERBUG:
		case WEAPON_TARGETAMPLIFIER:
			out->x = (f32)M_PI * 1.5f;  // 270 deg
			out->z = (f32)M_PI * 1.75f; // 315 deg
			break;
		case WEAPON_EXPLOSIVES:
			out->x = (f32)M_PI * 0.5f;  // 90 deg
			out->y = (f32)M_PI * 1.5f;  // 270 deg
			out->z = (f32)M_PI * 1.25f; // 225 deg
			break;
		case WEAPON_DATAUPLINK:
			out->x = (f32)M_PI;         // 180 deg
			out->y = (f32)M_PI;         // 180 deg
			out->z = (f32)M_PI * 0.75f; // 135 deg
			break;
		case WEAPON_EYESPY:
			out->x = (f32)M_PI;         // 180 deg
			out->y = (f32)M_PI;         // 180 deg
			out->z = (f32)M_PI * 0.75f; // 135 deg
			break;
		case WEAPON_ECMMINE:
			out->x = (f32)M_PI * 0.5f;  // 90 deg
			out->y = (f32)M_PI * 1.5f;  // 270 deg
			out->z = (f32)M_PI * 1.25f; // 225 deg
			break;
		case WEAPON_DOORDECODER:
			out->z = (f32)M_PI * 0.75f; // 135 deg
			break;
		case WEAPON_AUTOSURGEON:
			out->x = (f32)M_PI * 1.5f;  // 270 deg
			out->z = (f32)M_PI * 1.75f; // 315 deg
			break;
		case WEAPON_HORIZONSCANNER:
			out->z = (f32)M_PI * 1.75f; // 315 deg
			break;
		case WEAPON_DISGUISE40:
		case WEAPON_DISGUISE41:
		case WEAPON_SUITCASE:
			out->x = (f32)M_PI * 1.5f;  // 270 deg
			out->y = (f32)M_PI * 0.5f;  // 90 deg
			out->z = (f32)M_PI * 0.25f; // 45 deg
			break;
		default:
			out->x = (f32)M_PI * 1.5f;  // 270 deg
			break;
		}
		if (isRightHip) {
			if (fabsf(out->z - (f32)M_PI * 0.25f) < 0.01f || fabsf(out->z - (f32)M_PI * 0.75f) < 0.01f) {
				out->z += (f32)M_PI * 0.5f; // +90 deg (45 -> 135, 135 -> 225)
			}
		}
		return;
	}

	// Throwables placed in hip holsters (left or right)
	if (slot == VRH_THROW && (zone == VRH_ZONE_HIP || zone == VRH_ZONE_RHIP)) {
		bool isRightHip = (VrLeftHandedPref == 0) ? (zone == VRH_ZONE_RHIP) : (zone == VRH_ZONE_HIP);
		if (isRightHip) {
			switch (weaponnum) {
			case WEAPON_COMBATKNIFE:
				out->x = (f32)M_PI * 0.5f;  // 90 deg
				out->y = (f32)M_PI * 1.5f;  // 270 deg
				out->z = (f32)M_PI * 1.75f; // 315 deg
				return;
			case WEAPON_TIMEDMINE:
			case WEAPON_REMOTEMINE:
			case WEAPON_PROXIMITYMINE:
				out->x = 350.0f * ((f32)M_PI / 180.0f); // 350 deg
				out->y = 0.0f;
				out->z = (f32)M_PI * 0.25f; // 45 deg
				return;
			default:
				break;
			}
		}
		switch (weaponnum) {
		case WEAPON_COMBATKNIFE:
			out->x = (f32)M_PI * 0.5f;  // 90 deg
			out->y = (f32)M_PI * 1.5f;  // 270 deg
			out->z = (f32)M_PI * 1.25f; // 225 deg
			return;
		case WEAPON_GRENADE:
		case WEAPON_NBOMB:
			out->x = (f32)M_PI * 1.5f; // 270 deg
			return;
		case WEAPON_TIMEDMINE:
		case WEAPON_REMOTEMINE:
		case WEAPON_PROXIMITYMINE:
			out->x = 350.0f * ((f32)M_PI / 180.0f); // 350 deg
			out->y = 0.0f;
			out->z = (f32)M_PI * 1.75f; // 315 deg
			return;
		default:
			break;
		}
	}

	// One-handed guns placed in Chest holster
	if ((slot == VRH_GUN1 || slot == VRH_GUN2) && zone == VRH_ZONE_CHEST) {
		return;
	}

	// Two-handed guns placed in hip holsters (left or right)
	if (slot == VRH_GUN3 && (zone == VRH_ZONE_HIP || zone == VRH_ZONE_RHIP)) {
		bool isRightHip = (VrLeftHandedPref == 0) ? (zone == VRH_ZONE_RHIP) : (zone == VRH_ZONE_HIP);
		if (weaponnum == WEAPON_CROSSBOW || weaponnum == WEAPON_LASER) {
			out->z = isRightHip ? ((f32)M_PI * 0.25f) : ((f32)M_PI * 1.75f); // 45 deg right, 315 deg left
		}
#define VR_TEST_TWOHANDED_HIP_ROTZ 1
#if VR_TEST_TWOHANDED_HIP_ROTZ
		out->z += (isRightHip ? 345.0f : 15.0f) * ((f32)M_PI / 180.0f);
		if (out->z >= (f32)M_PI * 2.0f) {
			out->z -= (f32)M_PI * 2.0f;
		}
#endif
		return;
	}

	if (slot == VRH_GUN3 && weaponnum == WEAPON_CROSSBOW) {
		out->z = (f32)M_PI * 0.5f; // 90 degrees rotation on local Z axis
	} else if (slot == VRH_POUCH) {
		if (zone == VRH_ZONE_CHEST) {
			switch (weaponnum) {
			case WEAPON_COMBATBOOST:
				out->x = (f32)M_PI * 0.5f;  // 90 deg
				out->y = (f32)M_PI * 1.25f; // 225 deg
				out->z = (f32)M_PI * 1.5f;  // 270 deg
				break;
			case WEAPON_XRAYSCANNER:
			case WEAPON_NIGHTVISION:
			case WEAPON_IRSCANNER:
				out->x = (f32)M_PI * 1.75f; // 315 deg
				out->y = (f32)M_PI * 1.75f; // 315 deg
				out->z = (f32)M_PI * 0.5f;  // 90 deg
				break;
			case WEAPON_CLOAKINGDEVICE:
			case WEAPON_EXPLOSIVES:
				out->z = (f32)M_PI * 0.5f;  // 90 deg
				break;
			case WEAPON_RTRACKER:
			case WEAPON_PRESIDENTSCANNER:
			case WEAPON_DATAUPLINK:
			case WEAPON_HORIZONSCANNER:
				out->y = (f32)M_PI * 1.75f; // 315 deg
				out->z = (f32)M_PI * 0.5f;  // 90 deg
				break;
			case WEAPON_ECMMINE:
				out->x = (f32)M_PI;         // 180 deg
				out->y = (f32)M_PI * 1.75f; // 315 deg
				out->z = (f32)M_PI * 1.5f;  // 270 deg
				break;
			case WEAPON_EYESPY:
				out->x = (f32)M_PI * 1.5f;  // 270 deg
				out->z = (f32)M_PI * 1.5f;  // 270 deg
				break;
			case WEAPON_DOORDECODER:
				out->y = (f32)M_PI * 0.25f; // 45 deg
				out->z = (f32)M_PI * 1.5f;  // 270 deg
				break;
			case WEAPON_COMMSRIDER:
			case WEAPON_TRACERBUG:
			case WEAPON_TARGETAMPLIFIER:
				out->x = (f32)M_PI * 1.5f;  // 270 deg
				out->z = (f32)M_PI * 0.5f;  // 90 deg
				break;
			case WEAPON_AUTOSURGEON:
				out->z = (f32)M_PI * 1.5f;  // 270 deg
				break;
			case WEAPON_SUITCASE:
			case WEAPON_DISGUISE40:
			case WEAPON_DISGUISE41:
				out->x = (f32)M_PI;         // 180 deg
				out->y = (f32)M_PI * 0.75f; // 135 deg
				out->z = (f32)M_PI * 1.5f;  // 270 deg
				break;
			case WEAPON_SKEDARBOMB:
			default:
				break;
			}
			return;
		}
		if (weaponnum == WEAPON_XRAYSCANNER || weaponnum == WEAPON_IRSCANNER || weaponnum == WEAPON_NIGHTVISION || weaponnum == WEAPON_AUTOSURGEON) {
			out->x = (f32)M_PI * 0.5f; // 90 degrees on X
			out->z = (f32)M_PI * 0.5f; // 90 degrees on Z
		} else if (weaponnum == WEAPON_EXPLOSIVES) {
			out->x = (f32)M_PI * 0.5f; // 90 degrees on X
			out->z = (f32)M_PI * 1.5f; // 270 degrees on Z
		} else if (weaponnum == WEAPON_COMBATBOOST) {
			out->x = 0.0f;
			out->z = 0.0f;
		} else {
			out->x = (f32)M_PI * 0.5f; // 90 degrees on X for other gadgets (R-Tracker, Skedar Bomb, Disguise, etc.)
			out->z = 0.0f;
		}
	} else if (slot == VRH_THROW) {
		if (weaponnum == WEAPON_COMBATKNIFE) {
			out->x = (f32)M_PI * 0.5f; // 90 degrees on X
			out->z = (f32)M_PI * 1.5f; // 270 degrees on Z
		} else if (weaponnum == WEAPON_TIMEDMINE
				|| weaponnum == WEAPON_PROXIMITYMINE
				|| weaponnum == WEAPON_REMOTEMINE
				|| weaponnum == WEAPON_ECMMINE) {
			out->x = (f32)M_PI * 0.5f; // 90 degrees rotation on X axis for mines
			out->z = 0.0f;
		}
	}
}

static void vrHolsterGetDefaultTuneOffset(s32 slot, s32 weaponnum, struct coord *out)
{
	s32 zone = vrHolsterSlotZone(slot);

	out->x = 0.0f;
	out->y = 0.0f;
	out->z = 0.0f;

	// Gadgets placed in hip holsters (left or right)
	if (slot == VRH_POUCH && (zone == VRH_ZONE_HIP || zone == VRH_ZONE_RHIP)) {
		bool isRightHip = (VrLeftHandedPref == 0) ? (zone == VRH_ZONE_RHIP) : (zone == VRH_ZONE_HIP);
		if (isRightHip) {
			switch (weaponnum) {
			case WEAPON_EYESPY:
				out->x = 50.00f; out->y = 8.00f; out->z = -50.00f;
				return;
			case WEAPON_COMMSRIDER:
			case WEAPON_TRACERBUG:
			case WEAPON_TARGETAMPLIFIER:
				out->x = -1.00f; out->y = 0.00f; out->z = 1.00f;
				return;
			case WEAPON_EXPLOSIVES:
				out->x = -2.00f; out->y = -5.00f; out->z = 2.00f;
				return;
			case WEAPON_AUTOSURGEON:
				out->x = -3.00f; out->y = 0.00f; out->z = -2.00f;
				return;
			case WEAPON_HORIZONSCANNER:
				out->x = -2.00f; out->y = 0.00f; out->z = -2.00f;
				return;
			case WEAPON_PRESIDENTSCANNER:
			case WEAPON_RTRACKER:
				out->x = 1.00f; out->y = -1.00f; out->z = -1.00f;
				return;
			case WEAPON_CLOAKINGDEVICE:
				out->x = -3.00f; out->y = 0.00f; out->z = 1.00f;
				return;
			case WEAPON_SKEDARBOMB:
				out->x = 4.00f; out->y = 0.00f; out->z = 2.00f;
				return;
			case WEAPON_XRAYSCANNER:
			case WEAPON_NIGHTVISION:
			case WEAPON_IRSCANNER:
				out->x = -34.00f; out->y = -6.00f; out->z = 49.00f;
				return;
			case WEAPON_DATAUPLINK:
				out->x = -6.00f; out->y = 5.00f; out->z = -9.00f;
				return;
			default:
				break;
			}
		}
		switch (weaponnum) {
		case WEAPON_COMBATBOOST:
			out->x = 1.00f; out->y = 0.00f; out->z = -2.00f;
			return;
		case WEAPON_XRAYSCANNER:
		case WEAPON_NIGHTVISION:
		case WEAPON_IRSCANNER:
			out->x = 36.00f; out->y = -6.00f; out->z = 49.00f;
			return;
		case WEAPON_CLOAKINGDEVICE:
			out->x = -3.00f; out->y = 0.00f; out->z = 1.00f;
			return;
		case WEAPON_RTRACKER:
		case WEAPON_PRESIDENTSCANNER:
			out->x = 1.00f; out->y = -1.00f; out->z = -1.00f;
			return;
		case WEAPON_COMMSRIDER:
		case WEAPON_TRACERBUG:
		case WEAPON_TARGETAMPLIFIER:
			out->x = -1.00f; out->y = 0.00f; out->z = 1.00f;
			return;
		case WEAPON_EXPLOSIVES:
			out->x = -2.00f; out->y = -5.00f; out->z = 2.00f;
			return;
		case WEAPON_DATAUPLINK:
			out->x = -6.00f; out->y = 5.00f; out->z = -3.00f;
			return;
		case WEAPON_EYESPY:
			out->x = -25.00f; out->y = 1.00f; out->z = -63.00f;
			return;
		case WEAPON_ECMMINE:
			out->x = -3.00f; out->y = 0.00f; out->z = -2.00f;
			return;
		case WEAPON_DOORDECODER:
			out->x = 1.00f; out->y = 0.00f; out->z = 3.00f;
			return;
		case WEAPON_AUTOSURGEON:
			out->x = -3.00f; out->y = 0.00f; out->z = -2.00f;
			return;
		case WEAPON_HORIZONSCANNER:
			out->x = -2.00f; out->y = 0.00f; out->z = -2.00f;
			return;
		case WEAPON_DISGUISE40:
		case WEAPON_DISGUISE41:
			out->x = -3.00f; out->y = 0.00f; out->z = -2.00f;
			return;
		case WEAPON_SUITCASE:
			out->x = -1.00f; out->y = 4.00f; out->z = 0.00f;
			return;
		default:
			out->x = -3.00f; out->y = 0.00f; out->z = -2.00f;
			return;
		}
	}

	// Throwables placed in hip holsters (left or right)
	if (slot == VRH_THROW && (zone == VRH_ZONE_HIP || zone == VRH_ZONE_RHIP)) {
		bool isRightHip = (VrLeftHandedPref == 0) ? (zone == VRH_ZONE_RHIP) : (zone == VRH_ZONE_HIP);
		if (isRightHip) {
			switch (weaponnum) {
			case WEAPON_COMBATKNIFE:
				out->x = 1.00f; out->y = 10.00f; out->z = -5.00f;
				return;
			case WEAPON_TIMEDMINE:
			case WEAPON_REMOTEMINE:
			case WEAPON_PROXIMITYMINE:
				out->x = -1.00f; out->y = 2.00f; out->z = -8.00f;
				return;
			default:
				break;
			}
		}
		switch (weaponnum) {
		case WEAPON_COMBATKNIFE:
			out->x = -1.00f; out->y = 10.00f; out->z = -4.00f;
			return;
		case WEAPON_GRENADE:
		case WEAPON_NBOMB:
			out->x = 3.00f; out->y = -1.00f; out->z = -3.00f;
			return;
		case WEAPON_TIMEDMINE:
		case WEAPON_REMOTEMINE:
		case WEAPON_PROXIMITYMINE:
			out->x = -5.00f; out->y = 2.00f; out->z = -2.00f;
			return;
		default:
			break;
		}
	}

	// One-handed guns placed in Chest holster
	if ((slot == VRH_GUN1 || slot == VRH_GUN2) && zone == VRH_ZONE_CHEST) {
		switch (weaponnum) {
		case WEAPON_KL01313:
			out->x = 8.00f; out->y = 11.00f; out->z = 10.00f;
			return;
		case WEAPON_KF7SPECIAL:
			out->x = 12.00f; out->y = 14.00f; out->z = 10.00f;
			return;
		case WEAPON_ZZT:
			out->x = 8.00f; out->y = 13.00f; out->z = 9.00f;
			return;
		case WEAPON_DMC:
			out->x = 15.00f; out->y = 17.00f; out->z = 10.00f;
			return;
		case WEAPON_AR53:
			out->x = 11.00f; out->y = 13.00f; out->z = 10.00f;
			return;
		case WEAPON_RCP45:
			out->x = 31.00f; out->y = 24.00f; out->z = 12.00f;
			return;
		case WEAPON_PHOENIX:
			out->x = -7.00f; out->y = -6.00f; out->z = 10.00f;
			return;
		case WEAPON_CYCLONE:
			out->x = 10.00f; out->y = 6.00f; out->z = 10.00f;
			return;
		case WEAPON_PP9I:
			out->x = 11.00f; out->y = 13.00f; out->z = (VrLeftHandedPref != 0) ? 19.00f : 6.00f;
			return;
		default:
			out->x = 0.00f; out->y = 0.00f; out->z = 10.00f;
			return;
		}
	}

	// Two-handed guns placed in hip holsters (left or right)
	if (slot == VRH_GUN3 && (zone == VRH_ZONE_HIP || zone == VRH_ZONE_RHIP)) {
		bool isRightHip = (VrLeftHandedPref == 0) ? (zone == VRH_ZONE_RHIP) : (zone == VRH_ZONE_HIP);
		if (!isRightHip) {
			switch (weaponnum) {
			case WEAPON_SNIPERRIFLE:
				out->x = 5.00f; out->y = 6.00f; out->z = -4.00f;
				return;
			case WEAPON_ROCKETLAUNCHER:
				out->x = 8.00f; out->y = 19.00f; out->z = -9.00f;
				return;
			case WEAPON_CROSSBOW:
				out->x = -5.00f; out->y = -3.00f; out->z = 0.00f;
				return;
			case WEAPON_K7AVENGER:
				out->x = 19.00f; out->y = 3.00f; out->z = 4.00f;
				return;
			case WEAPON_LASER:
				out->x = 20.00f; out->y = 10.00f; out->z = -13.00f;
				return;
			case WEAPON_PSYCHOSISGUN:
				out->x = 4.00f; out->y = 25.00f; out->z = -8.00f;
				return;
			case WEAPON_SHOTGUN:
				out->x = -3.00f; out->y = 0.00f; out->z = 5.00f;
				return;
			default:
				break;
			}
		}
		switch (weaponnum) {
		case WEAPON_RCP120:
			out->x = 0.00f; out->y = 19.00f; out->z = -2.00f;
			break;
		case WEAPON_LAPTOPGUN:
			out->x = 2.00f; out->y = 0.00f; out->z = -4.00f;
			break;
		case WEAPON_DRAGON:
			out->x = 0.00f; out->y = 3.00f; out->z = -3.00f;
			break;
		case WEAPON_K7AVENGER:
			out->x = 21.00f; out->y = 3.00f; out->z = -8.00f;
			break;
		case WEAPON_AR34:
			out->x = -3.00f; out->y = 31.00f; out->z = -7.00f;
			break;
		case WEAPON_SUPERDRAGON:
			out->x = 0.00f; out->y = 8.00f; out->z = -7.00f;
			break;
		case WEAPON_SHOTGUN:
			out->x = 3.00f; out->y = 0.00f; out->z = 5.00f;
			break;
		case WEAPON_SNIPERRIFLE:
			out->x = 7.00f; out->y = 6.00f; out->z = -4.00f;
			break;
		case WEAPON_FARSIGHT:
			out->x = 0.00f; out->y = 27.00f; out->z = 6.00f;
			break;
		case WEAPON_DEVASTATOR:
			out->x = -2.00f; out->y = 9.00f; out->z = -9.00f;
			break;
		case WEAPON_ROCKETLAUNCHER:
			out->x = 8.00f; out->y = 19.00f; out->z = -9.00f;
			break;
		case WEAPON_CROSSBOW:
			out->x = 0.00f; out->y = -3.00f; out->z = 0.00f;
			break;
		case WEAPON_TRANQUILIZER:
			out->x = -3.00f; out->y = 21.00f; out->z = -8.00f;
			break;
		case WEAPON_LASER:
			out->x = 22.00f; out->y = 10.00f; out->z = 7.00f;
			break;
		case WEAPON_PSYCHOSISGUN:
			out->x = -4.00f; out->y = 28.00f; out->z = -11.00f;
			break;
		default:
			break;
		}
		if (!isRightHip) {
			out->x = -out->x;
		}
		return;
	}

	if (slot == VRH_GUN3) { // Two-Handed (Chest)
		switch (weaponnum) {
		case WEAPON_CALLISTO:
			out->x = 3.00f; out->y = -3.00f; out->z = 13.00f;
			break;
		case WEAPON_RCP120:
			out->x = 18.00f; out->y = 7.00f; out->z = 12.00f;
			break;
		case WEAPON_LAPTOPGUN:
			out->x = 7.00f; out->y = 2.00f; out->z = 11.00f;
			break;
		case WEAPON_DRAGON:
			out->x = 3.00f; out->y = -2.00f; out->z = 13.00f;
			break;
		case WEAPON_K7AVENGER:
			out->x = 7.00f; out->y = -6.00f; out->z = (VrLeftHandedPref != 0) ? 37.00f : -9.00f;
			break;
		case WEAPON_AR34:
			out->x = 23.00f; out->y = 22.00f; out->z = 17.00f;
			break;
		case WEAPON_SUPERDRAGON:
			out->x = 2.00f; out->y = -2.00f; out->z = 13.00f;
			break;
		case WEAPON_SHOTGUN:
			out->x = 8.00f; out->y = -12.00f; out->z = 13.00f;
			break;
		case WEAPON_REAPER:
			out->x = 8.00f; out->y = -7.00f; out->z = 25.00f;
			break;
		case WEAPON_SNIPERRIFLE:
			out->x = 5.00f; out->y = -6.00f; out->z = (VrLeftHandedPref != 0) ? 22.00f : 10.00f;
			break;
		case WEAPON_FARSIGHT:
			out->x = 39.00f; out->y = 18.00f; out->z = 20.00f;
			break;
		case WEAPON_DEVASTATOR:
			out->x = 6.00f; out->y = 0.00f; out->z = 13.00f;
			break;
		case WEAPON_ROCKETLAUNCHER:
			out->x = 12.00f; out->y = 3.00f; out->z = (VrLeftHandedPref != 0) ? 30.00f : 8.00f;
			break;
		case WEAPON_CROSSBOW:
			out->x = -5.00f; out->y = -9.00f; out->z = 11.00f;
			break;
		case WEAPON_TRANQUILIZER:
			out->x = 16.00f; out->y = 10.00f; out->z = 11.00f;
			break;
		case WEAPON_LASER:
			out->x = 6.00f; out->y = 0.00f; out->z = (VrLeftHandedPref != 0) ? 36.00f : -13.00f;
			break;
		case WEAPON_PSYCHOSISGUN:
			out->x = 16.00f; out->y = 10.00f; out->z = 11.00f;
			break;
		default:
			break;
		}
	} else if (slot == VRH_GUN1 || slot == VRH_GUN2) { // Hip holsters (Right & Left)
		switch (weaponnum) {
		case WEAPON_PHOENIX:
			out->x = 0.00f; out->y = -8.00f; out->z = 0.00f;
			break;
		case WEAPON_CYCLONE:
			out->x = 0.00f; out->y = 20.00f; out->z = 0.00f;
			break;
		case WEAPON_PP9I:
			out->x = 0.00f; out->y = 17.00f; out->z = 0.00f;
			break;
		case WEAPON_KL01313:
			out->x = 0.00f; out->y = 13.00f; out->z = 0.00f;
			break;
		case WEAPON_KF7SPECIAL:
			out->x = 0.00f; out->y = 22.00f; out->z = 0.00f;
			break;
		case WEAPON_ZZT:
			out->x = 0.00f; out->y = 19.00f; out->z = -7.00f;
			break;
		case WEAPON_DMC:
			out->x = 0.00f; out->y = 29.00f; out->z = 0.00f;
			break;
		case WEAPON_AR53:
			out->x = 0.00f; out->y = 20.00f; out->z = 0.00f;
			break;
		case WEAPON_RCP45:
			out->x = 0.00f; out->y = 39.00f; out->z = 0.00f;
			break;
		default:
			break;
		}
	} else if (slot == VRH_POUCH) { // Gadgets (Right Shoulder)
		if (zone == VRH_ZONE_CHEST) {
			switch (weaponnum) {
			case WEAPON_COMBATBOOST:
				out->x = 0.00f; out->y = -14.00f; out->z = 8.00f;
				break;
			case WEAPON_XRAYSCANNER:
			case WEAPON_NIGHTVISION:
			case WEAPON_IRSCANNER:
				out->x = -2.00f; out->y = -51.00f; out->z = 50.00f;
				break;
			case WEAPON_CLOAKINGDEVICE:
				out->x = 1.00f; out->y = -5.00f; out->z = 13.00f;
				break;
			case WEAPON_RTRACKER:
			case WEAPON_PRESIDENTSCANNER:
				out->x = 2.00f; out->y = -4.00f; out->z = 10.00f;
				break;
			case WEAPON_ECMMINE:
				out->x = 0.00f; out->y = -4.00f; out->z = 4.00f;
				break;
			case WEAPON_DATAUPLINK:
				out->x = -4.00f; out->y = -5.00f; out->z = 2.00f;
				break;
			case WEAPON_EYESPY:
				out->x = 43.00f; out->y = 54.00f; out->z = 15.00f;
				break;
			case WEAPON_DOORDECODER:
				out->x = 1.00f; out->y = 0.00f; out->z = 13.00f;
				break;
			case WEAPON_COMMSRIDER:
			case WEAPON_TRACERBUG:
			case WEAPON_TARGETAMPLIFIER:
				out->x = 2.00f; out->y = 0.00f; out->z = 8.00f;
				break;
			case WEAPON_EXPLOSIVES:
				out->x = 0.00f; out->y = 0.00f; out->z = 16.00f;
				break;
			case WEAPON_AUTOSURGEON:
				out->x = 0.00f; out->y = 0.00f; out->z = 5.00f;
				break;
			case WEAPON_HORIZONSCANNER:
				out->x = 2.00f; out->y = 0.00f; out->z = 7.00f;
				break;
			case WEAPON_SUITCASE:
			case WEAPON_DISGUISE40:
			case WEAPON_DISGUISE41:
				out->x = 3.00f; out->y = 7.00f; out->z = 10.00f;
				break;
			case WEAPON_SKEDARBOMB:
				out->x = 5.00f; out->y = 6.00f; out->z = 13.00f;
				break;
			default:
				break;
			}
			return;
		}
		switch (weaponnum) {
		case WEAPON_XRAYSCANNER:
		case WEAPON_IRSCANNER:
		case WEAPON_NIGHTVISION:
			out->x = -2.00f; out->y = -3.00f; out->z = 58.00f;
			break;
		case WEAPON_RTRACKER:
		case WEAPON_PRESIDENTSCANNER:
			out->x = -1.00f; out->y = -1.00f; out->z = -2.00f;
			break;
		case WEAPON_COMBATBOOST:
			out->x = -3.00f; out->y = 0.00f; out->z = -2.00f;
			break;
		case WEAPON_ECMMINE:
			out->x = 7.00f; out->y = 0.00f; out->z = -8.00f;
			break;
		case WEAPON_EYESPY:
			out->x = 14.00f; out->y = 1.00f; out->z = -72.00f;
			break;
		case WEAPON_DATAUPLINK:
			out->x = -5.00f; out->y = 5.00f; out->z = -7.00f;
			break;
		case WEAPON_DOORDECODER:
			out->x = 0.00f; out->y = 0.00f; out->z = -8.00f;
			break;
		case WEAPON_HORIZONSCANNER:
			out->x = 8.00f; out->y = 5.00f; out->z = 0.00f;
			break;
		case WEAPON_AUTOSURGEON:
			out->x = 0.00f; out->y = 0.00f; out->z = 2.00f;
			break;
		case WEAPON_SKEDARBOMB:
			out->x = 8.00f; out->y = 9.00f; out->z = 7.00f;
			break;
		case WEAPON_EXPLOSIVES:
			out->x = 7.00f; out->y = 0.00f; out->z = 1.00f;
			break;
		case WEAPON_DISGUISE40:
		case WEAPON_DISGUISE41:
			out->x = 1.00f; out->y = -15.00f; out->z = 1.00f;
			break;
		default:
			break;
		}
	} else if (slot == VRH_THROW) { // Throwables (Left Shoulder)
		switch (weaponnum) {
		case WEAPON_GRENADE:
			out->x = 3.00f; out->y = -1.00f; out->z = -3.00f;
			break;
		case WEAPON_NBOMB:
			out->x = 3.00f; out->y = -1.00f; out->z = -3.00f;
			break;
		case WEAPON_TIMEDMINE:
		case WEAPON_PROXIMITYMINE:
		case WEAPON_REMOTEMINE:
		case WEAPON_ECMMINE:
			out->x = -5.00f; out->y = 2.00f; out->z = -8.00f;
			break;
		case WEAPON_COMBATKNIFE:
			out->x = -2.00f; out->y = 10.00f; out->z = -4.00f;
			break;
		default:
			break;
		}
	}
}

static void vrHolsterInitTuneOffsets(void)
{
	s32 s, w;
	for (s = 0; s < VRH_NUM_SLOTS; s++) {
		for (w = 0; w < 128; w++) {
			vrHolsterGetDefaultTuneOffset(s, w, &s_HolsterTuneOffsets[s][w]);
			vrHolsterGetDefaultTuneRot(s, w, &s_HolsterTuneRot[s][w]);
		}
	}
	s_TuneOffsetsInit = true;
}

#if 0 // Disabled: holster keyboard tuning (F1-F5) & vr-debug.txt logging
static void vrHolsterAppendLog(const char *filename, const char *line)
{
	FILE *f = fopen(filename, "a");
	if (f) {
		fprintf(f, "%s\n", line);
		fclose(f);
	}
}

static void vrHolsterLogOffset(s32 slot, s32 weaponnum, struct coord off, struct coord rot)
{
	const char *slotNames[VRH_NUM_SLOTS] = {
		"One-Handed 1 (Right Hip)",
		"One-Handed 2 (Left Hip)",
		"Two-Handed (Chest)",
		"Gadgets (Right Shoulder)",
		"Throwables (Left Shoulder)"
	};
	const char *sname = (slot >= 0 && slot < VRH_NUM_SLOTS) ? slotNames[slot] : "Unknown";
	const char *wname = (weaponnum > WEAPON_NONE) ? bgunGetName(weaponnum) : "None";
	char cleanWname[64];
	char logLine[256];
	char hudMsg[128];
	f32 rotXDeg = rot.x * (180.0f / (f32)M_PI);
	f32 rotYDeg = rot.y * (180.0f / (f32)M_PI);
	f32 rotZDeg = rot.z * (180.0f / (f32)M_PI);
	size_t len;

	snprintf(cleanWname, sizeof(cleanWname), "%s", wname);
	len = strlen(cleanWname);
	while (len > 0 && (cleanWname[len - 1] == '\n' || cleanWname[len - 1] == '\r')) {
		cleanWname[--len] = '\0';
	}

	snprintf(logLine, sizeof(logLine), "[HOLSTER_TUNE] Holster: %s (slot %d) | Weapon: %s (id %d) | Offset: X=%.2ff, Y=%.2ff, Z=%.2ff | RotX=%.1f deg | RotY=%.1f deg | RotZ=%.1f deg",
			sname, slot, cleanWname, weaponnum, off.x, off.y, off.z, rotXDeg, rotYDeg, rotZDeg);

	vrHolsterAppendLog("vr-debug.txt", logLine);
	vrHolsterAppendLog("vr_debug.txt", logLine);
	vrHolsterAppendLog("build/vr-debug.txt", logLine);

	if (fabsf(rotXDeg) > 0.01f || fabsf(rotYDeg) > 0.01f || fabsf(rotZDeg) > 0.01f) {
		snprintf(hudMsg, sizeof(hudMsg), "[%s] %s: X=%.1f Y=%.1f Z=%.1f Rx=%.0f Ry=%.0f Rz=%.0f",
				sname, cleanWname, off.x, off.y, off.z, rotXDeg, rotYDeg, rotZDeg);
	} else {
		snprintf(hudMsg, sizeof(hudMsg), "[%s] %s: X=%.1f Y=%.1f Z=%.1f", sname, cleanWname, off.x, off.y, off.z);
	}
	vrHolsterHud(hudMsg);
}

static void vrHolsterKeyboardTune(void)
{
	static u32 s_lastTuneTick = 0;
	static bool s_wasAnyPressed = false;
	static bool s_f1WasPressed = false;
	static bool s_resetWasPressed = false;
	static bool s_f3WasPressed = false;
	static bool s_f4WasPressed = false;
	static bool s_f5WasPressed = false;
	static s32 s_lastLeftHandedPref = -1;
	const Uint8 *keys;
	u32 now;
	bool f1Pressed, resetPressed, f3Pressed, f4Pressed, f5Pressed;
	bool left, right, up, down, zFwd, zBack, rotPlus, rotMinus, any;
	f32 step;
	s32 slot;
	s32 weaponnum;

	if (s_lastLeftHandedPref != (VrLeftHandedPref != 0)) {
		s_lastLeftHandedPref = (VrLeftHandedPref != 0);
		s_TuneOffsetsInit = false;
	}

	if (!s_TuneOffsetsInit) {
		vrHolsterInitTuneOffsets();
	}

	keys = SDL_GetKeyboardState(NULL);
	if (!keys) {
		return;
	}

	// F1: cycle selected holster slot
	f1Pressed = (keys[SDL_SCANCODE_F1] != 0);
	if (f1Pressed && !s_f1WasPressed) {
		s_TuneSelectedSlot = (s_TuneSelectedSlot + 1) % VRH_NUM_SLOTS;
		slot = s_TuneSelectedSlot;
		weaponnum = sState.holster[slot];
		struct coord off = { 0.0f, 0.0f, 0.0f };
		struct coord r = { 0.0f, 0.0f, 0.0f };
		if (weaponnum >= 0 && weaponnum < 128) {
			off = s_HolsterTuneOffsets[slot][weaponnum];
			r = s_HolsterTuneRot[slot][weaponnum];
		}
		vrHolsterLogOffset(slot, weaponnum, off, r);
	}
	s_f1WasPressed = f1Pressed;

	// Reset key: F2 or Backspace (restores permanent default offset and rotation)
	resetPressed = (keys[SDL_SCANCODE_F2] != 0) || (keys[SDL_SCANCODE_BACKSPACE] != 0);
	if (resetPressed && !s_resetWasPressed) {
		slot = s_TuneSelectedSlot;
		weaponnum = sState.holster[slot];
		if (weaponnum >= 0 && weaponnum < 128) {
			vrHolsterGetDefaultTuneOffset(slot, weaponnum, &s_HolsterTuneOffsets[slot][weaponnum]);
			vrHolsterGetDefaultTuneRot(slot, weaponnum, &s_HolsterTuneRot[slot][weaponnum]);
			vrHolsterLogOffset(slot, weaponnum, s_HolsterTuneOffsets[slot][weaponnum], s_HolsterTuneRot[slot][weaponnum]);
		}
	}
	s_resetWasPressed = resetPressed;

	// F3: cycle rotation by +45 deg on local Z
	f3Pressed = (keys[SDL_SCANCODE_F3] != 0);
	if (f3Pressed && !s_f3WasPressed) {
		slot = s_TuneSelectedSlot;
		weaponnum = sState.holster[slot];
		if (weaponnum >= 0 && weaponnum < 128) {
			s_HolsterTuneRot[slot][weaponnum].z += (f32)M_PI * 0.25f;
			if (s_HolsterTuneRot[slot][weaponnum].z >= (f32)M_PI * 1.99f) {
				s_HolsterTuneRot[slot][weaponnum].z -= (f32)M_PI * 2.0f;
			}
			vrHolsterLogOffset(slot, weaponnum, s_HolsterTuneOffsets[slot][weaponnum], s_HolsterTuneRot[slot][weaponnum]);
		}
	}
	s_f3WasPressed = f3Pressed;

	// F4: cycle rotation by +45 deg on local X
	f4Pressed = (keys[SDL_SCANCODE_F4] != 0);
	if (f4Pressed && !s_f4WasPressed) {
		slot = s_TuneSelectedSlot;
		weaponnum = sState.holster[slot];
		if (weaponnum >= 0 && weaponnum < 128) {
			s_HolsterTuneRot[slot][weaponnum].x += (f32)M_PI * 0.25f;
			if (s_HolsterTuneRot[slot][weaponnum].x >= (f32)M_PI * 1.99f) {
				s_HolsterTuneRot[slot][weaponnum].x -= (f32)M_PI * 2.0f;
			}
			vrHolsterLogOffset(slot, weaponnum, s_HolsterTuneOffsets[slot][weaponnum], s_HolsterTuneRot[slot][weaponnum]);
		}
	}
	s_f4WasPressed = f4Pressed;

	// F5: cycle rotation by +45 deg on local Y
	f5Pressed = (keys[SDL_SCANCODE_F5] != 0);
	if (f5Pressed && !s_f5WasPressed) {
		slot = s_TuneSelectedSlot;
		weaponnum = sState.holster[slot];
		if (weaponnum >= 0 && weaponnum < 128) {
			s_HolsterTuneRot[slot][weaponnum].y += (f32)M_PI * 0.25f;
			if (s_HolsterTuneRot[slot][weaponnum].y >= (f32)M_PI * 1.99f) {
				s_HolsterTuneRot[slot][weaponnum].y -= (f32)M_PI * 2.0f;
			}
			vrHolsterLogOffset(slot, weaponnum, s_HolsterTuneOffsets[slot][weaponnum], s_HolsterTuneRot[slot][weaponnum]);
		}
	}
	s_f5WasPressed = f5Pressed;

	// Movement and rotation keys:
	left  = (keys[SDL_SCANCODE_LEFT] != 0);
	right = (keys[SDL_SCANCODE_RIGHT] != 0);
	up    = (keys[SDL_SCANCODE_UP] != 0 && !keys[SDL_SCANCODE_LSHIFT] && !keys[SDL_SCANCODE_RSHIFT]);
	down  = (keys[SDL_SCANCODE_DOWN] != 0 && !keys[SDL_SCANCODE_LSHIFT] && !keys[SDL_SCANCODE_RSHIFT]);
	zFwd  = (keys[SDL_SCANCODE_PAGEUP] != 0) || ((keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]) && keys[SDL_SCANCODE_UP]);
	zBack = (keys[SDL_SCANCODE_PAGEDOWN] != 0) || ((keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]) && keys[SDL_SCANCODE_DOWN]);
	rotPlus  = (keys[SDL_SCANCODE_INSERT] != 0);
	rotMinus = (keys[SDL_SCANCODE_DELETE] != 0);

	any = left || right || up || down || zFwd || zBack || rotPlus || rotMinus;
	if (!any) {
		s_wasAnyPressed = false;
		return;
	}

	now = SDL_GetTicks();
	if (s_wasAnyPressed && (now - s_lastTuneTick) < 70) {
		return;
	}
	s_wasAnyPressed = true;
	s_lastTuneTick = now;

	if (keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT]) {
		step = 0.2f;
	} else if (keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL]) {
		step = 5.0f;
	} else {
		step = 1.0f;
	}

	slot = s_TuneSelectedSlot;
	weaponnum = sState.holster[slot];
	if (weaponnum < 0 || weaponnum >= 128) {
		return;
	}

	if (left)  s_HolsterTuneOffsets[slot][weaponnum].x -= step;
	if (right) s_HolsterTuneOffsets[slot][weaponnum].x += step;
	if (up)    s_HolsterTuneOffsets[slot][weaponnum].y += step;
	if (down)  s_HolsterTuneOffsets[slot][weaponnum].y -= step;
	if (zFwd)  s_HolsterTuneOffsets[slot][weaponnum].z -= step; // -Z = forward
	if (zBack) s_HolsterTuneOffsets[slot][weaponnum].z += step; // +Z = backward

	if (rotPlus || rotMinus) {
		f32 rstep = (keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT]) ? (5.0f * (f32)M_PI / 180.0f) :
		            (keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL]) ? (90.0f * (f32)M_PI / 180.0f) :
		            (15.0f * (f32)M_PI / 180.0f);
		if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]) {
			if (rotPlus)  s_HolsterTuneRot[slot][weaponnum].x += rstep;
			if (rotMinus) s_HolsterTuneRot[slot][weaponnum].x -= rstep;
		} else {
			if (rotPlus)  s_HolsterTuneRot[slot][weaponnum].z += rstep;
			if (rotMinus) s_HolsterTuneRot[slot][weaponnum].z -= rstep;
		}
	}

	vrHolsterLogOffset(slot, weaponnum, s_HolsterTuneOffsets[slot][weaponnum], s_HolsterTuneRot[slot][weaponnum]);
}
#endif // 0

void vrHolsterRender(Gfx **gdlptr)
{
	struct player *player;
	f32 bg_scale;
	f32 yaw;
	f32 qbody_w, qbody_y;
	f32 qh_w, qh_x, qh_y, qh_z;
	f32 q_torso[4];
	Mtxf mtxTorso;
	u32 colour;
	s32 slot;

	if (!vrHolsterActive()) {
		return;
	}

	{
		static s32 s_lastLeftHandedPref = -1;
		if (s_lastLeftHandedPref != (VrLeftHandedPref != 0)) {
			s_lastLeftHandedPref = (VrLeftHandedPref != 0);
			s_TuneOffsetsInit = false;
		}
		if (!s_TuneOffsetsInit) {
			vrHolsterInitTuneOffsets();
		}
	}
	// vrHolsterKeyboardTune(); // Disabled: holster keyboard tuning (F1-F5) & vr-debug.txt logging

	player = g_Vars.currentplayer;
	if (player == NULL || player->visionmode == VISIONMODE_XRAY || player->cameramode != CAMERAMODE_DEFAULT) {
		return;
	}

	bg_scale = bgGetScaleBg2Gfx();
	if (bg_scale <= 0.0001f) {
		bg_scale = 1.0f;
	}

	// Compute torso orientation in OpenXR view space:
	// q_torso = qheadinv * qbody
	yaw = vrGetBodyYaw();
	qbody_w = cosf(yaw * 0.5f);
	qbody_y = sinf(yaw * 0.5f);

	qh_w =  gRawHeadQ.w;
	qh_x = -gRawHeadQ.x;
	qh_y = -gRawHeadQ.y;
	qh_z = -gRawHeadQ.z;

	q_torso[0] = qh_w * qbody_w - qh_y * qbody_y; // w
	q_torso[1] = qh_x * qbody_w - qh_z * qbody_y; // x
	q_torso[2] = qh_y * qbody_w + qh_w * qbody_y; // y
	q_torso[3] = qh_z * qbody_w + qh_x * qbody_y; // z

	quaternionToMtx(q_torso, &mtxTorso);

	colour = (player->gunshadecol[0] << 24) |
	         (player->gunshadecol[1] << 16) |
	         (player->gunshadecol[2] << 8)  |
	         (player->gunshadecol[3]);

	for (slot = 0; slot < VRH_NUM_SLOTS; slot++) {
		s32 weaponnum = sState.holster[slot];
		s32 zone;
		u16 fileid;
		struct modeldef *def;
		f32 bodyPos[3];
		struct coord rot;
		Mtxf mtxLocal, rootMtx;
		f32 totalScale;
		s32 nummatrices;
		Mtxf *matrices;
		struct modelrenderdata renderdata = { NULL, true, MODELRENDERFLAG_OPA };

		if (weaponnum <= WEAPON_NONE) {
			continue;
		}

		// Don't render if either hand is holding the item from this slot
		if (sState.held[VRH_L] == slot || sState.held[VRH_R] == slot) {
			continue;
		}

		zone = vrHolsterSlotZone(slot);
		if (zone <= VRH_ZONE_NONE || zone >= VRH_NUM_ZONES) {
			continue;
		}

		// Shoulder holsters (left and right) only display gadgets or throwables; never one-handed or two-handed guns
		if (zone == VRH_ZONE_SHOULDER || zone == VRH_ZONE_LSHOULDER) {
			if (slot != VRH_POUCH && slot != VRH_THROW) {
				continue;
			}
		}

		{
			s32 spot = vrHolsterZoneSpot(zone);
			if (spot >= 0 && !vrHolsterSpotShowModelGet(spot)) {
				continue;
			}
		}

		fileid = vrHolsterGetFileIdOfWeapon(weaponnum);
		if (fileid == 0) {
			continue;
		}

		def = NULL;
		if (weaponnum >= 0 && weaponnum < (s32)ARRAYCOUNT(sCachedModeldefs)) {
			def = sCachedModeldefs[weaponnum];
		}
		if (def == NULL) {
			extern s32 g_VrGunLoadWeaponnum;
			g_VrGunLoadWeaponnum = weaponnum;
			g_LoadType = LOADTYPE_GUN;
			def = modeldefLoadToNew(fileid);
			g_VrGunLoadWeaponnum = -1;
			g_LoadType = LOADTYPE_NONE;
			if (def != NULL) {
				if (def->rwdatalen <= 0) {
					modelAllocateRwData(def);
				}
				if (weaponnum >= 0 && weaponnum < (s32)ARRAYCOUNT(sCachedModeldefs)) {
					sCachedModeldefs[weaponnum] = def;
				}
			}
		}
		if (def == NULL) {
			continue;
		}

		if (def->rwdatalen <= 0) {
			modelAllocateRwData(def);
		}

		bool isChr = (def->rootnode != NULL && (def->rootnode->type & 0xff) == MODELNODETYPE_CHRINFO);

		// Update or initialize cached model if weapon or file changed
		if (sHolsterModels[slot].weaponnum != weaponnum || sHolsterModels[slot].fileid != fileid
				|| sHolsterModels[slot].model.definition != def) {
			s32 rwdatalen = def->rwdatalen > 256 ? def->rwdatalen : 256;
			if (sHolsterModels[slot].rwdatas != NULL && sHolsterModels[slot].rwdatalen < rwdatalen) {
				free(sHolsterModels[slot].rwdatas);
				sHolsterModels[slot].rwdatas = NULL;
			}
			if (sHolsterModels[slot].rwdatas == NULL) {
				sHolsterModels[slot].rwdatas = (u32 *) malloc(rwdatalen * sizeof(u32));
				sHolsterModels[slot].rwdatalen = rwdatalen;
			}
			modelInit(&sHolsterModels[slot].model, def, sHolsterModels[slot].rwdatas, true);
			sHolsterModels[slot].weaponnum = weaponnum;
			sHolsterModels[slot].fileid = fileid;

			if (!isChr && def->numparts > 0) {
				struct weapon *wep = weaponFindById(weaponnum);
				if (wep != NULL && wep->partvisibility != NULL) {
					struct modelpartvisibility *ptr = wep->partvisibility;
					while (ptr->part != 255) {
						struct modelnode *node = modelGetPart(def, ptr->part);
						if (node != NULL) {
							union modelrwdata *rwdata = modelGetNodeRwData(&sHolsterModels[slot].model, node);
							if (rwdata != NULL) {
								rwdata->toggle.visible = ptr->visible;
							}
						}
						ptr++;
					}
				}

				// Explicitly ensure muzzle flashes are suppressed
				s32 p;
				for (p = MODELPART_GUN_MUZZLEFLASH1; p <= MODELPART_GUN_MUZZLEFLASH3; p++) {
					struct modelnode *flash = modelGetPart(def, p);
					if (flash != NULL) {
						union modelrwdata *rw = modelGetNodeRwData(&sHolsterModels[slot].model, flash);
						if (rw != NULL) {
							rw->toggle.visible = false;
						}
					}
				}
				struct modelnode *flash2 = modelGetPart(def, MODELPART_CHRGUN_GUNFIRE);
				if (flash2 != NULL) {
					union modelrwdata *rw = modelGetNodeRwData(&sHolsterModels[slot].model, flash2);
					if (rw != NULL) {
						rw->chrgunfire.visible = false;
					}
				}

				// Suppress Mauler second magazine and Rocket Launcher rocket
				if (weaponnum == WEAPON_MAULER) {
					struct modelnode *mag2 = modelGetPart(def, MODELPART_MAULER_MAGAZINE2);
					if (mag2 != NULL) {
						union modelrwdata *rw = modelGetNodeRwData(&sHolsterModels[slot].model, mag2);
						if (rw != NULL) {
							rw->toggle.visible = false;
						}
					}
				} else if (weaponnum == WEAPON_ROCKETLAUNCHER) {
					struct modelnode *rocket = modelGetPart(def, MODELPART_ROCKETLAUNCHER_ROCKET);
					if (rocket != NULL) {
						union modelrwdata *rw = modelGetNodeRwData(&sHolsterModels[slot].model, rocket);
						if (rw != NULL) {
							rw->toggle.visible = false;
						}
					}
				} else if (slot == VRH_POUCH && weaponnum == WEAPON_REMOTEMINE) {
					// In the gadgets holster (G5 Building Detonator), show only the detonator, not the mine
					struct modelnode *mine = modelGetPart(def, MODELPART_REMOTEMINE_MINE);
					if (mine != NULL) {
						union modelrwdata *rw = modelGetNodeRwData(&sHolsterModels[slot].model, mine);
						if (rw != NULL) {
							rw->toggle.visible = false;
						}
					}
					struct modelnode *det = modelGetPart(def, MODELPART_REMOTEMINE_DETONATOR);
					if (det != NULL) {
						union modelrwdata *rw = modelGetNodeRwData(&sHolsterModels[slot].model, det);
						if (rw != NULL) {
							rw->toggle.visible = true;
						}
					}
				}
			}
		}

		// Position: get holster zone location in view space
		{
			f32 visStart[3] = {
				sHolsterVisualStarts[zone - 1][0],
				sHolsterVisualStarts[zone - 1][1],
				sHolsterVisualStarts[zone - 1][2],
			};

			if (zone == VRH_ZONE_CHEST) {
				visStart[2] -= VrHolsterChestZ;
			} else if (zone == VRH_ZONE_SHOULDER || zone == VRH_ZONE_LSHOULDER) {
				visStart[2] -= VrHolsterShouldersZ;
			} else if (zone == VRH_ZONE_HIP || zone == VRH_ZONE_RHIP) {
				visStart[1] += VrHolsterHipsY;
			}

			vrBodyPoint(visStart, bodyPos);
		}
		bodyPos[0] *= bg_scale;
		bodyPos[1] *= bg_scale;
		bodyPos[2] *= bg_scale;

		// Orientation: zone-specific rotation in torso frame
		rot.x = 0.0f;
		rot.y = 0.0f;
		rot.z = 0.0f;

		if (zone == VRH_ZONE_HIP || zone == VRH_ZONE_RHIP) {
			// Hip holster: barrel points down (-Y), grip points back (+Z) and slightly outward
			bool isRightHip = (VrLeftHandedPref == 0) ? (zone == VRH_ZONE_RHIP) : (zone == VRH_ZONE_HIP);
			rot.x = (f32)M_PI * 0.5f;
			if (!isRightHip) {
				rot.y = (f32)M_PI - 0.20f;
				rot.z = -0.15f;
			} else {
				rot.y = (f32)M_PI + 0.20f;
				rot.z = 0.15f;
			}
		} else if (zone == VRH_ZONE_SHOULDER || zone == VRH_ZONE_LSHOULDER) {
			// Shoulder holster: takes previous chest holster orientation (flat against body, facing forward)
			rot.x = 0.0f;
			rot.y = (f32)M_PI;
			rot.z = 0.0f;
		} else if (zone == VRH_ZONE_CHEST) {
			// Chest holster: diagonal across the torso (slung like a rifle in bandolier)
			// Gadgets (VRH_POUCH) keep the exact same orientation in both right- and left-handed modes.
			rot.x = 0.0f;
			if (VrLeftHandedPref != 0 && slot != VRH_POUCH) {
				rot.y = (f32)M_PI * 0.5f + 0.10f;
				rot.z = -(f32)M_PI * 0.25f;
			} else {
				rot.y = (f32)M_PI * 1.5f - 0.10f;
				rot.z = (f32)M_PI * 0.25f;
			}
		}

		mtx4LoadRotation(&rot, &mtxLocal);

		// If weapon has a local rotation (e.g. roll around local Z or pitch around local X):
		if (weaponnum >= 0 && weaponnum < 128) {
			struct coord tuneRot = s_HolsterTuneRot[slot][weaponnum];
			if (zone == VRH_ZONE_CHEST && VrLeftHandedPref != 0 && slot == VRH_GUN3) {
				tuneRot.z = -tuneRot.z;
			}
			if (tuneRot.x != 0.0f || tuneRot.y != 0.0f || tuneRot.z != 0.0f) {
				Mtxf mtxRot, mtxRotLocal;
				mtx4LoadRotation(&tuneRot, &mtxRot);
				mtx00015be4(&mtxLocal, &mtxRot, &mtxRotLocal);
				mtxLocal = mtxRotLocal;
			}
		}

		// Combine torso orientation with local holster orientation:
		// rootMtx = mtxTorso * mtxLocal
		mtx00015be4(&mtxTorso, &mtxLocal, &rootMtx);

		// Apply grip offset BEFORE scaling rootMtx so the displacement is physically in cm
		struct coord gripOff;
		vrHolsterGetWeaponGripOffset(weaponnum, &gripOff);

		bodyPos[0] -= (gripOff.x * rootMtx.m[0][0] + gripOff.y * rootMtx.m[1][0] + gripOff.z * rootMtx.m[2][0]) * bg_scale;
		bodyPos[1] -= (gripOff.x * rootMtx.m[0][1] + gripOff.y * rootMtx.m[1][1] + gripOff.z * rootMtx.m[2][1]) * bg_scale;
		bodyPos[2] -= (gripOff.x * rootMtx.m[0][2] + gripOff.y * rootMtx.m[1][2] + gripOff.z * rootMtx.m[2][2]) * bg_scale;

		// Apply manual tuning offset (in torso coordinates: X=left/right, Y=up/down, Z=fwd/back)
		if (weaponnum >= 0 && weaponnum < 128) {
			struct coord tune = s_HolsterTuneOffsets[slot][weaponnum];
			if (zone == VRH_ZONE_CHEST && slot != VRH_POUCH && VrLeftHandedPref != 0) {
				tune.x = -tune.x;
			}
			if (tune.x != 0.0f || tune.y != 0.0f || tune.z != 0.0f) {
				bodyPos[0] += (tune.x * mtxTorso.m[0][0] + tune.y * mtxTorso.m[1][0] + tune.z * mtxTorso.m[2][0]) * bg_scale;
				bodyPos[1] += (tune.x * mtxTorso.m[0][1] + tune.y * mtxTorso.m[1][1] + tune.z * mtxTorso.m[2][1]) * bg_scale;
				bodyPos[2] += (tune.x * mtxTorso.m[0][2] + tune.y * mtxTorso.m[1][2] + tune.z * mtxTorso.m[2][2]) * bg_scale;
			}
		}

		// Scale the model: high-poly viewmodel standard 1:1 scale is 0.10f * bg_scale
		totalScale = 0.10000001f * bg_scale;

		// Gadgets scale adjustments
		if (weaponnum == WEAPON_NIGHTVISION || weaponnum == WEAPON_XRAYSCANNER) {
			totalScale *= 4.5f; // 10x bigger
		} else if (weaponnum == WEAPON_IRSCANNER || weaponnum == WEAPON_EXPLOSIVES || weaponnum == WEAPON_SKEDARBOMB || weaponnum == WEAPON_AUTOSURGEON ) {
			totalScale *= 0.5f; // 50% smaller
		} else if (weaponnum == WEAPON_SUITCASE || weaponnum == WEAPON_DISGUISE40 || weaponnum == WEAPON_DISGUISE41 ) {
			totalScale *= 0.7f; // 30% smaller
		} else if (weaponnum == WEAPON_RTRACKER || weaponnum == WEAPON_PRESIDENTSCANNER) {
			totalScale *= 1.5f; // 50% bigger
		} else if (weaponnum == WEAPON_COMBATBOOST) {
			totalScale *= 10.0f; // 10x bigger
		}

		mtx00015f04(totalScale, &rootMtx);

		// Set translation in view space
		rootMtx.m[3][0] = bodyPos[0];
		rootMtx.m[3][1] = bodyPos[1];
		rootMtx.m[3][2] = bodyPos[2];

		if (slot == VRH_POUCH && weaponnum == WEAPON_REMOTEMINE) {
			// Center the detonator box (2.0, 28.4, 15.5) on the holster anchor
			for (s32 j = 0; j < 3; j++) {
				rootMtx.m[3][j] -= (2.0f * rootMtx.m[0][j] + 28.4f * rootMtx.m[1][j] + 15.5f * rootMtx.m[2][j]);
			}
		}

		nummatrices = def->nummatrices > 0 ? def->nummatrices : 1;
		matrices = (Mtxf *) gfxAllocate(nummatrices * sizeof(Mtxf));
		if (matrices == NULL) {
			continue;
		}

		sHolsterModels[slot].model.matrices = matrices;
		for (s32 m = 0; m < nummatrices; m++) {
			mtx4Copy(&rootMtx, &matrices[m]);
		}

		renderdata.flags = MODELRENDERFLAG_OPA | MODELRENDERFLAG_XLU;
		renderdata.gdl = *gdlptr;
		renderdata.unk00 = &rootMtx;
		renderdata.unk10 = matrices;
		renderdata.zbufferenabled = 1;
		renderdata.unk30 = 4;
		renderdata.cullmode = CULLMODE_NONE;
		renderdata.envcolour = colour;

		gSPClearGeometryMode(renderdata.gdl++, G_CULL_BOTH);

		if (!isChr) {
			modelUpdateRelations(&sHolsterModels[slot].model);
			var8005efd8_2 = true;
			var8005efb0_2 = true;
			modelSetMatrices(&renderdata, &sHolsterModels[slot].model);
			var8005efd8_2 = false;
			var8005efb0_2 = false;
			renderdata.unk10 = matrices;

			if (slot == VRH_POUCH && weaponnum == WEAPON_REMOTEMINE && nummatrices >= 37) {
				// Place the detonator matrices (34..36) at rootMtx with their rest offsets
				static const f32 detOffsets[3][3] = {
					{ 0.0f, 0.0f, 0.0f },
					{ 0.0f, 67.78f, -2.64f },
					{ -228.25f, 56.85f, -12.94f },
				};
				for (s32 d = 0; d < 3; d++) {
					Mtxf *dm = &matrices[34 + d];
					mtx4Copy(&rootMtx, dm);
					for (s32 j = 0; j < 3; j++) {
						dm->m[3][j] += detOffsets[d][0] * rootMtx.m[0][j]
						             + detOffsets[d][1] * rootMtx.m[1][j]
						             + detOffsets[d][2] * rootMtx.m[2][j];
					}
				}
			}

			// Ensure matrices are valid and do not trigger VR hide (m[0][3] > 1.5f)
			for (s32 m = 0; m < nummatrices; m++) {
				matrices[m].m[0][3] = 0.0f;
				if (isnan(matrices[m].m[3][0]) || isnan(matrices[m].m[3][1]) || isnan(matrices[m].m[3][2]) ||
				    isinf(matrices[m].m[3][0]) || isinf(matrices[m].m[3][1]) || isinf(matrices[m].m[3][2])) {
					mtx4Copy(&rootMtx, &matrices[m]);
				}
			}
		}

		// Temporarily set fixed-point matrix scale to 1.0 (like bgunRender) so mtxF2LBulk
		// does not apply bg_scale a second time on top of bodyPos and totalScale.
		mtx00016760();
		modelRender(&renderdata, &sHolsterModels[slot].model);
		mtxF2LBulk(matrices, nummatrices);
		mtx00016784();

		*gdlptr = renderdata.gdl;
	}
}
