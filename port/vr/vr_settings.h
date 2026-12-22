
#define VR_INI_PATH "pd-vr.ini"
extern bool VrManualReloading;
extern bool VrHolsterSpotShowModel[5];
extern bool VrlaserDotForALL;
extern bool inputRumbleSupported(int playernum);
extern int g_ExtMenuPlayer;
extern float XrFov;
extern float VrStereoCrosshair;
#define HUD_STEREO_DEPTH_MIN 0.0f
#define HUD_STEREO_DEPTH_MAX 4.0f
extern bool VrSeatedMode;
extern bool VrMotionThrowing;
extern bool VrWeaponRecoil;
#define WORLDSCALE_MIN    0.50f
#define WORLDSCALE_MAX    1.50f
extern float VrSetWorldScale;
// Top walking speed as a fraction of the original's, for players who want slower
// movement; full stick deflection reaches this
#define WALKSPEED_MIN     0.25f
#define WALKSPEED_MAX     1.00f
extern float VrWalkSpeed;
extern int VrPauseHub;

// Your standing EYE height in cm -- where your eyes are off the floor, roughly
// 13 cm below the top of your head, not your stature. That is what the headset
// reports and what the game's own vv_eyeheight means. It is the reference
// physical crouching is measured against, and in character-height mode it maps
// your stand onto the character's stand.
#define PLAYERHEIGHT_MIN  130.0f
#define PLAYERHEIGHT_MAX  200.0f
extern float VrPlayerHeight;

// false: your real height carries into the game -- your eyes sit where your own
// eyes are whatever body you are wearing. true: you take the height of the
// character you are playing, so Elvis is short and Mr Blonde towers.
extern bool VrMatchCharacterHeight;
extern float VrUseSnapTurn;
extern int VrStickTurn;         // 0: the stick does not turn the player (smooth or snap); the headset still does
extern bool VrTwoHandAim;       // two-handed weapons aim along the line between both controllers
extern bool VrPistolTwoHandGrip; // off-hand support grip on pistols; on by default
extern bool VrWorldGrip;         // grip a wall or moving object and pull; on by default
extern int VrStickClickToCrouch;
#define VR_ACTIVATE_GRIP     0
#define VR_ACTIVATE_A_BUTTON 1
#define VR_ACTIVATE_B_BUTTON 2
extern int VrActivateButton;
extern int VrLeftHandedPref;    // the user's saved left-handed setting
// The holster layout (vr_holster.c): the slot at each body zone, in the order off-hand hip,
// gun-hand shoulder, chest, gun-hand hip, off-hand shoulder; slots 0-2 guns 1-3, 3 gadgets,
// 4 throwables. Relative to the gun hand, so the left-handed setting mirrors it.
#define HOLSTER_LAYOUT_SPOTS 5
extern int VrHolsterLayout[HOLSTER_LAYOUT_SPOTS];
#define HOLSTER_ADJ_MIN (-10.0f)
#define HOLSTER_ADJ_MAX (10.0f)
#define HOLSTER_ADJ_STEP (1.0f)
extern float VrHolsterChestZ;
extern float VrHolsterShouldersZ;
extern float VrHolsterHipsY;
extern int VrLeftHandedMode;    // runtime gun side: follows the pref, holsters flip it per draw
extern int VrSwapJoysticks;
extern int VrHideArms;

extern float VrHudDistance;
#define HUD_DISTANCE_MIN 0.30f
#define HUD_DISTANCE_MAX 2.0f

// VR hand/gun placement. Defined in bondgun.c. These are the only values still worth varying per
// player -- everything else about the placement is measured and baked. There is deliberately no
// menu UI for them; they live in pd-vr.ini and vrSettingsSave() documents each one.
extern float VrGunOffX;         // grip fit trim in the controller frame, game units
extern float VrGunOffY;
extern float VrGunOffZ;
extern float VrArmElbowTuck;    // 0..1, how much of the solved elbow the forearm takes (0: the animation's)
extern float VrArmBodyFollow;   // how fast the smoothed torso yaw chases the head (spin comfort)
extern int   VrFistClench;      // close the off-hand while the left grip is squeezed
extern float VrFistClenchAmt;   // runtime 0..1 clench amount (not persisted)
