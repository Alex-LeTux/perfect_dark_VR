#include <ultra64.h>
#include <math.h>

#include "../../port/vr/vr_input.h"
#include "../../port/vr/vr_openxr.h"

#include "constants.h"
#include "game/bondmove.h"
#include "game/bondgun.h"
#include "game/lv.h"
#include "game/player.h"
#include "game/prop.h"
#include "game/quaternion.h"
#include "game/vr_holster.h"
#include "game/vr_reload.h"
#include "game/vr_worldgrip.h"
#include "bss.h"
#include "lib/collision.h"
#include "data.h"
#include "types.h"

extern XrQuaternionf vr_joy_rot_Q;
extern bool VrTwoHandsGun(s32 weaponnum);
extern bool vrOffHandNearGun(void);
extern bool VrWorldGrip;
void vr_rotate_vector_by_quaternion(struct coord *v, const XrQuaternionf *q);
void vr_get_head_pos(struct coord *out);
void vrHeadShownOffset(f32 *x, f32 *z);
bool vrHeadLeanClear(f32 offx, f32 offz);
bool vrHeadGripLeanClear(f32 offx, f32 offz);

/* Reach from the controller to nearby world geometry, in game units (cm at world scale 1). */
#define VR_WORLDGRIP_RADIUS 18.0f
#define VR_WORLDGRIP_YMAX   22.0f
#define VR_WORLDGRIP_YMIN  -22.0f

/* Cap one tick's pull so a snap turn or a tracking jump cannot skip thin geometry.
 * cdExamCylMove02 only tests the destination. */
#define VR_WORLDGRIP_MAX_STEP 20.0f

/* Vertical travel from the height where the grip started, and the lean from the
 * feet. 32 inches, in cm. Not a climb. */
#define VR_WORLDGRIP_VERT_LIMIT 81.28f

#define VR_WORLDGRIP_TYPES (CDTYPE_BG | CDTYPE_DOORS | CDTYPE_OBJS | CDTYPE_PATHBLOCKER)

static s32 sActiveCtrl = -1;
static s32 sHeld[2] = { 0, 0 };
static s32 sPrevGrip[2] = { 0, 0 };
static struct coord sAnchor;
static f32 sStartY;
static bool sStartYValid;
static bool sVertLocked;
static f32 sGripLift;
static f32 sStandY;
static bool sGripStarted;
static struct coord sLeanPlay;
static struct prop *sGripProp;
static struct coord sAnchorLocal;

static bool vrWorldGripUnarmed(void)
{
	s32 weaponnum = g_Vars.currentplayer->gunctrl.weaponnum;

	return weaponnum == WEAPON_UNARMED || weaponnum == WEAPON_NONE;
}

static bool vrWorldGripPlayable(void)
{
	struct player *player = g_Vars.currentplayer;

	return player
		&& player->prop
		&& !player->isdead
		&& g_Vars.tickmode == TICKMODE_NORMAL
		&& player->bondmovemode == MOVEMODE_WALK
		&& !player->walkinitmove
		&& player->activemenumode == AMMODE_CLOSED
		&& !lvIsPaused()
		&& !(player->eyespy && player->eyespy->active);
}

static bool vrWorldGripReloadOwnsHand(s32 ctrl)
{
	if (ctrl != 0) {
		return false;
	}

	return vrReloadBusy()
		|| vrReloadFreeHandBusy(HAND_RIGHT)
		|| vrReloadMidReload(HAND_RIGHT)
		|| vrReloadNeedsGripRack(HAND_RIGHT)
		|| vrReloadFreeHandAtAmmo()
		|| vrReloadFreeHandInRack()
		|| vrReloadHandRacking(HAND_RIGHT);
}

