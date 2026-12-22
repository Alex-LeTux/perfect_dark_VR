#ifndef VR_WORLDGRIP_H
#define VR_WORLDGRIP_H

/* VR world-grip pull: a free hand that squeezes grip near world geometry anchors
 * that point, and moving the hand pulls the player, including up and down within
 * about 32 inches of the height where the grip started. Release stops it. Does
 * not take a grip that holsters, reload, or a crate grab already own. Secondary
 * weapon grip wins only when the off hand is near the gun. Cocking wins during
 * a reload. If the feet are blocked, the head and hands may lean up to 32
 * inches from the feet. The gripping hand stays on the point where it gripped. */
void vrWorldGripTick(void);
bool vrWorldGripActive(void);
bool vrWorldGripHandHeld(s32 ctrl);
bool vrWorldGripHandLocked(s32 ctrl);
bool vrWorldGripLockedCtrlPos(s32 ctrl, f32 out[3]);
void vrWorldGripLean(f32 *x, f32 *z);
f32 vrWorldGripLift(void);

#endif
