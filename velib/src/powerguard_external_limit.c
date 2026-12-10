#include <stdio.h>
#include <string.h>

#include <powerguard_external_limit.h>
#include <velib/types/variant.h>
#include <velib/utils/ve_item_utils.h>

static char const *const directionNames[POWERGUARD_DIRECTION_COUNT] = {
    [POWERGUARD_CONSUMPTION] = "Consumption",
    [POWERGUARD_PRODUCTION] = "Production",
};

static PowerGuardExternalLimitDirectionConfig const *
directionConfig(PowerGuardExternalLimitConfig const *config,
                PowerGuardDirection direction) {
    return direction == POWERGUARD_CONSUMPTION ? &config->consumption
                                               : &config->production;
}

static veBool isConfigValid(PowerGuardExternalLimitConfig const *config) {
    return config->consumption.phaseCount <= POWERGUARD_MAX_PHASES &&
           config->production.phaseCount <= POWERGUARD_MAX_PHASES;
}

/* Only the owner sets the paths */
static veBool rejectWrite(struct VeItem *item, void *ctx, VeVariant *variant) {
    (void)item;
    (void)ctx;
    (void)variant;
    return veFalse;
}

/*
 * Creates the item when wanted and missing, deletes it when not wanted.
 * Parents left empty are intentionally kept.
 */
static void ensureItem(PowerGuardExternalLimit *pg, struct VeItem **item,
                       veBool wanted, char const *path, VeVariant *initial,
                       VeVariantUnitFmt const *unit) {
    if (!wanted) {
        if (*item != NULL) {
            veItemDeleteBranch(*item);
            *item = NULL;
        }
        return;
    }
    if (*item != NULL) {
        return;
    }

    *item = veItemCreateQuantity(pg->root, path, initial, unit);
    veItemSetSetter(*item, rejectWrite, NULL);
    /* Otherwise a rejected SetValue makes velib send the pending changes on
     * the item's next change, splitting a setState over several
     * ItemsChanged */
    veItemSendPendingChangesOnSetValue(*item, veFalse);
}

static void
applyValues(PowerGuardExternalLimit *pg,
            PowerGuardExternalLimitValueItems *items, char const *prefix,
            PowerGuardExternalLimitDirectionConfig const *dirConfig) {
    char path[80];
    VeVariant v;

    snprintf(path, sizeof(path), "%s/Ac/Power", prefix);
    ensureItem(pg, &items->power, dirConfig->power, path,
               veVariantFloat(&v, POWERGUARD_LIMIT_UNSET), &veUnitWatt);

    for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
        snprintf(path, sizeof(path), "%s/Ac/L%d/Current", prefix, i + 1);
        ensureItem(pg, &items->current[i], i < dirConfig->phaseCount, path,
                   veVariantFloat(&v, POWERGUARD_LIMIT_UNSET), &veUnitAmps1Dec);
    }
}

static void
applyDirection(PowerGuardExternalLimit *pg, PowerGuardDirection direction,
               PowerGuardExternalLimitDirectionConfig const *dirConfig) {
    veBool supported = dirConfig->power || dirConfig->phaseCount > 0;
    char prefix[48];
    char path[80];
    VeVariant v;

    snprintf(prefix, sizeof(prefix), "PowerGuard/ExternalLimit/%s",
             directionNames[direction]);

    /* Active first, so that a removed direction is no longer active before
     * its values disappear */
    snprintf(path, sizeof(path), "%s/Active", prefix);
    ensureItem(pg, &pg->directions[direction].active, supported, path,
               veVariantSn32(&v, 0), &veUnitNone);

    applyValues(pg, &pg->directions[direction].limit, prefix, dirConfig);

    snprintf(path, sizeof(path), "%s/Failsafe/Duration", prefix);
    ensureItem(pg, &pg->directions[direction].duration, supported, path,
               veVariantSn32(&v, 0), &veUnitSeconds);

    snprintf(path, sizeof(path), "%s/Failsafe", prefix);
    applyValues(pg, &pg->directions[direction].failsafe, path, dirConfig);
}

static void applyName(PowerGuardExternalLimit *pg, veBool wanted) {
    VeVariant v;

    if (wanted && pg->name == NULL) {
        pg->nameValue[0] = '\0';
    }
    ensureItem(pg, &pg->name, wanted, "PowerGuard/ExternalLimit/Name",
               veVariantStr(&v, pg->nameValue), &veUnitNone);
}

static veBool numericValue(struct VeItem *item, VeVariant *v) {
    if (item == NULL) {
        return veFalse;
    }

    veItemLocalValue(item, v);
    return veVariantIsValid(v) && veVariantIsNumeric(v);
}

static float itemFloat(struct VeItem *item) {
    VeVariant v;

    if (!numericValue(item, &v)) {
        return POWERGUARD_LIMIT_UNSET;
    }
    veVariantToFloat(&v);
    return v.value.Float;
}

static veBool itemActive(struct VeItem *item) {
    VeVariant v;

    if (!numericValue(item, &v)) {
        return veFalse;
    }
    veVariantToFloat(&v);
    return v.value.Float != 0;
}

/* Other types or negative values can only be stored bypassing the helper,
 * read as 0 */
static un32 itemDuration(struct VeItem *item) {
    VeVariant v;

    if (!numericValue(item, &v) || v.type.tp != VE_SN32 || v.value.SN32 < 0) {
        return 0;
    }
    return (un32)v.value.SN32;
}