static bool vrWorldGripHandFree(s32 ctrl)
{
	struct player *player = g_Vars.currentplayer;
	s32 weaponnum = player->gunctrl.weaponnum;
	/* Unarmed sets dualwielding so both fists are drawn. That is not a pair of guns. */
	bool fists = weaponnum == WEAPON_UNARMED || weaponnum == WEAPON_NONE;
	bool dual = player->gunctrl.dualwielding && !fists && !vrHandParked(HAND_LEFT);

	if (ctrl < 0 || ctrl > 1 || !vrCtrlPoseGood(ctrl)) {
		return false;
	}

	if (dual) {
		return false;
	}

	/* Gun hand: free only with fists. A held gun keeps grip as "hold it". */
	if (ctrl == 1 && !fists) {
		return false;
	}

	/* A gun in the left hand owns that grip. Unarmed leaves the left fist in use. */
	if (ctrl == 0 && player->hands[HAND_LEFT].inuse && !fists && !vrHandParked(HAND_LEFT)) {
		return false;
	}

	if (vrHolsterCtrlInZone(ctrl)) {
		return false;
	}

	if (vrWorldGripReloadOwnsHand(ctrl)) {
		return false;
	}

	return true;
}

static void vrWorldGripHandWorld(s32 ctrl, struct coord *out)
{
	struct coord head;
	struct coord v;

	vr_get_head_pos(&head);

	v.x = gCtrlPos[ctrl][0];
	v.y = gCtrlPos[ctrl][1];
	v.z = gCtrlPos[ctrl][2];
	vr_rotate_vector_by_quaternion(&v, &vr_HMD_rot_Q);
	vr_rotate_vector_by_quaternion(&v, &vr_joy_rot_Q);

	/* Same view-to-world as the crate grab: Ry180 on X and Z. Y stays up. */
	out->x = head.x - v.x;
	out->y = head.y + v.y;
	out->z = head.z - v.z;
}

static bool vrWorldGripNearGeometry(const struct coord *hand)
{
	struct collision collisions[21];
	RoomNum rooms[8];
	s32 types = g_Vars.bondcollisions ? VR_WORLDGRIP_TYPES : CDTYPE_BG;
	s32 i;

	roomsCopy(g_Vars.currentplayer->prop->rooms, rooms);
	func0f065e74(&g_Vars.currentplayer->prop->pos, g_Vars.currentplayer->prop->rooms, (struct coord *)hand, rooms);
	bmoveFindEnteredRoomsByPos(g_Vars.currentplayer, (struct coord *)hand, rooms);

	collisions[0].geo = NULL;
	propSetPerimEnabled(g_Vars.currentplayer->prop, false);
	cdCollectGeoForCylMove((struct coord *)hand, VR_WORLDGRIP_RADIUS, rooms, types, GEOFLAG_WALL,
			true, VR_WORLDGRIP_YMAX, VR_WORLDGRIP_YMIN, collisions, 20);
	propSetPerimEnabled(g_Vars.currentplayer->prop, true);

	for (i = 0; collisions[i].geo != NULL; i++) {
		return true;
	}

	return false;
}

static bool vrWorldGripPropLive(struct prop *prop)
{
	return prop && prop->obj
		&& (prop->type == PROPTYPE_OBJ || prop->type == PROPTYPE_DOOR);
}

/* Object matrices include the model scale. Using that scale as a rotation does
 * not invert, and the next frame puts the grab near the object's middle. */
static void vrWorldGripRot(struct prop *prop, f32 rot[3][3])
{
	struct defaultobj *obj = prop->obj;
	s32 r;
	s32 c;

	for (r = 0; r < 3; r++) {
		f32 len = sqrtf(obj->realrot[r][0] * obj->realrot[r][0]
				+ obj->realrot[r][1] * obj->realrot[r][1]
				+ obj->realrot[r][2] * obj->realrot[r][2]);

		if (len < 1e-5f) {
			for (c = 0; c < 3; c++) {
				rot[r][c] = (r == c) ? 1.0f : 0.0f;
			}
		} else {
			for (c = 0; c < 3; c++) {
				rot[r][c] = obj->realrot[r][c] / len;
			}
		}
	}
}

static void vrWorldGripWorldToLocal(struct prop *prop, const struct coord *world, struct coord *local)
{
	f32 rot[3][3];
	f32 dx = world->x - prop->pos.x;
	f32 dy = world->y - prop->pos.y;
	f32 dz = world->z - prop->pos.z;

	vrWorldGripRot(prop, rot);
	local->x = rot[0][0] * dx + rot[0][1] * dy + rot[0][2] * dz;
	local->y = rot[1][0] * dx + rot[1][1] * dy + rot[1][2] * dz;
	local->z = rot[2][0] * dx + rot[2][1] * dy + rot[2][2] * dz;
}

