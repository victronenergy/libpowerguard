#include <stdio.h>
#include <string.h>

#include <powerguard.h>
#include <velib/types/variant.h>
#include <velib/utils/ve_item_utils.h>

static char const *const directionNames[POWERGUARD_DIRECTION_COUNT] = {
    [POWERGUARD_CONSUMPTION] = "Consumption",
    [POWERGUARD_PRODUCTION] = "Production",
};

static veBool setFromDbus(struct VeItem *item, void *ctx, VeVariant *variant);

static PowerGuardDirectionConfig const *
directionConfig(PowerGuardConfig const *config, PowerGuardDirection direction) {
    return direction == POWERGUARD_CONSUMPTION ? &config->consumption
                                               : &config->production;
}

static veBool isConfigValid(PowerGuardConfig const *config) {
    for (int d = 0; d < POWERGUARD_DIRECTION_COUNT; d++) {
        PowerGuardDirectionConfig const *dirConfig =
            directionConfig(config, (PowerGuardDirection)d);

        if (dirConfig->phaseCount > POWERGUARD_MAX_PHASES) {
            return veFalse;
        }
        if (dirConfig->phaseCount > 0 && dirConfig->onChange == NULL) {
            return veFalse;
        }
    }
    return veTrue;
}

static struct VeItem *createItem(PowerGuard *pg, char const *path,
                                 VeVariant *initialValue,
                                 VeVariantUnitFmt const *unit) {
    struct VeItem *item =
        veItemCreateQuantity(pg->root, path, initialValue, unit);
    veItemSetSetter(item, setFromDbus, pg);
    return item;
}

/*
 * Parents left empty are intentionally kept. D-Bus has no signal for a
 * removed path, velib invalidates the item and sends that before removing it.
 */
static void deleteItem(struct VeItem **item) {
    if (*item == NULL) {
        return;
    }

    veItemDeleteBranch(*item);
    *item = NULL;
}

static void applyDirection(PowerGuard *pg, PowerGuardDirection direction) {
    un8 phaseCount = directionConfig(&pg->config, direction)->phaseCount;
    char const *name = directionNames[direction];
    char path[64];
    VeVariant v;

    /* Active first, so that a removed direction is no longer active before
     * its limits disappear */
    if (phaseCount == 0) {
        deleteItem(&pg->directions[direction].active);
        deleteItem(&pg->directions[direction].power);
        for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
            deleteItem(&pg->directions[direction].current[i]);
        }
        return;
    }

    if (pg->directions[direction].active == NULL) {
        snprintf(path, sizeof(path), "PowerGuard/%s/Active", name);
        pg->directions[direction].active =
            createItem(pg, path, veVariantSn32(&v, 0), &veUnitNone);
    }

    if (pg->directions[direction].power == NULL) {
        snprintf(path, sizeof(path), "PowerGuard/%s/Ac/Power", name);
        pg->directions[direction].power = createItem(
            pg, path, veVariantFloat(&v, POWERGUARD_LIMIT_UNSET), &veUnitWatt);
    }

    for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
        if (i >= phaseCount) {
            deleteItem(&pg->directions[direction].current[i]);
        } else if (pg->directions[direction].current[i] == NULL) {
            snprintf(path, sizeof(path), "PowerGuard/%s/Ac/L%d/Current", name,
                     i + 1);
            pg->directions[direction].current[i] =
                createItem(pg, path, veVariantFloat(&v, POWERGUARD_LIMIT_UNSET),
                           &veUnitAmps1Dec);
        }
    }
}

static float itemFloat(struct VeItem *item) {
    VeVariant v;

    if (item == NULL) {
        return POWERGUARD_LIMIT_UNSET;
    }

    veItemLocalValue(item, &v);
    if (!veVariantIsValid(&v) || !veVariantIsNumeric(&v)) {
        return POWERGUARD_LIMIT_UNSET;
    }
    veVariantToFloat(&v);
    return v.value.Float;
}

static veBool itemActive(struct VeItem *item) {
    VeVariant v;

    if (item == NULL) {
        return veFalse;
    }

    veItemLocalValue(item, &v);
    if (!veVariantIsValid(&v) || !veVariantIsNumeric(&v)) {
        return veFalse;
    }
    veVariantToFloat(&v);
    return v.value.Float != 0;
}

