#pragma once

/*
 * PowerGuard external limiting D-Bus API helper.
 *
 * Publishes the PowerGuard/ExternalLimit/... paths (see EXTERNAL_LIMITING.md)
 * under an existing VeItem root of the service. The paths are read only on
 * D-Bus, only the owner sets them.
 *
 * A service implements either this API or the device API (powerguard.h),
 * never both. The direction, phase count and unset value are shared with
 * powerguard.h.
 *
 * All functions must be called from the velib main loop. The
 * PowerGuardExternalLimit struct must not move while paths are published.
 */

#include <powerguard.h>

/* Including the terminating NUL. Longer names are truncated before a whole
 * UTF-8 character. */
#define POWERGUARD_EXTERNAL_LIMIT_NAME_SIZE 64

/*
 * Failsafe/Duration is published as INT32. 0x7FFFFFFF is velib's invalid
 * SN32, longer durations are clamped.
 */
#define POWERGUARD_EXTERNAL_LIMIT_DURATION_MAX 0x7FFFFFFEu

/* Limits which are not set, or not published, are POWERGUARD_LIMIT_UNSET. */
typedef struct {
    float power;                          /* W */
    float current[POWERGUARD_MAX_PHASES]; /* A, index 0 = L1 */
} PowerGuardExternalLimitValues;

typedef struct {
    veBool active;
    PowerGuardExternalLimitValues limit;
    un32 failsafeDuration; /* s, at most
                              POWERGUARD_EXTERNAL_LIMIT_DURATION_MAX */
    PowerGuardExternalLimitValues failsafe;
} PowerGuardExternalLimitState;

/*
 * A direction is published when it has a power limit or at least one phase.
 * Each limit path comes with its failsafe path.
 */
typedef struct {
    veBool power;   /* Ac/Power and Failsafe/Ac/Power */
    un8 phaseCount; /* Ac/Lx/Current and Failsafe/Ac/Lx/Current,
                       x = 1..phaseCount, at most 3 */
} PowerGuardExternalLimitDirectionConfig;

typedef struct {
    veBool name; /* PowerGuard/ExternalLimit/Name */
    PowerGuardExternalLimitDirectionConfig consumption;
    PowerGuardExternalLimitDirectionConfig production;
} PowerGuardExternalLimitConfig;

typedef struct {
    struct VeItem *power;
    struct VeItem *current[POWERGUARD_MAX_PHASES];
} PowerGuardExternalLimitValueItems;

typedef struct {
    struct VeItem *root;
    struct VeItem *name;
    char nameValue[POWERGUARD_EXTERNAL_LIMIT_NAME_SIZE];
    struct {
        struct VeItem *active;
        PowerGuardExternalLimitValueItems limit;
        struct VeItem *duration;
        PowerGuardExternalLimitValueItems failsafe;
    } directions[POWERGUARD_DIRECTION_COUNT];
} PowerGuardExternalLimit;

/*
 * Fill `state` with an inactive state, all limits POWERGUARD_LIMIT_UNSET and
 * a failsafe duration of 0. Start from this before setting the values in use,
 * as a limit left at 0 would be a 0 W or 0 A limit.
 */
void powerGuardExternalLimitStateInit(PowerGuardExternalLimitState *state);

/*
 * Publish the paths described by `config` under `root`.
 * New paths start with Active = 0, limits = POWERGUARD_LIMIT_UNSET,
 * Failsafe/Duration = 0 and Name = "".
 * Returns veFalse, without creating any path, when the config is invalid.
 */
veBool powerGuardExternalLimitInit(PowerGuardExternalLimit *pg,
                                   struct VeItem *root,
                                   PowerGuardExternalLimitConfig const *config);

/*
 * Change the configuration at any time.
 * Paths which are no longer supported are removed, new paths are added with
 * their initial values and paths which remain keep their value. Returns
 * veFalse, without changing anything, when the config is invalid.
 * Removing the paths of an active direction lifts the external limit.
 */
veBool
powerGuardExternalLimitConfigure(PowerGuardExternalLimit *pg,
                                 PowerGuardExternalLimitConfig const *config);

/*
 * Remove all paths, which lifts the external limit. There is no deinit on
 * purpose: when the service goes away while the limit is active, PowerGuard
 * applies the failsafe values, so only call this to give up limiting.
 */
void powerGuardExternalLimitRemove(PowerGuardExternalLimit *pg);

/* "" when the name path is not published. */
char const *powerGuardExternalLimitGetName(PowerGuardExternalLimit const *pg);
/* Copied, ignored when the name path is not published. */
void powerGuardExternalLimitSetName(PowerGuardExternalLimit *pg,
                                    char const *name);

/* Current state of a direction. Values which are not published are unset, a
 * direction which is not published is inactive. */
void powerGuardExternalLimitGetState(PowerGuardExternalLimit const *pg,
                                     PowerGuardDirection direction,
                                     PowerGuardExternalLimitState *out);

/*
 * Publish the whole state of a direction. Values of paths which are not
 * published are ignored.
 * When deactivating, Active is cleared first. Otherwise the failsafe values
 * come first, then the limits, then Active, so the published limit always has
 * its failsafe.
 */
void powerGuardExternalLimitSetState(PowerGuardExternalLimit *pg,
                                     PowerGuardDirection direction,
                                     PowerGuardExternalLimitState const *state);

/* Ignored for a direction which is not published. */
void powerGuardExternalLimitSetActive(PowerGuardExternalLimit *pg,
                                      PowerGuardDirection direction,
                                      veBool active);