static void vrWorldGripLocalToWorld(struct prop *prop, const struct coord *local, struct coord *world)
{
	f32 rot[3][3];

	vrWorldGripRot(prop, rot);
	world->x = prop->pos.x + rot[0][0] * local->x + rot[1][0] * local->y + rot[2][0] * local->z;
	world->y = prop->pos.y + rot[0][1] * local->x + rot[1][1] * local->y + rot[2][1] * local->z;
	world->z = prop->pos.z + rot[0][2] * local->x + rot[1][2] * local->y + rot[2][2] * local->z;
}

static f32 vrWorldGripSegDist(f32 px, f32 pz, f32 ax, f32 az, f32 bx, f32 bz)
{
	f32 dx = bx - ax;
	f32 dz = bz - az;
	f32 len2 = dx * dx + dz * dz;
	f32 t;
	f32 qx;
	f32 qz;

	if (len2 < 1e-4f) {
		dx = px - ax;
		dz = pz - az;
		return sqrtf(dx * dx + dz * dz);
	}

	t = ((px - ax) * dx + (pz - az) * dz) / len2;

	if (t < 0.0f) {
		t = 0.0f;
	} else if (t > 1.0f) {
		t = 1.0f;
	}

	qx = ax + dx * t - px;
	qz = az + dz * t - pz;
	return sqrtf(qx * qx + qz * qz);
}

static f32 vrWorldGripGeoDist(struct geo *geo, const struct coord *hand)
{
	s32 i;
	s32 n;
	f32 best = 1e9f;

	if (geo == NULL) {
		return best;
	}

	if (geo->type == GEOTYPE_TILE_F) {
		struct geotilef *tile = (struct geotilef *)geo;

		n = tile->header.numvertices;

		for (i = 0; i < n; i++) {
			s32 next = (i + 1) % n;
			f32 d = vrWorldGripSegDist(hand->x, hand->z,
					tile->vertices[i].x, tile->vertices[i].z,
					tile->vertices[next].x, tile->vertices[next].z);

			if (d < best) {
				best = d;
			}
		}
	} else if (geo->type == GEOTYPE_TILE_I) {
		struct geotilei *tile = (struct geotilei *)geo;

		n = tile->header.numvertices;

		for (i = 0; i < n; i++) {
			s32 next = (i + 1) % n;
			f32 d = vrWorldGripSegDist(hand->x, hand->z,
					tile->vertices[i][0], tile->vertices[i][2],
					tile->vertices[next][0], tile->vertices[next][2]);

			if (d < best) {
				best = d;
			}
		}
	} else if (geo->type == GEOTYPE_BLOCK) {
		struct geoblock *block = (struct geoblock *)geo;

		n = block->header.numvertices;

		for (i = 0; i < n; i++) {
			s32 next = (i + 1) % n;
			f32 d = vrWorldGripSegDist(hand->x, hand->z,
					block->vertices[i][0], block->vertices[i][1],
					block->vertices[next][0], block->vertices[next][1]);

			if (d < best) {
				best = d;
			}
		}
	} else if (geo->type == GEOTYPE_CYL) {
		struct geocyl *cyl = (struct geocyl *)geo;
		f32 dx = hand->x - cyl->x;
		f32 dz = hand->z - cyl->z;
		f32 d = sqrtf(dx * dx + dz * dz) - cyl->radius;

		best = d < 0.0f ? 0.0f : d;
	}

	return best;
}

static struct prop *vrWorldGripFindProp(const struct coord *hand)
{
	struct collision collisions[21];
	RoomNum rooms[8];
	s32 types = g_Vars.bondcollisions ? VR_WORLDGRIP_TYPES : CDTYPE_BG;
	s32 i;
	struct prop *bestProp = NULL;
	f32 bestPropDist = 1e9f;
	f32 bestWallDist = 1e9f;

	roomsCopy(g_Vars.currentplayer->prop->rooms, rooms);
	func0f065e74(&g_Vars.currentplayer->prop->pos, g_Vars.currentplayer->prop->rooms, (struct coord *)hand, rooms);
	bmoveFindEnteredRoomsByPos(g_Vars.currentplayer, (struct coord *)hand, rooms);