static void getValues(PowerGuardExternalLimitValueItems const *items,
                      PowerGuardExternalLimitValues *out) {
    out->power = itemFloat(items->power);
    for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
        out->current[i] = itemFloat(items->current[i]);
    }
}

static void set(struct VeItem *item, VeVariant *v) {
    if (item != NULL) {
        veItemOwnerSet(item, v);
    }
}

static void setValues(PowerGuardExternalLimitValueItems const *items,
                      PowerGuardExternalLimitValues const *values) {
    VeVariant v;

    set(items->power, veVariantFloat(&v, values->power));
    for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
        set(items->current[i], veVariantFloat(&v, values->current[i]));
    }
}

static void unsetValues(PowerGuardExternalLimitValues *values) {
    values->power = POWERGUARD_LIMIT_UNSET;
    for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
        values->current[i] = POWERGUARD_LIMIT_UNSET;
    }
}

void powerGuardExternalLimitStateInit(PowerGuardExternalLimitState *state) {
    state->active = veFalse;
    unsetValues(&state->limit);
    state->failsafeDuration = 0;
    unsetValues(&state->failsafe);
}

veBool
powerGuardExternalLimitInit(PowerGuardExternalLimit *pg, struct VeItem *root,
                            PowerGuardExternalLimitConfig const *config) {
    memset(pg, 0, sizeof(*pg));

    pg->root = root;
    return powerGuardExternalLimitConfigure(pg, config);
}

veBool
powerGuardExternalLimitConfigure(PowerGuardExternalLimit *pg,
                                 PowerGuardExternalLimitConfig const *config) {
    if (pg->root == NULL || !isConfigValid(config)) {
        return veFalse;
    }

    applyName(pg, config->name);
    for (int d = 0; d < POWERGUARD_DIRECTION_COUNT; d++) {
        applyDirection(pg, (PowerGuardDirection)d,
                       directionConfig(config, (PowerGuardDirection)d));
    }
    return veTrue;
}

void powerGuardExternalLimitRemove(PowerGuardExternalLimit *pg) {
    PowerGuardExternalLimitConfig none;

    memset(&none, 0, sizeof(none));
    powerGuardExternalLimitConfigure(pg, &none);
}

char const *powerGuardExternalLimitGetName(PowerGuardExternalLimit const *pg) {
    VeVariant v;

    if (pg->name == NULL) {
        return "";
    }

    veItemLocalValue(pg->name, &v);
    if (v.type.tp != VE_STR || v.value.Ptr == NULL) {
        return "";
    }
    return v.value.Ptr;
}

/* Copies name into dst, truncated before a whole UTF-8 character, as D-Bus
 * rejects strings which aren't valid UTF-8 */
static void copyName(char *dst, size_t size, char const *name) {
    size_t len = strlen(name);

    if (len >= size) {
        len = size - 1;
        /* name[len] is the first byte cut off. While it continues a
         * character, that character is dropped as a whole. */
        while (len > 0 && ((unsigned char)name[len] & 0xC0) == 0x80) {
            len--;
        }
    }
    memcpy(dst, name, len);
    dst[len] = '\0';
}

void powerGuardExternalLimitSetName(PowerGuardExternalLimit *pg,
                                    char const *name) {
    char truncated[sizeof(pg->nameValue)];
    VeVariant v;

    if (pg->name == NULL) {
        return;
    }

    /* Compared once truncated, so a long name isn't published again */
    copyName(truncated, sizeof(truncated), name);
    if (strcmp(powerGuardExternalLimitGetName(pg), truncated) == 0) {
        return;
    }

    memcpy(pg->nameValue, truncated, sizeof(truncated));
    /* The item already points to nameValue, so it would not see a change */
    veItemOwnerSetForceChanged(pg->name, veVariantStr(&v, pg->nameValue));
}

void powerGuardExternalLimitGetState(PowerGuardExternalLimit const *pg,
                                     PowerGuardDirection direction,
                                     PowerGuardExternalLimitState *out) {
    out->active = itemActive(pg->directions[direction].active);
    getValues(&pg->directions[direction].limit, &out->limit);
    out->failsafeDuration = itemDuration(pg->directions[direction].duration);
    getValues(&pg->directions[direction].failsafe, &out->failsafe);
}

void powerGuardExternalLimitSetState(
    PowerGuardExternalLimit *pg, PowerGuardDirection direction,
    PowerGuardExternalLimitState const *state) {
    VeVariant v;
    un32 duration;

    if (!state->active) {
        set(pg->directions[direction].active, veVariantSn32(&v, 0));
    }

    duration = state->failsafeDuration;
    if (duration > POWERGUARD_EXTERNAL_LIMIT_DURATION_MAX) {
        duration = POWERGUARD_EXTERNAL_LIMIT_DURATION_MAX;
    }
    set(pg->directions[direction].duration, veVariantSn32(&v, (sn32)duration));
    setValues(&pg->directions[direction].failsafe, &state->failsafe);
    setValues(&pg->directions[direction].limit, &state->limit);

    if (state->active) {
        set(pg->directions[direction].active, veVariantSn32(&v, 1));
    }
}

void powerGuardExternalLimitSetActive(PowerGuardExternalLimit *pg,
                                      PowerGuardDirection direction,
                                      veBool active) {
    VeVariant v;

    set(pg->directions[direction].active, veVariantSn32(&v, active ? 1 : 0));
}
