#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

extern "C" {
#include <powerguard_external_limit.h>
#include <velib/types/variant.h>
#include <velib/types/ve_item_def.h>
#include <velib/utils/ve_item_utils.h>
}

using Paths = std::vector<std::string>;

static std::string const C = "PowerGuard/ExternalLimit/Consumption";
static std::string const P = "PowerGuard/ExternalLimit/Production";
static char const *const NAME = "PowerGuard/ExternalLimit/Name";

static Paths directionPaths(std::string const &prefix, bool power,
                            int phaseCount) {
    Paths paths = {prefix + "/Active", prefix + "/Failsafe/Duration"};
    if (power) {
        paths.push_back(prefix + "/Ac/Power");
        paths.push_back(prefix + "/Failsafe/Ac/Power");
    }
    for (int i = 1; i <= phaseCount; i++) {
        paths.push_back(prefix + "/Ac/L" + std::to_string(i) + "/Current");
        paths.push_back(prefix + "/Failsafe/Ac/L" + std::to_string(i) +
                        "/Current");
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

static Paths sorted(Paths paths) {
    std::sort(paths.begin(), paths.end());
    return paths;
}

static PowerGuardExternalLimitValues values(float power, float l1, float l2,
                                            float l3) {
    PowerGuardExternalLimitValues v = {power, {l1, l2, l3}};
    return v;
}

static PowerGuardExternalLimitState unsetState() {
    PowerGuardExternalLimitState state;
    powerGuardExternalLimitStateInit(&state);
    return state;
}

static PowerGuardExternalLimitState fullState() {
    PowerGuardExternalLimitState state;
    state.active = veTrue;
    state.limit = values(4000, 6, 7, 8);
    state.failsafeDuration = 120;
    state.failsafe = values(2000, 3, 4, 5);
    return state;
}

static bool operator==(PowerGuardExternalLimitValues const &a,
                       PowerGuardExternalLimitValues const &b) {
    return a.power == b.power && a.current[0] == b.current[0] &&
           a.current[1] == b.current[1] && a.current[2] == b.current[2];
}

static bool operator==(PowerGuardExternalLimitState const &a,
                       PowerGuardExternalLimitState const &b) {
    return (a.active != 0) == (b.active != 0) && a.limit == b.limit &&
           a.failsafeDuration == b.failsafeDuration && a.failsafe == b.failsafe;
}

static void PrintTo(PowerGuardExternalLimitState const &s, std::ostream *os) {
    *os << "{active=" << int(s.active) << " power=" << s.limit.power
        << " current=[" << s.limit.current[0] << "," << s.limit.current[1]
        << "," << s.limit.current[2] << "] duration=" << s.failsafeDuration
        << " failsafePower=" << s.failsafe.power << " failsafeCurrent=["
        << s.failsafe.current[0] << "," << s.failsafe.current[1] << ","
        << s.failsafe.current[2] << "]}";
}

/* Order in which the items changed, see record() */
static struct VeItem *changesRoot;
static Paths changes;

static std::string rid(struct VeItem *root, struct VeItem *item) {
    char buf[128];
    veItemRid(root, item, buf, sizeof(buf));
    return buf;
}

static void onItemChanged(struct VeItem *item) {
    changes.push_back(rid(changesRoot, item));
}

class PowerGuardExternalLimitTest : public ::testing::Test {
  protected:
    struct VeItem root;
    PowerGuardExternalLimit pg;
    PowerGuardExternalLimitConfig config;

    void SetUp() override {
        memset(&root, 0, sizeof(root));
        memset(&pg, 0, sizeof(pg));

        memset(&config, 0, sizeof(config));
        config.consumption.power = veTrue;
        config.consumption.phaseCount = 3;

        changesRoot = &root;
        changes.clear();
    }

    void TearDown() override { veItemDeleteBranch(&root); }

    struct VeItem *item(std::string const &path) {
        return veItemByUid(&root, path.c_str());
    }

    VeVariant value(std::string const &path) {
        VeVariant v;
        memset(&v, 0, sizeof(v));
        struct VeItem *i = item(path);
        EXPECT_NE(i, nullptr) << path;
        if (i != nullptr) {
            veItemLocalValue(i, &v);
        }
        return v;
    }

    float floatValue(std::string const &path) {
        VeVariant v = value(path);
        EXPECT_EQ(v.type.tp, VE_FLOAT) << path;
        return v.value.Float;
    }

    sn32 intValue(std::string const &path) {
        VeVariant v = value(path);
        EXPECT_EQ(v.type.tp, VE_SN32) << path;
        return v.value.SN32;
    }

    std::string text(std::string const &path) {
        char buf[64];
        veItemValueFmtString(item(path), buf, sizeof(buf));
        return buf;
    }

    static void collect(struct VeItem *item, void *ctx) {
        auto *self = static_cast<PowerGuardExternalLimitTest *>(ctx);
        /* Empty parents are kept, they have no value */
        if (item->oldest == NULL && veVariantIsValid(&item->variant)) {
            self->mPublished.push_back(rid(&self->root, item));
        }
    }

    Paths published() {
        mPublished.clear();
        if (struct VeItem *i = item("PowerGuard")) {
            veItemForeach(i, collect, this);
        }
        return sorted(mPublished);
    }

    void record(Paths const &paths) {
        for (std::string const &path : paths) {
            veItemSetChanged(item(path), onItemChanged);
        }
    }

    PowerGuardExternalLimitState state(PowerGuardDirection direction) {
        PowerGuardExternalLimitState s;
        powerGuardExternalLimitGetState(&pg, direction, &s);
        return s;
    }

    void setState(PowerGuardDirection direction,
                  PowerGuardExternalLimitState const &s) {
        powerGuardExternalLimitSetState(&pg, direction, &s);
    }

    Paths mPublished;
};

TEST_F(PowerGuardExternalLimitTest, stateInit) {
    PowerGuardExternalLimitState s;
    memset(&s, 0x55, sizeof(s));

    powerGuardExternalLimitStateInit(&s);

    EXPECT_FALSE(s.active);
    EXPECT_EQ(s.limit.power, -1.0f);
    EXPECT_EQ(s.failsafeDuration, 0u);
    EXPECT_EQ(s.failsafe.power, -1.0f);
    for (int i = 0; i < POWERGUARD_MAX_PHASES; i++) {
        EXPECT_EQ(s.limit.current[i], -1.0f);
        EXPECT_EQ(s.failsafe.current[i], -1.0f);
    }
}

TEST_F(PowerGuardExternalLimitTest, initCreatesPathsWithInitialValues) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    EXPECT_EQ(published(), directionPaths(C, true, 3));
    EXPECT_EQ(intValue(C + "/Active"), 0);
    EXPECT_EQ(floatValue(C + "/Ac/Power"), -1.0f);
    EXPECT_EQ(floatValue(C + "/Ac/L3/Current"), -1.0f);
    EXPECT_EQ(intValue(C + "/Failsafe/Duration"), 0);
    EXPECT_EQ(floatValue(C + "/Failsafe/Ac/Power"), -1.0f);
    EXPECT_EQ(floatValue(C + "/Failsafe/Ac/L3/Current"), -1.0f);
}

TEST_F(PowerGuardExternalLimitTest, initPowerOnly) {
    config.consumption.phaseCount = 0;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    EXPECT_EQ(published(), directionPaths(C, true, 0));
}

TEST_F(PowerGuardExternalLimitTest, initCurrentOnly) {
    memset(&config, 0, sizeof(config));
    config.production.phaseCount = 1;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    EXPECT_EQ(published(), directionPaths(P, false, 1));
}

TEST_F(PowerGuardExternalLimitTest, initBothDirections) {
    config.production.power = veTrue;
    config.production.phaseCount = 1;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    Paths expected = directionPaths(C, true, 3);
    Paths production = directionPaths(P, true, 1);
    expected.insert(expected.end(), production.begin(), production.end());
    EXPECT_EQ(published(), sorted(expected));
}

TEST_F(PowerGuardExternalLimitTest, nameOptional) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    EXPECT_EQ(item(NAME), nullptr);
    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "");
    powerGuardExternalLimitSetName(&pg, "EEBUS");
    EXPECT_EQ(item(NAME), nullptr);

    config.name = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitConfigure(&pg, &config));
    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "");

    record({NAME});
    powerGuardExternalLimitSetName(&pg, "EEBUS");
    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "EEBUS");
    EXPECT_EQ(value(NAME).type.tp, VE_STR);
    EXPECT_EQ(text(NAME), "EEBUS");

    /* Same name, no change */
    char same[] = "EEBUS";
    powerGuardExternalLimitSetName(&pg, same);
    EXPECT_EQ(changes, Paths({NAME}));
}