	collisions[0].geo = NULL;
	propSetPerimEnabled(g_Vars.currentplayer->prop, false);
	cdCollectGeoForCylMove((struct coord *)hand, VR_WORLDGRIP_RADIUS, rooms, types, GEOFLAG_WALL,
			true, VR_WORLDGRIP_YMAX, VR_WORLDGRIP_YMIN, collisions, 20);
	propSetPerimEnabled(g_Vars.currentplayer->prop, true);

	for (i = 0; collisions[i].geo != NULL; i++) {
		f32 dist = vrWorldGripGeoDist(collisions[i].geo, hand);
		struct prop *prop = collisions[i].prop;

		if (vrWorldGripPropLive(prop)) {
			if (dist < bestPropDist) {
				bestPropDist = dist;
				bestProp = prop;
			}
		} else if (dist < bestWallDist) {
			bestWallDist = dist;
		}
	}

	/* A door's grab volume can reach past the visible door. A hand on the wall
	 * stays on the wall. The door is gripped only when the hand is on the door
	 * and the door is closer than the wall. */
	if (bestProp && bestPropDist <= 6.0f && bestPropDist + 1.0f < bestWallDist) {
		return bestProp;
	}

	/* A lift wall that is the surface under the hand still rides with the lift.
	 * A shaft wall beside the lift does not. */
	if (g_Vars.currentplayer->inlift && vrWorldGripPropLive(g_Vars.currentplayer->lift)
			&& bestProp == g_Vars.currentplayer->lift && bestPropDist <= 6.0f
			&& bestPropDist + 1.0f < bestWallDist) {
		return g_Vars.currentplayer->lift;
	}

	return NULL;
}

static void vrWorldGripBindAnchor(const struct coord *hand)
{
	sAnchor = *hand;
	sGripProp = vrWorldGripFindProp(hand);

	if (sGripProp) {
		vrWorldGripWorldToLocal(sGripProp, &sAnchor, &sAnchorLocal);
	}
}

static void vrWorldGripFollowGeo(void)
{
	struct coord world;
	f32 dy;

	if (!sGripProp) {
		return;
	}

	if (!vrWorldGripPropLive(sGripProp)) {
		sGripProp = NULL;
		return;
	}

	vrWorldGripLocalToWorld(sGripProp, &sAnchorLocal, &world);
	dy = world.y - sAnchor.y;
	sAnchor = world;

	if (sStartYValid) {
		sStartY += dy;
	}
}

static bool vrWorldGripHeadPathClear(const struct coord *from, const struct coord *to)
{
	struct collision collisions[21];
	RoomNum rooms[8];
	s32 types = g_Vars.bondcollisions ? CDTYPE_ALL : CDTYPE_BG;
	s32 i;
	u16 flags = GEOFLAG_WALL | GEOFLAG_BLOCK_SHOOT;

	roomsCopy(g_Vars.currentplayer->prop->rooms, rooms);
	func0f065e74((struct coord *)from, g_Vars.currentplayer->prop->rooms, (struct coord *)to, rooms);
	bmoveFindEnteredRoomsByPos(g_Vars.currentplayer, (struct coord *)to, rooms);

	if (!cdTestLos05((struct coord *)from, g_Vars.currentplayer->prop->rooms, (struct coord *)to, rooms, types, flags)) {
		return false;
	}

	collisions[0].geo = NULL;
	propSetPerimEnabled(g_Vars.currentplayer->prop, false);
	cdCollectGeoForCylMove((struct coord *)to, 4.0f, rooms, types, flags, true, 4.0f, -4.0f, collisions, 20);
	propSetPerimEnabled(g_Vars.currentplayer->prop, true);

	for (i = 0; collisions[i].geo != NULL; i++) {
		return false;
	}

	return true;
}

static f32 vrWorldGripClampY(f32 baseY, f32 wantY)
{
	f32 lo;
	f32 hi;

	if (!sStartYValid) {
		return wantY;
	}

	lo = sStartY - VR_WORLDGRIP_VERT_LIMIT;
	hi = sStartY + VR_WORLDGRIP_VERT_LIMIT;

	/* Keep the grip inside 32 inches of the start height. A stance that has
	 * already left that window, such as a physical crouch, is not pulled back. */
	if (wantY < lo && baseY >= lo) {
		wantY = lo;
	}

	if (wantY > hi && baseY <= hi) {
		wantY = hi;
	}

	if (baseY < lo && wantY < baseY) {
		wantY = baseY;
	}

	if (baseY > hi && wantY > baseY) {
		wantY = baseY;
	}

	return wantY;
}

