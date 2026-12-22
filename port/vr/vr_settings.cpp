#include <stdio.h>
#include <string.h>

#include "vr_settings.h"

// Real signatures from port/include/input.h (s32 cidx, f32 val).
extern "C" float inputRumbleGetStrength(int cidx);
extern "C" void inputRumbleSetStrength(int cidx, float val);

#define FS_MAXPATH 256
extern char g_ActiveExtTexPack[FS_MAXPATH];
extern "C" void extTexSetPack(const char *newPackName);
extern "C" void videoSetExternalTextures(bool enable);

extern "C" void vrSettingsSave(void)
{
    FILE *f = fopen(VR_INI_PATH, "w");
    if (!f) return;

    fprintf(f, "[VR]\n");
    fprintf(f, "ManualReloading=%d\n", VrManualReloading ? 1 : 0);
    fprintf(f, "LaserDotForAll=%d\n", VrlaserDotForALL ? 1 : 0);
    fprintf(f, "SeatedMode=%d\n", VrSeatedMode ? 1 : 0);
    fprintf(f, "MotionThrowing=%d\n", VrMotionThrowing ? 1 : 0);
    fprintf(f, "Vibration=%.4f\n", inputRumbleGetStrength(0));
    fprintf(f, "StereoCrosshair=%.4f\n", VrStereoCrosshair);
    fprintf(f, "HudDistance=%.4f\n", VrHudDistance);
    fprintf(f, "WeaponRecoil=%d\n", VrWeaponRecoil ? 1 : 0);
    fprintf(f, "WorldScale=%.4f\n", VrSetWorldScale);
    fprintf(f, "WalkSpeed=%.4f\n", VrWalkSpeed);
    fprintf(f, "PauseHub=%d\n", VrPauseHub ? 1 : 0);
    fprintf(f, "StickClickToCrouch=%d\n", VrStickClickToCrouch ? 1 : 0);
    fprintf(f, "ActivateButton=%d\n", VrActivateButton);
    fprintf(f, "StickTurn=%d\n", VrStickTurn ? 1 : 0);
    fprintf(f, "SnapTurn=%.1f\n", VrUseSnapTurn);
    fprintf(f, "TwoHandedAiming=%d\n", VrTwoHandAim ? 1 : 0);
    fprintf(f, "PistolTwoHandGrip=%d\n", VrPistolTwoHandGrip ? 1 : 0);
    fprintf(f, "WorldGrip=%d\n", VrWorldGrip ? 1 : 0);
    fprintf(f, "LeftHandedMode=%d\n", VrLeftHandedPref ? 1 : 0);
    fprintf(f, "SwapJoysticks=%d\n", VrSwapJoysticks ? 1 : 0);
    fprintf(f, "HideArms=%d\n", VrHideArms ? 1 : 0);
    fprintf(f, "ActiveTexturePack=%s\n", g_ActiveExtTexPack);
    fprintf(f, "; Your standing EYE height in cm -- where your eyes are off the floor, which is\n");
    fprintf(f, "; what the headset reports, roughly 13 cm below the top of your head. Set it from\n");
    fprintf(f, "; the live reading beside the menu slider rather than from your stature.\n");
    fprintf(f, "PlayerHeight=%.1f\n", VrPlayerHeight);
    fprintf(f, "; 1 = stand at the height of the character you are playing instead of your own,\n");
    fprintf(f, "; so Elvis is short and Mr Blonde towers. 0 = you are your own height throughout.\n");
    fprintf(f, "MatchCharacterHeight=%d\n", VrMatchCharacterHeight ? 1 : 0);
    fprintf(f, "; What each holster holds (the Holster Layout page): off-hand hip, gun-hand shoulder,\n");
    fprintf(f, "; chest, gun-hand hip, off-hand shoulder; 0 = one-handed 1, 1 = one-handed 2, 2 = two-handed, 3 = gadgets, 4 = throwables.\n");
    fprintf(f, "HolsterLayout=%d,%d,%d,%d,%d\n", VrHolsterLayout[0], VrHolsterLayout[1], VrHolsterLayout[2],
            VrHolsterLayout[3], VrHolsterLayout[4]);
    fprintf(f, "HolsterShow3DModels=%d,%d,%d,%d,%d\n",
            VrHolsterSpotShowModel[0] ? 1 : 0,
            VrHolsterSpotShowModel[1] ? 1 : 0,
            VrHolsterSpotShowModel[2] ? 1 : 0,
            VrHolsterSpotShowModel[3] ? 1 : 0,
            VrHolsterSpotShowModel[4] ? 1 : 0);
    fprintf(f, "HolsterChestZ=%.1f\n", VrHolsterChestZ);
    fprintf(f, "HolsterShouldersZ=%.1f\n", VrHolsterShouldersZ);
    fprintf(f, "HolsterHipsY=%.1f\n", VrHolsterHipsY);

    // --- VR hand placement (no menu UI; edit here) --------------------------------------------
    fprintf(f, "\n");
    fprintf(f, "; Where the gun sits in your hand, in the CONTROLLER's own frame (game units,\n");
    fprintf(f, "; roughly cm). Adjust if the model's trigger finger does not land on your real\n");
    fprintf(f, "; one. X = right, Y = up, Z = forward along the barrel. Everything else about the\n");
    fprintf(f, "; placement is measured and baked in; these vary with hand size and grip style.\n");
    fprintf(f, "GunOffX=%.4f\n", VrGunOffX);
    fprintf(f, "GunOffY=%.4f\n", VrGunOffY);
    fprintf(f, "GunOffZ=%.4f\n", VrGunOffZ);
    fprintf(f, "\n");
    fprintf(f, "; 0..1. How tightly the elbows are pulled in toward your body. 0 leaves them at the\n");
    fprintf(f, "; animation's rest pose (they splay outward), 1 pins them hard against the torso.\n");
    fprintf(f, "ArmElbowTuck=%.4f\n", VrArmElbowTuck);
    fprintf(f, "\n");
    fprintf(f, "; How fast the virtual torso turns to follow your head, per tick. The elbow anchor\n");
    fprintf(f, "; is held steady relative to that torso, so this trades two things off: too LOW and\n");
    fprintf(f, "; the elbows lag behind when you physically turn your whole body; too HIGH and they\n");
    fprintf(f, "; drift when you merely glance around. ~0.02 suits most people.\n");
    fprintf(f, "ArmBodyFollow=%.4f\n", VrArmBodyFollow);
    fprintf(f, "\n");
    fprintf(f, "; 1 = the empty off-hand closes into a fist while you squeeze the left grip,\n");
    fprintf(f, "; 0 = it stays open. Single-handed weapons only, since on two-handers that grip\n");
    fprintf(f, "; already means 'take the two-handed hold'.\n");
    fprintf(f, "FistClench=%d\n", VrFistClench);
    fclose(f);
}