TEST_F(PowerGuardExternalLimitTest, nameCopiedAndTruncated) {
    config.name = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    std::string name(100, 'x');
    powerGuardExternalLimitSetName(&pg, name.c_str());
    name[0] = 'y';

    EXPECT_EQ(std::string(powerGuardExternalLimitGetName(&pg)),
              std::string(POWERGUARD_EXTERNAL_LIMIT_NAME_SIZE - 1, 'x'));

    /* Same long name, no change */
    record({NAME});
    powerGuardExternalLimitSetName(&pg, std::string(100, 'x').c_str());
    EXPECT_EQ(changes, Paths());
}

TEST_F(PowerGuardExternalLimitTest, nameTruncatedAtUtf8Boundary) {
    config.name = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    std::string e = "\xC3\xA9";        /* é, 2 bytes */
    std::string euro = "\xE2\x82\xAC"; /* €, 3 bytes */
    std::string name;

    /* 64 bytes, the last é doesn't fit */
    for (int i = 0; i < 32; i++) {
        name += e;
    }
    powerGuardExternalLimitSetName(&pg, name.c_str());
    EXPECT_EQ(std::string(powerGuardExternalLimitGetName(&pg)),
              name.substr(0, 62));

    /* 62 bytes + €, which would be cut after 1 byte */
    powerGuardExternalLimitSetName(&pg, (name.substr(0, 62) + euro).c_str());
    EXPECT_EQ(std::string(powerGuardExternalLimitGetName(&pg)),
              name.substr(0, 62));

    /* 60 bytes + €, which fits exactly */
    std::string fits = std::string(60, 'x') + euro;
    powerGuardExternalLimitSetName(&pg, (fits + "x").c_str());
    EXPECT_EQ(std::string(powerGuardExternalLimitGetName(&pg)), fits);

    /* Not UTF-8, only continuation bytes: nothing is kept */
    powerGuardExternalLimitSetName(&pg, std::string(100, '\x80').c_str());
    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "");
}