static bool vrWorldGripTryMove(f32 dx, f32 dy, f32 dz)
{
	struct coord newPos;
	RoomNum rooms[8];
	f32 radius, ymax, ymin;
	s32 types, result;

	if (dx == 0.0f && dy == 0.0f && dz == 0.0f) {
		return false;
	}

	newPos.x = g_Vars.currentplayer->prop->pos.x + dx;
	newPos.y = vrWorldGripClampY(g_Vars.currentplayer->prop->pos.y,
			g_Vars.currentplayer->prop->pos.y + dy);
	newPos.z = g_Vars.currentplayer->prop->pos.z + dz;

	/* The walk will not put the eye below the floor. A downward grip must stop
	 * there too, or the next ground sample can land on the level below. */
	if (newPos.y < g_Vars.currentplayer->vv_ground + 10.0f) {
		newPos.y = g_Vars.currentplayer->vv_ground + 10.0f;
	}

	if (newPos.x == g_Vars.currentplayer->prop->pos.x
			&& newPos.y == g_Vars.currentplayer->prop->pos.y
			&& newPos.z == g_Vars.currentplayer->prop->pos.z) {
		return false;
	}

	/* Same box the walk already uses. The grip does not shrink it. */
	playerGetBbox(g_Vars.currentplayer->prop, &radius, &ymax, &ymin);
	types = g_Vars.bondcollisions ? CDTYPE_ALL : CDTYPE_BG;

	func0f065e74(&g_Vars.currentplayer->prop->pos, g_Vars.currentplayer->prop->rooms, &newPos, rooms);
	bmoveFindEnteredRoomsByPos(g_Vars.currentplayer, &newPos, rooms);

	propSetPerimEnabled(g_Vars.currentplayer->prop, false);
	result = cdExamCylMove02(&g_Vars.currentplayer->prop->pos, &newPos, radius, rooms, types, true,
			ymax - newPos.y,
			ymin - newPos.y);
	propSetPerimEnabled(g_Vars.currentplayer->prop, true);

	if (result != CDRESULT_NOCOLLISION) {
		return false;
	}

	/* The body cylinder can fit where the head cannot. Keep the head out of
	 * walls, including a vertical pull into a ceiling or through a wall. */
	{
		struct coord from;
		struct coord to;

		vr_get_head_pos(&from);
		to.x = from.x + (newPos.x - g_Vars.currentplayer->prop->pos.x);
		to.y = from.y + (newPos.y - g_Vars.currentplayer->prop->pos.y);
		to.z = from.z + (newPos.z - g_Vars.currentplayer->prop->pos.z);

		if (!vrWorldGripHeadPathClear(&from, &to)) {
			return false;
		}
	}

	g_Vars.currentplayer->prop->pos.x = newPos.x;
	g_Vars.currentplayer->prop->pos.y = newPos.y;
	g_Vars.currentplayer->prop->pos.z = newPos.z;
	return true;
}

static void vrWorldGripRestoreLift(void)
{
	/* The walk puts the eye back on the ground every tick. Put the grip's
	 * height back before the hand is measured, or the lift is lost and rebuilt
	 * from zero on every frame. */
	sStandY = g_Vars.currentplayer->prop->pos.y;
	g_Vars.currentplayer->prop->pos.y = sStandY + sGripLift;

	if (g_Vars.currentplayer->prop->pos.y < g_Vars.currentplayer->vv_ground + 10.0f) {
		g_Vars.currentplayer->prop->pos.y = g_Vars.currentplayer->vv_ground + 10.0f;
		sGripLift = g_Vars.currentplayer->prop->pos.y - sStandY;
	}
}

