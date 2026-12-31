/** @file src/explosion.h Explosion definitions. */

#ifndef EXPLOSION_H
#define EXPLOSION_H

#include <inttypes.h>
#include "shape.h"
#include "types.h"

/**
 * Types of Explosions available in the game.
 */
enum ExplosionType {
	EXPLOSION_IMPACT_SMALL        = 0,
	EXPLOSION_IMPACT_MEDIUM       = 1,
	EXPLOSION_IMPACT_LARGE        = 2,
	EXPLOSION_IMPACT_EXPLODE      = 3,
	EXPLOSION_SABOTEUR_DEATH      = 4,
	EXPLOSION_SABOTEUR_INFILTRATE = 5,
	EXPLOSION_TANK_EXPLODE        = 6,
	EXPLOSION_DEVIATOR_GAS        = 7,
	EXPLOSION_SAND_BURST          = 8,
	EXPLOSION_TANK_FLAMES         = 9,
	EXPLOSION_WHEELED_VEHICLE     = 10,
	EXPLOSION_DEATH_HAND          = 11,
	EXPLOSION_UNUSED_12           = 12,
	EXPLOSION_SANDWORM_SWALLOW    = 13,
	EXPLOSION_STRUCTURE           = 14,
	EXPLOSION_SMOKE_PLUME         = 15,
	EXPLOSION_ORNITHOPTER_CRASH   = 16,
	EXPLOSION_CARRYALL_CRASH      = 17,
	EXPLOSION_MINI_ROCKET         = 18,
	EXPLOSION_SPICE_BLOOM_TREMOR  = 19,
	EXPLOSION_HIT_SMALL           = 20, /* Like IMPACT_SMALL/MEDIUM, but a bullet hitting a unit, not a muzzle flash. */
	EXPLOSION_HIT_MEDIUM          = 21,

	EXPLOSIONTYPE_MAX             = 22,
	EXPLOSION_INVALID             = 0xFFFF
};

/* Set on the sprite of a unit hit, so the hardware effects can tell it from a
 * muzzle flash, which uses the same sprites.  Mask it off to get the sprite.
 */
#define EXPLOSION_SPRITE_HIT 0x1000

/**
 * The valid types for command in Explosion.
 */
enum ExplosionCommand {
	EXPLOSION_STOP,                                         /*!< Stop the Explosion. */
	EXPLOSION_SET_SPRITE,                                   /*!< Set the sprite for the Explosion. */
	EXPLOSION_SET_TIMEOUT,                                  /*!< Set the timeout for the Explosion. */
	EXPLOSION_SET_RANDOM_TIMEOUT,                           /*!< Set a random timeout for the Explosion. */
	EXPLOSION_MOVE_Y_POSITION,                              /*!< Move the Y-position of the Explosion. */
	EXPLOSION_TILE_DAMAGE,                                  /*!< Handle damage to a tile in a Explosion. */
	EXPLOSION_PLAY_VOICE,                                   /*!< Play a voice. */
	EXPLOSION_SCREEN_SHAKE,                                 /*!< Shake the screen around. */
	EXPLOSION_SET_ANIMATION,                                /*!< Set the animation for the Explosion. */
	EXPLOSION_BLOOM_EXPLOSION                               /*!< Make a bloom explode. */
};

/**
 * The layout of a single explosion command.
 */
typedef struct ExplosionCommandStruct {
	uint8  command;                                         /*!< The command of the Explosion. */
	uint16 parameter;                                       /*!< The parameter of the Explosion. */
} ExplosionCommandStruct;

typedef struct Explosion {
	/* Heap key. */
	int64_t timeOut;                        /*!< Time out for the next command. */

	uint8 current;                          /*!< Index in #commands pointing to the next command. */
	enum ShapeID spriteID;                  /*!< SpriteID. */
	const ExplosionCommandStruct *commands; /*!< Commands being executed. */
	tile32 position;                        /*!< Position where this explosion acts. */
	uint8 houseID;                          /*!< House from which the explosion originates. Determines deviator gas color. */
} Explosion;

extern void Explosion_Init(void);
extern void Explosion_Uninit(void);
extern void Explosion_Start(uint16 explosionType, tile32 position, uint8 houseID);
extern bool g_debugTestFire;    /* From --test-fire: fires and smoke, a screenshot, then quit. */

/* A fire with its smoke at x,y in the viewport (hardware effects only).  smoke and
 * flames, 0 to 1, are how much of each: the smoke can outlast the flames.
 */
extern void Explosion_DrawFire(int x, int y, float smoke, float flames, uint32 seed);

/* The thrusters of a ship that hovers, blowing down and out from under it.  Draw it before the ship. */
extern void Explosion_DrawThrusters(int x, int y, float facing, float thrust);
extern void Explosion_Tick(void);
extern void Explosion_Draw(void);

/* Toxic cloud left by the Death Hand. The radius is in 1/16 tile units. */
extern void Explosion_ToxicCloud_Add(tile32 position, uint16 radius, uint8 houseID);
extern int Explosion_ToxicCloud_Count(void);
extern void Explosion_DebugTestDeathHand(void);

extern uint8 Explosion_Get_NumActive(void);
extern void Explosion_Set_NumActive(int num);
extern Explosion *Explosion_Get_ByIndex(int i);

#endif /* EXPLOSION_H */