/* Find which direction / field an item belongs to */
static veBool lookupItem(PowerGuard const *pg, struct VeItem const *item,
                         PowerGuardDirection *direction,
                         PowerGuardField *field) {
    for (int d = 0; d < POWERGUARD_DIRECTION_COUNT; d++) {
        *direction = (PowerGuardDirection)d;

        if (item == pg->directions[d].active) {
            *field = POWERGUARD_FIELD_ACTIVE;
            return veTrue;
        }
        if (item == pg->directions[d].power) {
            *field = POWERGUARD_FIELD_POWER;
            return veTrue;
        }
        for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
            if (item == pg->directions[d].current[i]) {
                *field = (PowerGuardField)(POWERGUARD_FIELD_L1_CURRENT + i);
                return veTrue;
            }
        }
    }
    return veFalse;
}

static veBool setFromDbus(struct VeItem *item, void *ctx, VeVariant *variant) {
    PowerGuard *pg = ctx;
    PowerGuardDirection direction;
    PowerGuardField field;
    PowerGuardDirectionConfig const *dirConfig;
    PowerGuardLimits proposed;
    VeVariant v;
    float value;

    if (!lookupItem(pg, item, &direction, &field)) {
        return veFalse;
    }
    dirConfig = directionConfig(&pg->config, direction);

    if (!veVariantIsValid(variant) || !veVariantIsNumeric(variant)) {
        return veFalse;
    }
    v = *variant;
    veVariantToFloat(&v);
    value = v.value.Float;

    powerGuardGetLimits(pg, direction, &proposed);
    if (field == POWERGUARD_FIELD_ACTIVE) {
        proposed.active = value != 0;
    } else if (field == POWERGUARD_FIELD_POWER) {
        proposed.power = value;
    } else {
        proposed.current[field - POWERGUARD_FIELD_L1_CURRENT] = value;
    }

    if (!dirConfig->onChange(direction, field, &proposed, dirConfig->ctx)) {
        return veFalse;
    }

    if (field == POWERGUARD_FIELD_ACTIVE) {
        veItemOwnerSet(item, veVariantSn32(&v, (sn32)value));
    } else {
        veItemOwnerSet(item, veVariantFloat(&v, value));
    }
    return veTrue;
}

veBool powerGuardInit(PowerGuard *pg, struct VeItem *root,
                      PowerGuardConfig const *config) {
    memset(pg, 0, sizeof(*pg));

    pg->root = root;
    return powerGuardConfigure(pg, config);
}

void powerGuardDeinit(PowerGuard *pg) {
    PowerGuardConfig none;

    if (pg->root != NULL) {
        memset(&none, 0, sizeof(none));
        powerGuardConfigure(pg, &none);
    }
    memset(pg, 0, sizeof(*pg));
}

veBool powerGuardConfigure(PowerGuard *pg, PowerGuardConfig const *config) {
    if (pg->root == NULL || !isConfigValid(config)) {
        return veFalse;
    }

    pg->config = *config;
    for (int d = 0; d < POWERGUARD_DIRECTION_COUNT; d++) {
        applyDirection(pg, (PowerGuardDirection)d);
    }
    return veTrue;
}

void powerGuardGetLimits(PowerGuard const *pg, PowerGuardDirection direction,
                         PowerGuardLimits *out) {
    out->active = itemActive(pg->directions[direction].active);
    out->power = itemFloat(pg->directions[direction].power);
    for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
        out->current[i] = itemFloat(pg->directions[direction].current[i]);
    }
}

void powerGuardSetActive(PowerGuard *pg, PowerGuardDirection direction,
                         veBool active) {
    VeVariant v;

    if (pg->directions[direction].active == NULL) {
        return;
    }
    veItemOwnerSet(pg->directions[direction].active,
                   veVariantSn32(&v, active ? 1 : 0));
}

void powerGuardSetLimits(PowerGuard *pg, PowerGuardDirection direction,
                         PowerGuardLimits const *limits) {
    VeVariant v;

    if (pg->directions[direction].active == NULL) {
        return;
    }

    veItemOwnerSet(pg->directions[direction].active,
                   veVariantSn32(&v, limits->active ? 1 : 0));
    veItemOwnerSet(pg->directions[direction].power,
                   veVariantFloat(&v, limits->power));
    for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
        if (pg->directions[direction].current[i] != NULL) {
            veItemOwnerSet(pg->directions[direction].current[i],
                           veVariantFloat(&v, limits->current[i]));
        }
    }
}