static void vrWorldGripPull(void)
{
	struct coord hand;
	f32 dx, dy, dz, dist, rate;
	f32 baseY;
	f32 wantY;

	vrWorldGripHandWorld(sActiveCtrl, &hand);

	dx = sAnchor.x - hand.x;
	dy = sAnchor.y - hand.y;
	dz = sAnchor.z - hand.z;

	baseY = g_Vars.currentplayer->prop->pos.y;
	wantY = vrWorldGripClampY(baseY, baseY + dy);
	sVertLocked = wantY != baseY + dy;

	/* Vertical first, and on its own. A blocked sideways step must not drop the
	 * height, and a sideways step must not shrink the vertical correction. */
	if (dy > 0.05f || dy < -0.05f) {
		f32 step = wantY - baseY;

		if (step > VR_WORLDGRIP_MAX_STEP) {
			step = VR_WORLDGRIP_MAX_STEP;
		} else if (step < -VR_WORLDGRIP_MAX_STEP) {
			step = -VR_WORLDGRIP_MAX_STEP;
		}

		vrWorldGripTryMove(0.0f, step, 0.0f);
	}

	sGripLift = g_Vars.currentplayer->prop->pos.y - sStandY;

	vrWorldGripHandWorld(sActiveCtrl, &hand);
	dx = sAnchor.x - hand.x;
	dz = sAnchor.z - hand.z;
	dist = sqrtf(dx * dx + dz * dz);

	if (dist < 0.05f) {
		return;
	}

	if (dist > VR_WORLDGRIP_MAX_STEP) {
		rate = VR_WORLDGRIP_MAX_STEP / dist;
		dx *= rate;
		dz *= rate;
	}

	if (vrWorldGripTryMove(dx, 0.0f, dz)) {
		return;
	}

	if (vrWorldGripTryMove(dx, 0.0f, 0.0f)) {
		return;
	}

	vrWorldGripTryMove(0.0f, 0.0f, dz);
}

static bool vrWorldGripBodyCanMove(f32 dx, f32 dz)
{
	struct coord newPos;
	RoomNum rooms[8];
	f32 radius, ymax, ymin;
	s32 types, result;

	if (dx == 0.0f && dz == 0.0f) {
		return true;
	}

	newPos.x = g_Vars.currentplayer->prop->pos.x + dx;
	newPos.y = g_Vars.currentplayer->prop->pos.y;
	newPos.z = g_Vars.currentplayer->prop->pos.z + dz;

	playerGetBbox(g_Vars.currentplayer->prop, &radius, &ymax, &ymin);
	types = g_Vars.bondcollisions ? CDTYPE_ALL : CDTYPE_BG;

	func0f065e74(&g_Vars.currentplayer->prop->pos, g_Vars.currentplayer->prop->rooms, &newPos, rooms);
	bmoveFindEnteredRoomsByPos(g_Vars.currentplayer, &newPos, rooms);

	propSetPerimEnabled(g_Vars.currentplayer->prop, false);
	result = cdExamCylMove02(&g_Vars.currentplayer->prop->pos, &newPos, radius, rooms, types, true,
			ymax - newPos.y,
			ymin - newPos.y);
	propSetPerimEnabled(g_Vars.currentplayer->prop, true);

	return result == CDRESULT_NOCOLLISION;
}

static void vrWorldGripLeanGame(f32 *x, f32 *z)
{
	struct coord v;

	v.x = sLeanPlay.x;
	v.y = 0.0f;
	v.z = sLeanPlay.z;
	vr_rotate_vector_by_quaternion(&v, &vr_joy_rot_Q);
	*x = v.x;
	*z = v.z;
}

static void vrWorldGripSetLeanGame(f32 x, f32 z)
{
	struct coord v;
	XrQuaternionf inv;

	v.x = x;
	v.y = 0.0f;
	v.z = z;
	inv.x = -vr_joy_rot_Q.x;
	inv.y = -vr_joy_rot_Q.y;
	inv.z = -vr_joy_rot_Q.z;
	inv.w = vr_joy_rot_Q.w;
	vr_rotate_vector_by_quaternion(&v, &inv);
	sLeanPlay.x = v.x;
	sLeanPlay.y = 0.0f;
	sLeanPlay.z = v.z;
}