TEST_F(PowerGuardExternalLimitTest, nameResetWhenRecreated) {
    config.name = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    powerGuardExternalLimitSetName(&pg, "EEBUS");

    config.name = veFalse;
    ASSERT_TRUE(powerGuardExternalLimitConfigure(&pg, &config));
    config.name = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitConfigure(&pg, &config));

    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "");
}

TEST_F(PowerGuardExternalLimitTest, initRejectsInvalidConfig) {
    config.consumption.phaseCount = 4;
    EXPECT_FALSE(powerGuardExternalLimitInit(&pg, &root, &config));
    EXPECT_EQ(item("PowerGuard"), nullptr);

    config.consumption.phaseCount = 0;
    config.production.phaseCount = 4;
    EXPECT_FALSE(powerGuardExternalLimitInit(&pg, &root, &config));
    EXPECT_EQ(item("PowerGuard"), nullptr);
}

TEST_F(PowerGuardExternalLimitTest, initRejectsMissingRoot) {
    EXPECT_FALSE(powerGuardExternalLimitInit(&pg, NULL, &config));
}

TEST_F(PowerGuardExternalLimitTest, writeRejected) {
    config.name = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    VeVariant v;

    for (std::string const &path : published()) {
        EXPECT_FALSE(veItemSet(item(path), veVariantFloat(&v, 1000))) << path;
        EXPECT_FALSE(veItemSet(item(path), veVariantSn32(&v, 1))) << path;
    }
    EXPECT_FALSE(veItemSet(item(NAME), veVariantStr(&v, "x")));

    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), unsetState());
    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "");

    /* A rejected write must not make velib send the pending changes on the
     * next owner change, that would split a setState over several
     * ItemsChanged */
    for (std::string const &path : published()) {
        EXPECT_FALSE(item(path)->sendPendingOnNextChange) << path;
    }
    EXPECT_FALSE(item(NAME)->sendPendingOnNextChange);
}

