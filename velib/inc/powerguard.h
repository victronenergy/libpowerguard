#pragma once

/*
 * PowerGuard D-Bus API helper.
 *
 * Publishes the PowerGuard/... paths (see README.md) under an existing VeItem
 * root of the service and forwards writes coming from D-Bus to the service
 * through a callback.
 *
 * All functions must be called from the velib main loop, callbacks are invoked
 * from the same context.
 */

#include <velib/base/types.h>
#include <velib/types/ve_item.h>

#define POWERGUARD_MAX_PHASES 3
#define POWERGUARD_LIMIT_UNSET (-1.0f)

typedef enum {
    POWERGUARD_CONSUMPTION = 0,
    POWERGUARD_PRODUCTION,
    POWERGUARD_DIRECTION_COUNT
} PowerGuardDirection;

typedef enum {
    POWERGUARD_FIELD_ACTIVE = 0,
    POWERGUARD_FIELD_POWER,
    POWERGUARD_FIELD_L1_CURRENT,
    POWERGUARD_FIELD_L2_CURRENT,
    POWERGUARD_FIELD_L3_CURRENT
} PowerGuardField;

typedef struct {
    veBool active;
    float power;                          /* W */
    float current[POWERGUARD_MAX_PHASES]; /* A, index 0 = L1 */
} PowerGuardLimits;

/*
 * Called when one of the paths of a direction is written from D-Bus.
 * `proposed` is the state of the direction as it would be after the write.
 * Return veTrue to accept the write, veFalse to reject it, in which case the
 * path keeps its previous value.
 * The written value is applied after the callback returns, so the callback
 * must not change the written path itself.
 */
typedef veBool PowerGuardLimitsCallback(PowerGuardDirection direction,
                                        PowerGuardField changed,
                                        PowerGuardLimits const *proposed,
                                        void *ctx);

typedef struct {
    un8 phaseCount; /* 0 = not supported (paths absent), 1..3 */
    PowerGuardLimitsCallback *onChange; /* required when phaseCount > 0 */
    void *ctx;
} PowerGuardDirectionConfig;

typedef struct {
    PowerGuardDirectionConfig consumption;
    PowerGuardDirectionConfig production;
} PowerGuardConfig;

typedef struct {
    struct VeItem *root;
    PowerGuardConfig config;
    struct {
        struct VeItem *active;
        struct VeItem *power;
        struct VeItem *current[POWERGUARD_MAX_PHASES];
    } directions[POWERGUARD_DIRECTION_COUNT];
} PowerGuard;

/*
 * Publish the paths described by `config` under `root`.
 * New paths start with Active = 0 and limits = POWERGUARD_LIMIT_UNSET.
 * Returns veFalse, without creating any path, when the config is invalid.
 */
veBool powerGuardInit(PowerGuard *pg, struct VeItem *root,
                      PowerGuardConfig const *config);

/* Remove all PowerGuard paths. */
void powerGuardDeinit(PowerGuard *pg);

/*
 * Change the configuration at any time.
 * Paths which are no longer supported are removed, new paths are added with
 * their initial values and paths which remain keep their value.
 * No callback is invoked. Returns veFalse, without changing anything, when the
 * config is invalid.
 */
veBool powerGuardConfigure(PowerGuard *pg, PowerGuardConfig const *config);

/* Current state of a direction. All fields are unset for an unsupported
 * direction. */
void powerGuardGetLimits(PowerGuard const *pg, PowerGuardDirection direction,
                         PowerGuardLimits *out);

void powerGuardSetActive(PowerGuard *pg, PowerGuardDirection direction,
                         veBool active);
void powerGuardSetLimits(PowerGuard *pg, PowerGuardDirection direction,
                         PowerGuardLimits const *limits);