static void vrWorldGripLeanTowardHand(void)
{
	struct coord hand;
	f32 dx, dz, dist, stepx, stepz;
	f32 physx, physz, leanx, leanz;
	f32 totalx, totalz, wantx, wantz, wantlen, physlen, maxlean;
	f32 keptx, keptz;

	vrWorldGripHandWorld(sActiveCtrl, &hand);
	dx = sAnchor.x - hand.x;
	dz = sAnchor.z - hand.z;
	dist = sqrtf(dx * dx + dz * dz);

	if (dist < 0.05f) {
		return;
	}

	stepx = dx;
	stepz = dz;

	if (dist > VR_WORLDGRIP_MAX_STEP) {
		stepx *= VR_WORLDGRIP_MAX_STEP / dist;
		stepz *= VR_WORLDGRIP_MAX_STEP / dist;
	}

	/* Lean when the body cannot take the step the hand is asking for. A slide
	 * along cover does not count: the feet stay, and the head leans past. */
	if (vrWorldGripBodyCanMove(stepx, stepz)) {
		return;
	}

	vrHeadShownOffset(&physx, &physz);
	vrWorldGripLeanGame(&leanx, &leanz);

	totalx = physx + leanx;
	totalz = physz + leanz;
	wantx = totalx + dx;
	wantz = totalz + dz;
	wantlen = sqrtf(wantx * wantx + wantz * wantz);
	physlen = sqrtf(physx * physx + physz * physz);
	maxlean = VR_WORLDGRIP_VERT_LIMIT;

	if (physlen > maxlean) {
		maxlean = physlen;
	}

	if (wantlen > maxlean && wantlen > 0.0f) {
		wantx *= maxlean / wantlen;
		wantz *= maxlean / wantlen;
	}

	keptx = totalx;
	keptz = totalz;

	if (vrHeadGripLeanClear(wantx, wantz)) {
		keptx = wantx;
		keptz = wantz;
	} else {
		if (vrHeadGripLeanClear(wantx, totalz)) {
			keptx = wantx;
		}
		if (vrHeadGripLeanClear(keptx, wantz)) {
			keptz = wantz;
		}
	}

	vrWorldGripSetLeanGame(keptx - physx, keptz - physz);
}

static void vrWorldGripStop(void)
{
	sActiveCtrl = -1;
	sHeld[0] = 0;
	sHeld[1] = 0;
	sStartYValid = false;
	sVertLocked = false;
	sGripLift = 0.0f;
	sLeanPlay.x = 0.0f;
	sLeanPlay.y = 0.0f;
	sLeanPlay.z = 0.0f;
	sGripProp = NULL;
	sGripStarted = false;
}

static void vrWorldGripTake(s32 ctrl)
{
	struct coord hand;

	/* A new grab starts from the height the player is at now. The previous
	 * grip's height is not carried over. A hand-over-hand grab keeps the
	 * current hold, so the body does not snap back while a hand is still on. */
	if (sActiveCtrl < 0) {
		/* The hold starts at the camera height from before this grab. The
		 * previous grip's stand height is not reused, and this frame does not
		 * pull, so the camera stays where it was. */
		sStartY = g_Vars.currentplayer->prop->pos.y;
		sStartYValid = true;
		sStandY = sStartY;
		sGripLift = 0.0f;
		sGripStarted = true;
	} else if (!sStartYValid) {
		sStartY = g_Vars.currentplayer->prop->pos.y;
		sStartYValid = true;
		sStandY = sStartY;
	}

	vrWorldGripHandWorld(ctrl, &hand);
	vrWorldGripBindAnchor(&hand);
	sActiveCtrl = ctrl;
	sHeld[ctrl] = 1;
	trigger_haptic_vibration_c(ctrl, 0.35f, 0.04f);
}

bool vrWorldGripActive(void)
{
	return VrWorldGrip && sActiveCtrl >= 0;
}

bool vrWorldGripHandHeld(s32 ctrl)
{
	return ctrl >= 0 && ctrl <= 1 && sHeld[ctrl];
}

bool vrWorldGripHandLocked(s32 ctrl)
{
	/* The gripping hand stays on the point where it gripped, including after
	 * the vertical limit stops the body. */
	return ctrl == sActiveCtrl && ctrl >= 0 && sHeld[ctrl];
}

void vrWorldGripLean(f32 *x, f32 *z)
{
	if (x == NULL || z == NULL) {
		return;
	}

	vrWorldGripLeanGame(x, z);
}

f32 vrWorldGripLift(void)
{
	return sGripLift;
}