TEST_F(PowerGuardExternalLimitTest, getState) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), unsetState());

    setState(POWERGUARD_CONSUMPTION, fullState());

    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), fullState());
    EXPECT_EQ(intValue(C + "/Active"), 1);
    EXPECT_EQ(floatValue(C + "/Ac/Power"), 4000.0f);
    EXPECT_EQ(floatValue(C + "/Ac/L2/Current"), 7.0f);
    EXPECT_EQ(intValue(C + "/Failsafe/Duration"), 120);
    EXPECT_EQ(floatValue(C + "/Failsafe/Ac/Power"), 2000.0f);
    EXPECT_EQ(floatValue(C + "/Failsafe/Ac/L3/Current"), 5.0f);
}

TEST_F(PowerGuardExternalLimitTest, activeAnyNonZeroValue) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    VeVariant v;

    veItemOwnerSet(item(C + "/Active"), veVariantSn32(&v, -1));

    EXPECT_TRUE(state(POWERGUARD_CONSUMPTION).active);
}

TEST_F(PowerGuardExternalLimitTest, unsupportedDirectionReadsUnset) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    EXPECT_EQ(state(POWERGUARD_PRODUCTION), unsetState());
}

TEST_F(PowerGuardExternalLimitTest, setStateIgnoresMissingPaths) {
    config.consumption.phaseCount = 0;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    setState(POWERGUARD_CONSUMPTION, fullState());

    PowerGuardExternalLimitState expected = fullState();
    expected.limit = values(4000, -1, -1, -1);
    expected.failsafe = values(2000, -1, -1, -1);
    EXPECT_EQ(published(), directionPaths(C, true, 0));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), expected);
}

/* Failsafe first, then the limit, then Active */
TEST_F(PowerGuardExternalLimitTest, setStateOrderActivating) {
    config.consumption.phaseCount = 1;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    record(published());

    setState(POWERGUARD_CONSUMPTION, fullState());

    EXPECT_EQ(changes,
              Paths({C + "/Failsafe/Duration", C + "/Failsafe/Ac/Power",
                     C + "/Failsafe/Ac/L1/Current", C + "/Ac/Power",
                     C + "/Ac/L1/Current", C + "/Active"}));
}

/* Active first, then the failsafe, then the limit */
TEST_F(PowerGuardExternalLimitTest, setStateOrderDeactivating) {
    config.consumption.phaseCount = 1;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    setState(POWERGUARD_CONSUMPTION, fullState());
    record(published());

    setState(POWERGUARD_CONSUMPTION, unsetState());

    EXPECT_EQ(changes,
              Paths({C + "/Active", C + "/Failsafe/Duration",
                     C + "/Failsafe/Ac/Power", C + "/Failsafe/Ac/L1/Current",
                     C + "/Ac/Power", C + "/Ac/L1/Current"}));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), unsetState());
}

TEST_F(PowerGuardExternalLimitTest, setActive) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    powerGuardExternalLimitSetActive(&pg, POWERGUARD_CONSUMPTION, veTrue);
    EXPECT_EQ(intValue(C + "/Active"), 1);
    powerGuardExternalLimitSetActive(&pg, POWERGUARD_CONSUMPTION, veFalse);
    EXPECT_EQ(intValue(C + "/Active"), 0);
}

TEST_F(PowerGuardExternalLimitTest,
       ownerUpdatesIgnoredForUnsupportedDirection) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    setState(POWERGUARD_PRODUCTION, fullState());
    powerGuardExternalLimitSetActive(&pg, POWERGUARD_PRODUCTION, veTrue);

    EXPECT_EQ(published(), directionPaths(C, true, 3));
}