extern "C" void vrSettingsLoad(void)
{
    FILE *f = fopen(VR_INI_PATH, "r");
    if (!f) return;

    char line[128];
    char key[64];
    float fval;
    int ival;
    char sval[256];
    int layout[HOLSTER_LAYOUT_SPOTS];

    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '[' || line[0] == '\n' || line[0] == ';' || line[0] == '#') continue;

        // Unknown keys fall through every branch and are ignored, such as the old "Holsters"
        // key: holsters now follow ManualReloading.
        // 0. The holster layout: five slots, each 0-4 once; anything else keeps the default
        // (the integer branch below would take its first number alone).
        if (strncmp(line, "HolsterLayout=", 14) == 0) {
            int seen = 0;
            bool ok = sscanf(line + 14, "%d,%d,%d,%d,%d", &layout[0], &layout[1], &layout[2],
                    &layout[3], &layout[4]) == HOLSTER_LAYOUT_SPOTS;

            for (int i = 0; ok && i < HOLSTER_LAYOUT_SPOTS; i++) {
                ok = layout[i] >= 0 && layout[i] < HOLSTER_LAYOUT_SPOTS && (seen & (1 << layout[i])) == 0;
                seen |= ok ? 1 << layout[i] : 0;
            }

            if (ok) memcpy(VrHolsterLayout, layout, sizeof(layout));
        }
        // Snap turn is stored as SnapTurn=45.0. A value with no decimal point used to
        // match the integer branch below, which has no SnapTurn key, and the float
        // branch never ran. Accept either form, and the older UseSnapTurn key.
        else if (strncmp(line, "SnapTurn=", 9) == 0 || strncmp(line, "UseSnapTurn=", 12) == 0) {
            const char *raw = strchr(line, '=');
            if (raw != NULL && sscanf(raw + 1, "%f", &fval) == 1) {
                if (fval < 0.0f) fval = 0.0f;
                if (fval > 90.0f) fval = 90.0f;
                VrUseSnapTurn = fval;
            }
        }
        else if (strncmp(line, "HolsterShow3DModels=", 20) == 0) {
            int show[5];
            if (sscanf(line + 20, "%d,%d,%d,%d,%d", &show[0], &show[1], &show[2], &show[3], &show[4]) == 5) {
                for (int i = 0; i < 5; i++) {
                    VrHolsterSpotShowModel[i] = show[i] != 0;
                }
            }
        }
        // 1. Is it an integer (%d)? A decimal value is not: %d alone takes "0.5000" as 0 and the
        // float branch below never saw it, so every decimal setting (Walk Speed, World Scale, eye
        // height, HUD distance, snap turn, vibration, the grip trims) was dropped on load.
        else if (strchr(line, '.') == NULL && sscanf(line, "%63[^=]=%d", key, &ival) == 2) {
            if (strcmp(key, "ManualReloading") == 0) VrManualReloading = ival != 0;
            else if (strcmp(key, "LaserDotForAll") == 0) VrlaserDotForALL = ival != 0;
            else if (strcmp(key, "SeatedMode") == 0) VrSeatedMode = ival != 0;
            else if (strcmp(key, "MotionThrowing") == 0) VrMotionThrowing = ival != 0;
            else if (strcmp(key, "WeaponRecoil") == 0) VrWeaponRecoil = (ival != 0);
            else if (strcmp(key, "StickClickToCrouch") == 0) VrStickClickToCrouch = (ival != 0);
            else if (strcmp(key, "ActivateButton") == 0) {
                if (ival < VR_ACTIVATE_GRIP || ival > VR_ACTIVATE_B_BUTTON) ival = VR_ACTIVATE_B_BUTTON;
                VrActivateButton = ival;
            }
            else if (strcmp(key, "PauseHub") == 0) VrPauseHub = (ival != 0);
            else if (strcmp(key, "StickTurn") == 0) VrStickTurn = (ival != 0);
            else if (strcmp(key, "TwoHandedAiming") == 0) VrTwoHandAim = (ival != 0);
            else if (strcmp(key, "PistolTwoHandGrip") == 0) VrPistolTwoHandGrip = (ival != 0);
            else if (strcmp(key, "WorldGrip") == 0) VrWorldGrip = (ival != 0);
            else if (strcmp(key, "LeftHandedMode") == 0) VrLeftHandedMode = VrLeftHandedPref = (ival != 0);
            else if (strcmp(key, "SwapJoysticks") == 0) VrSwapJoysticks = (ival != 0);
            else if (strcmp(key, "HideArms") == 0) VrHideArms = (ival != 0);
            else if (strcmp(key, "MatchCharacterHeight") == 0) VrMatchCharacterHeight = (ival != 0);
            else if (strcmp(key, "FistClench") == 0) VrFistClench = ival;
        }
            // 2. OTHERWISE, is it a floating-point number (%f)?
        else if (sscanf(line, "%63[^=]=%f", key, &fval) == 2) {
            if (strcmp(key, "Vibration") == 0) {
                if (fval < 0.f) fval = 0.f;
                if (fval > 1.f) fval = 1.f;
                inputRumbleSetStrength(0, fval);
            }
            else if (strcmp(key, "StereoCrosshair") == 0) {
                if (fval < HUD_STEREO_DEPTH_MIN) fval = HUD_STEREO_DEPTH_MIN;
                if (fval > HUD_STEREO_DEPTH_MAX) fval = HUD_STEREO_DEPTH_MAX;
                VrStereoCrosshair = fval;
            }
            else if (strcmp(key, "HudDistance") == 0) {
                if (fval < HUD_DISTANCE_MIN) fval = HUD_DISTANCE_MIN;
                if (fval > HUD_DISTANCE_MAX) fval = HUD_DISTANCE_MAX;
                VrHudDistance = fval;
            }
            else if (strcmp(key, "WorldScale") == 0) {
                if (fval < WORLDSCALE_MIN) fval = WORLDSCALE_MIN;
                if (fval > WORLDSCALE_MAX) fval = WORLDSCALE_MAX;
                VrSetWorldScale = fval;
            }
            else if (strcmp(key, "WalkSpeed") == 0) {
                if (fval < WALKSPEED_MIN) fval = WALKSPEED_MIN;
                if (fval > WALKSPEED_MAX) fval = WALKSPEED_MAX;
                VrWalkSpeed = fval;
            }
            else if (strcmp(key, "PlayerHeight") == 0) {
                if (fval < PLAYERHEIGHT_MIN) fval = PLAYERHEIGHT_MIN;
                if (fval > PLAYERHEIGHT_MAX) fval = PLAYERHEIGHT_MAX;
                VrPlayerHeight = fval;
            }
            else if (strcmp(key, "SnapTurn") == 0) {
                if (fval < 0.0f) fval = 0.0f;
                if (fval > 90.0f) fval = 90.0f;
                VrUseSnapTurn = fval;
            }
            else if (strcmp(key, "ArmElbowTuck") == 0) VrArmElbowTuck = fval;
            else if (strcmp(key, "ArmBodyFollow") == 0) VrArmBodyFollow = fval;
            else if (strcmp(key, "HolsterChestZ") == 0) {
                if (fval < HOLSTER_ADJ_MIN) fval = HOLSTER_ADJ_MIN;
                if (fval > HOLSTER_ADJ_MAX) fval = HOLSTER_ADJ_MAX;
                VrHolsterChestZ = fval;
            }
            else if (strcmp(key, "HolsterShouldersZ") == 0) {
                if (fval < HOLSTER_ADJ_MIN) fval = HOLSTER_ADJ_MIN;
                if (fval > HOLSTER_ADJ_MAX) fval = HOLSTER_ADJ_MAX;
                VrHolsterShouldersZ = fval;
            }
            else if (strcmp(key, "HolsterHipsY") == 0) {
                if (fval < HOLSTER_ADJ_MIN) fval = HOLSTER_ADJ_MIN;
                if (fval > HOLSTER_ADJ_MAX) fval = HOLSTER_ADJ_MAX;
                VrHolsterHipsY = fval;
            }
            else if (strcmp(key, "GunOffX") == 0) VrGunOffX = fval;
            else if (strcmp(key, "GunOffY") == 0) VrGunOffY = fval;
            else if (strcmp(key, "GunOffZ") == 0) VrGunOffZ = fval;
        }
            // 3. OTHERWISE, is it text (%s)?
        else if (sscanf(line, "%63[^=]=%255[^\n]", key, sval) == 2) {
            if (strcmp(key, "ActiveTexturePack") == 0) {
                strncpy(g_ActiveExtTexPack, sval, FS_MAXPATH - 1);
                g_ActiveExtTexPack[FS_MAXPATH - 1] = '\0';
            }
        }
    }

    fclose(f);

    // Tell the engine to use external textures.
    // Initialization will be safely handled by the game later via extTexInit().
    if (g_ActiveExtTexPack[0] != '\0') {
        extTexSetPack(g_ActiveExtTexPack);
        videoSetExternalTextures(true);
    }
}