bool vrWorldGripLockedCtrlPos(s32 ctrl, f32 out[3])
{
	struct coord head;
	struct coord v;
	XrQuaternionf inv;

	if (!vrWorldGripHandLocked(ctrl) || out == NULL) {
		return false;
	}

	vr_get_head_pos(&head);

	v.x = head.x - sAnchor.x;
	v.y = sAnchor.y - head.y;
	v.z = head.z - sAnchor.z;

	inv.x = -vr_joy_rot_Q.x;
	inv.y = -vr_joy_rot_Q.y;
	inv.z = -vr_joy_rot_Q.z;
	inv.w = vr_joy_rot_Q.w;
	vr_rotate_vector_by_quaternion(&v, &inv);

	inv.x = -vr_HMD_rot_Q.x;
	inv.y = -vr_HMD_rot_Q.y;
	inv.z = -vr_HMD_rot_Q.z;
	inv.w = vr_HMD_rot_Q.w;
	vr_rotate_vector_by_quaternion(&v, &inv);

	out[0] = v.x;
	out[1] = v.y;
	out[2] = v.z;
	return true;
}

void vrWorldGripTick(void)
{
	s32 ctrl;
	s32 grip[2];
	bool unarmed;

	if (!VrWorldGrip || !vrWorldGripPlayable()) {
		vrWorldGripStop();
		sPrevGrip[0] = get_button_state(0, "grip") ? 1 : 0;
		sPrevGrip[1] = get_button_state(1, "grip") ? 1 : 0;
		return;
	}

	unarmed = vrWorldGripUnarmed();

	if (sStartYValid) {
		vrWorldGripRestoreLift();
		vrWorldGripFollowGeo();
	}

	for (ctrl = 0; ctrl < 2; ctrl++) {
		grip[ctrl] = get_button_state(ctrl, "grip") ? 1 : 0;

		if (sHeld[ctrl] && (!grip[ctrl] || !vrWorldGripHandFree(ctrl))) {
			sHeld[ctrl] = 0;
		}
	}

	/* Unarmed hand-over-hand: the hand that is still holding keeps the pull.
	 * Re-anchor so the body does not jump to the hand that just let go. */
	if (sActiveCtrl >= 0 && !sHeld[sActiveCtrl]) {
		s32 other = 1 - sActiveCtrl;

		if (unarmed && sHeld[other] && grip[other] && vrWorldGripHandFree(other)) {
			struct coord hand;

			sActiveCtrl = other;
			vrWorldGripHandWorld(other, &hand);
			vrWorldGripBindAnchor(&hand);
		} else {
			sActiveCtrl = -1;
			sStartYValid = false;
			sVertLocked = false;
			sGripLift = 0.0f;
			sLeanPlay.x = 0.0f;
			sLeanPlay.y = 0.0f;
			sLeanPlay.z = 0.0f;
			sGripProp = NULL;
			sGripStarted = false;
		}
	}

	for (ctrl = 0; ctrl < 2; ctrl++) {
		struct coord hand;

		if (!grip[ctrl] || sPrevGrip[ctrl] || !vrWorldGripHandFree(ctrl)) {
			continue;
		}

		/* Near the gun, the off-hand grip is the weapon support. Away from the
		 * gun, a hand near world geometry can still pull. */
		if (ctrl == 0 && VrTwoHandsGun(g_Vars.currentplayer->gunctrl.weaponnum)
				&& vrOffHandNearGun()) {
			continue;
		}

		vrWorldGripHandWorld(ctrl, &hand);

		if (!vrWorldGripNearGeometry(&hand)) {
			continue;
		}

		if (sActiveCtrl < 0) {
			vrWorldGripTake(ctrl);
		} else if (unarmed && ctrl != sActiveCtrl) {
			/* The newer hand takes the pull. The first hand may stay squeezed. */
			vrWorldGripTake(ctrl);
		}
	}

	if (sActiveCtrl >= 0 && !sGripStarted) {
		if (!sStartYValid) {
			vrWorldGripRestoreLift();
		}
		vrWorldGripPull();
		vrWorldGripLeanTowardHand();
	}

	sGripStarted = false;

	sPrevGrip[0] = grip[0];
	sPrevGrip[1] = grip[1];
}