TEST_F(PowerGuardExternalLimitTest, durationType) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    PowerGuardExternalLimitState s = unsetState();
    s.failsafeDuration = 0xFFFFFFFF;
    setState(POWERGUARD_CONSUMPTION, s);

    /* Clamped, 0x7FFFFFFF would be published as invalid */
    EXPECT_EQ(intValue(C + "/Failsafe/Duration"), 0x7FFFFFFE);
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION).failsafeDuration, 0x7FFFFFFEu);

    s.failsafeDuration = POWERGUARD_EXTERNAL_LIMIT_DURATION_MAX;
    setState(POWERGUARD_CONSUMPTION, s);
    EXPECT_EQ(intValue(C + "/Failsafe/Duration"), 0x7FFFFFFE);
    EXPECT_EQ(value(C + "/Active").type.tp, VE_SN32);
    EXPECT_EQ(value(C + "/Ac/Power").type.tp, VE_FLOAT);
}

TEST_F(PowerGuardExternalLimitTest, text) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    setState(POWERGUARD_CONSUMPTION, fullState());

    EXPECT_EQ(text(C + "/Ac/Power"), "4000W");
    EXPECT_EQ(text(C + "/Ac/L1/Current"), "6.0A");
    EXPECT_EQ(text(C + "/Failsafe/Duration"), "120s");
    EXPECT_EQ(text(C + "/Failsafe/Ac/Power"), "2000W");
    EXPECT_EQ(text(C + "/Failsafe/Ac/L1/Current"), "3.0A");
}

TEST_F(PowerGuardExternalLimitTest, reconfigureKeepsRemainingValues) {
    config.name = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    setState(POWERGUARD_CONSUMPTION, fullState());
    powerGuardExternalLimitSetName(&pg, "EEBUS");

    config.consumption.phaseCount = 1;
    ASSERT_TRUE(powerGuardExternalLimitConfigure(&pg, &config));

    PowerGuardExternalLimitState expected = fullState();
    expected.limit = values(4000, 6, -1, -1);
    expected.failsafe = values(2000, 3, -1, -1);
    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "EEBUS");
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), expected);
}

TEST_F(PowerGuardExternalLimitTest, reconfigureAddsPathsWithInitialValues) {
    config.consumption.phaseCount = 0;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    setState(POWERGUARD_CONSUMPTION, fullState());

    config.consumption.phaseCount = 3;
    ASSERT_TRUE(powerGuardExternalLimitConfigure(&pg, &config));

    PowerGuardExternalLimitState expected = fullState();
    expected.limit = values(4000, -1, -1, -1);
    expected.failsafe = values(2000, -1, -1, -1);
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), expected);
}

TEST_F(PowerGuardExternalLimitTest, reconfigureRemovesDirection) {
    config.production.power = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    memset(&config.consumption, 0, sizeof(config.consumption));
    ASSERT_TRUE(powerGuardExternalLimitConfigure(&pg, &config));

    EXPECT_EQ(published(), directionPaths(P, true, 0));
}

/* Items which were invalidated, see removedPathsInvalidatedFirst */
static Paths invalidated;

static void onInvalidated(struct VeItem *item) {
    VeVariant v;
    if (!veVariantIsValid(veItemLocalValue(item, &v))) {
        invalidated.push_back(rid(changesRoot, item));
    }
}

/* D-Bus has no signal for a removed path. velib invalidates the item before
 * removing it and sends that, which is what PowerGuard sees. */
TEST_F(PowerGuardExternalLimitTest, removedPathsInvalidatedFirst) {
    config.consumption.phaseCount = 1;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    setState(POWERGUARD_CONSUMPTION, fullState());
    for (std::string const &path : published()) {
        veItemSetChanged(item(path), onInvalidated);
    }
    invalidated.clear();

    powerGuardExternalLimitRemove(&pg);

    EXPECT_EQ(invalidated,
              Paths({C + "/Active", C + "/Ac/Power", C + "/Ac/L1/Current",
                     C + "/Failsafe/Duration", C + "/Failsafe/Ac/Power",
                     C + "/Failsafe/Ac/L1/Current"}));
}

TEST_F(PowerGuardExternalLimitTest, reconfigureInvalidChangesNothing) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    setState(POWERGUARD_CONSUMPTION, fullState());

    config.consumption.phaseCount = 4;
    EXPECT_FALSE(powerGuardExternalLimitConfigure(&pg, &config));

    EXPECT_EQ(published(), directionPaths(C, true, 3));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), fullState());
}

TEST_F(PowerGuardExternalLimitTest, reconfigureBeforeInitFails) {
    EXPECT_FALSE(powerGuardExternalLimitConfigure(&pg, &config));
}

TEST_F(PowerGuardExternalLimitTest, removeOnlyRemovesExternalLimitPaths) {
    VeVariant v;
    veItemCreateBasic(&root, "Mgmt/ProcessName", veVariantStr(&v, "test"));
    config.name = veTrue;
    config.production.power = veTrue;
    config.production.phaseCount = 3;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));

    powerGuardExternalLimitRemove(&pg);

    EXPECT_EQ(published(), Paths());
    EXPECT_NE(item("Mgmt/ProcessName"), nullptr);
}

TEST_F(PowerGuardExternalLimitTest, invalidatedValuesAreUnset) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    setState(POWERGUARD_CONSUMPTION, fullState());

    veItemInvalidate(item(C + "/Active"));
    veItemInvalidate(item(C + "/Ac/Power"));
    veItemInvalidate(item(C + "/Failsafe/Duration"));

    PowerGuardExternalLimitState s = state(POWERGUARD_CONSUMPTION);
    EXPECT_FALSE(s.active);
    EXPECT_EQ(s.limit.power, -1.0f);
    EXPECT_EQ(s.failsafeDuration, 0u);
}

/* Only possible when the service writes the items directly, bypassing the
 * library */
TEST_F(PowerGuardExternalLimitTest, nonNumericStoredValueIsUnset) {
    config.name = veTrue;
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    VeVariant v;

    veItemOwnerSet(item(C + "/Active"), veVariantStr(&v, "1"));
    veItemOwnerSet(item(C + "/Ac/Power"), veVariantStr(&v, "3000"));
    veItemOwnerSet(item(C + "/Failsafe/Duration"), veVariantUn32(&v, 60));
    veItemOwnerSet(item(NAME), veVariantSn32(&v, 5));

    EXPECT_EQ(state(POWERGUARD_CONSUMPTION), unsetState());
    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "");

    veItemOwnerSet(item(NAME), veVariantStr(&v, NULL));
    EXPECT_STREQ(powerGuardExternalLimitGetName(&pg), "");

    veItemOwnerSet(item(C + "/Failsafe/Duration"), veVariantSn32(&v, -5));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION).failsafeDuration, 0u);
}

/* Only possible when the service writes the items directly, bypassing the
 * library */
TEST_F(PowerGuardExternalLimitTest, invalidStoredDurationIsZero) {
    ASSERT_TRUE(powerGuardExternalLimitInit(&pg, &root, &config));
    VeVariant v;

    veItemOwnerSet(item(C + "/Failsafe/Duration"), veVariantSn32(&v, -5));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION).failsafeDuration, 0u);
    veItemOwnerSet(item(C + "/Failsafe/Duration"),
                   veVariantSn32(&v, 0x7FFFFFFF));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION).failsafeDuration, 0u);
    veItemOwnerSet(item(C + "/Failsafe/Duration"), veVariantFloat(&v, 1.5f));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION).failsafeDuration, 0u);

    veItemOwnerSet(item(C + "/Failsafe/Duration"),
                   veVariantSn32(&v, POWERGUARD_EXTERNAL_LIMIT_DURATION_MAX));
    EXPECT_EQ(state(POWERGUARD_CONSUMPTION).failsafeDuration,
              POWERGUARD_EXTERNAL_LIMIT_DURATION_MAX);
}
