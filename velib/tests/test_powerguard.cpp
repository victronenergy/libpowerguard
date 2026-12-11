#include "fff.h"
#include <gtest/gtest.h>

extern "C" {
#include <powerguard.h>
#include <string>
#include <vector>
#include <velib/types/variant.h>
#include <velib/types/ve_item_def.h>
#include <velib/utils/ve_item_utils.h>
}

DEFINE_FFF_GLOBALS;

FAKE_VALUE_FUNC4(veBool, onChange, PowerGuardDirection, PowerGuardField,
                 PowerGuardLimits const *, void *);
FAKE_VALUE_FUNC4(veBool, onChangeOther, PowerGuardDirection, PowerGuardField,
                 PowerGuardLimits const *, void *);

/* The proposed pointer is only valid during the callback, keep a copy */
static PowerGuardLimits lastProposed;

static veBool recordProposed(PowerGuardDirection, PowerGuardField,
                             PowerGuardLimits const *proposed, void *) {
    lastProposed = *proposed;
    return onChange_fake.return_val;
}

static int consumptionCtx;
static int productionCtx;

class PowerGuardTest : public ::testing::Test {
  protected:
    struct VeItem root;
    PowerGuard pg;
    PowerGuardConfig config;

    void SetUp() override {
        RESET_FAKE(onChange);
        RESET_FAKE(onChangeOther);
        FFF_RESET_HISTORY();
        onChange_fake.return_val = veTrue;
        onChange_fake.custom_fake = recordProposed;
        onChangeOther_fake.return_val = veTrue;
        memset(&lastProposed, 0, sizeof(lastProposed));

        memset(&root, 0, sizeof(root));
        memset(&pg, 0, sizeof(pg));

        memset(&config, 0, sizeof(config));
        config.consumption.phaseCount = 3;
        config.consumption.onChange = onChange;
        config.consumption.ctx = &consumptionCtx;
    }

    void TearDown() override {
        powerGuardDeinit(&pg);
        veItemDeleteBranch(&root);
    }

    struct VeItem *item(char const *path) { return veItemByUid(&root, path); }

    float floatValue(char const *path) {
        VeVariant v;
        veItemLocalValue(item(path), &v);
        EXPECT_EQ(v.type.tp, VE_FLOAT);
        return v.value.Float;
    }

    sn32 intValue(char const *path) {
        VeVariant v;
        veItemLocalValue(item(path), &v);
        EXPECT_EQ(v.type.tp, VE_SN32);
        return v.value.SN32;
    }

    /* Simulates a write coming from D-Bus */
    veBool writeFloat(char const *path, float value) {
        VeVariant v;
        return veItemSet(item(path), veVariantFloat(&v, value));
    }

    veBool writeInt(char const *path, sn32 value) {
        VeVariant v;
        return veItemSet(item(path), veVariantSn32(&v, value));
    }
};

TEST_F(PowerGuardTest, initCreatesPathsWithInitialValues) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_EQ(intValue("PowerGuard/Consumption/Active"), 0);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/Power"), -1.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L1/Current"), -1.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L2/Current"), -1.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L3/Current"), -1.0f);

    EXPECT_EQ(item("PowerGuard/Production"), nullptr);
    EXPECT_EQ(onChange_fake.call_count, 0u);
}

TEST_F(PowerGuardTest, initSinglePhase) {
    config.consumption.phaseCount = 1;
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_NE(item("PowerGuard/Consumption/Active"), nullptr);
    EXPECT_NE(item("PowerGuard/Consumption/Ac/Power"), nullptr);
    EXPECT_NE(item("PowerGuard/Consumption/Ac/L1/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L2"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L3"), nullptr);
}

TEST_F(PowerGuardTest, initBothDirections) {
    config.production.phaseCount = 1;
    config.production.onChange = onChangeOther;
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_NE(item("PowerGuard/Consumption/Ac/L3/Current"), nullptr);
    EXPECT_EQ(intValue("PowerGuard/Production/Active"), 0);
    EXPECT_EQ(floatValue("PowerGuard/Production/Ac/Power"), -1.0f);
    EXPECT_EQ(floatValue("PowerGuard/Production/Ac/L1/Current"), -1.0f);
    EXPECT_EQ(item("PowerGuard/Production/Ac/L2"), nullptr);
}

TEST_F(PowerGuardTest, initRejectsTooManyPhases) {
    config.consumption.phaseCount = 4;
    EXPECT_FALSE(powerGuardInit(&pg, &root, &config));
    EXPECT_EQ(item("PowerGuard"), nullptr);
}

TEST_F(PowerGuardTest, initRejectsMissingCallback) {
    config.consumption.onChange = NULL;
    EXPECT_FALSE(powerGuardInit(&pg, &root, &config));
    EXPECT_EQ(item("PowerGuard"), nullptr);
}

TEST_F(PowerGuardTest, initRejectsMissingRoot) {
    EXPECT_FALSE(powerGuardInit(&pg, NULL, &config));
}

TEST_F(PowerGuardTest, unsupportedDirectionDoesNotNeedCallback) {
    config.production.phaseCount = 0;
    config.production.onChange = NULL;
    EXPECT_TRUE(powerGuardInit(&pg, &root, &config));
}

TEST_F(PowerGuardTest, writeAccepted) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/Power", 3000.0f));

    ASSERT_EQ(onChange_fake.call_count, 1u);
    EXPECT_EQ(onChange_fake.arg0_val, POWERGUARD_CONSUMPTION);
    EXPECT_EQ(onChange_fake.arg1_val, POWERGUARD_FIELD_POWER);
    EXPECT_EQ(onChange_fake.arg3_val, &consumptionCtx);
    EXPECT_FALSE(lastProposed.active);
    EXPECT_EQ(lastProposed.power, 3000.0f);
    EXPECT_EQ(lastProposed.current[0], -1.0f);
    EXPECT_EQ(lastProposed.current[1], -1.0f);
    EXPECT_EQ(lastProposed.current[2], -1.0f);

    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/Power"), 3000.0f);
}

TEST_F(PowerGuardTest, writeRejected) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    onChange_fake.return_val = veFalse;

    EXPECT_FALSE(writeFloat("PowerGuard/Consumption/Ac/L2/Current", 10.0f));

    ASSERT_EQ(onChange_fake.call_count, 1u);
    EXPECT_EQ(onChange_fake.arg1_val, POWERGUARD_FIELD_L2_CURRENT);
    EXPECT_EQ(lastProposed.current[1], 10.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L2/Current"), -1.0f);
}

TEST_F(PowerGuardTest, proposedContainsOtherPaths) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/Power", 3000.0f));
    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/L1/Current", 16.0f));
    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/L3/Current", 6.0f));
    EXPECT_TRUE(writeInt("PowerGuard/Consumption/Active", 1));

    ASSERT_EQ(onChange_fake.call_count, 4u);
    EXPECT_EQ(onChange_fake.arg1_val, POWERGUARD_FIELD_ACTIVE);
    EXPECT_TRUE(lastProposed.active);
    EXPECT_EQ(lastProposed.power, 3000.0f);
    EXPECT_EQ(lastProposed.current[0], 16.0f);
    EXPECT_EQ(lastProposed.current[1], -1.0f);
    EXPECT_EQ(lastProposed.current[2], 6.0f);
}

TEST_F(PowerGuardTest, activeAnyNonZeroValue) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_TRUE(writeInt("PowerGuard/Consumption/Active", 5));
    EXPECT_TRUE(lastProposed.active);
    EXPECT_EQ(intValue("PowerGuard/Consumption/Active"), 5);

    EXPECT_TRUE(writeInt("PowerGuard/Consumption/Active", 0));
    EXPECT_FALSE(lastProposed.active);
    EXPECT_EQ(intValue("PowerGuard/Consumption/Active"), 0);
}

TEST_F(PowerGuardTest, activeWrittenAsDoubleIsStoredAsInt) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Active", 1.0f));
    EXPECT_EQ(intValue("PowerGuard/Consumption/Active"), 1);
}

TEST_F(PowerGuardTest, limitWrittenAsIntIsStoredAsFloat) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_TRUE(writeInt("PowerGuard/Consumption/Ac/Power", 2000));
    EXPECT_EQ(lastProposed.power, 2000.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/Power"), 2000.0f);
}

TEST_F(PowerGuardTest, nonNumericWriteRejected) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    VeVariant v;

    EXPECT_FALSE(veItemSet(item("PowerGuard/Consumption/Ac/Power"),
                           veVariantStr(&v, "1000")));
    EXPECT_FALSE(veItemSet(item("PowerGuard/Consumption/Ac/Power"),
                           veVariantInvalidType(&v, VE_FLOAT)));

    EXPECT_EQ(onChange_fake.call_count, 0u);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/Power"), -1.0f);
}

/* velib frees removed items right away, so unlike veutil no write can reach a
 * removed item. Still, an item the PowerGuard doesn't know is rejected. */
TEST_F(PowerGuardTest, writeToUnknownItemRejected) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    struct VeItem const *known = item("PowerGuard/Consumption/Ac/Power");
    struct VeItem unknown;
    VeVariant v;

    memset(&unknown, 0, sizeof(unknown));
    veItemSetSetter(&unknown, known->setFun, known->setCtx);

    EXPECT_FALSE(veItemSet(&unknown, veVariantFloat(&v, 1000.0f)));
    EXPECT_EQ(onChange_fake.call_count, 0u);
}

TEST_F(PowerGuardTest, productionUsesItsOwnCallback) {
    config.production.phaseCount = 1;
    config.production.onChange = onChangeOther;
    config.production.ctx = &productionCtx;
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    EXPECT_TRUE(writeFloat("PowerGuard/Production/Ac/Power", 500.0f));

    EXPECT_EQ(onChange_fake.call_count, 0u);
    ASSERT_EQ(onChangeOther_fake.call_count, 1u);
    EXPECT_EQ(onChangeOther_fake.arg0_val, POWERGUARD_PRODUCTION);
    EXPECT_EQ(onChangeOther_fake.arg1_val, POWERGUARD_FIELD_POWER);
    EXPECT_EQ(onChangeOther_fake.arg3_val, &productionCtx);
    EXPECT_EQ(floatValue("PowerGuard/Production/Ac/Power"), 500.0f);
}

TEST_F(PowerGuardTest, reconfigureFewerPhasesKeepsRemainingValues) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    writeInt("PowerGuard/Consumption/Active", 1);
    writeFloat("PowerGuard/Consumption/Ac/Power", 3000.0f);
    writeFloat("PowerGuard/Consumption/Ac/L1/Current", 16.0f);
    writeFloat("PowerGuard/Consumption/Ac/L2/Current", 16.0f);
    onChange_fake.call_count = 0;

    config.consumption.phaseCount = 1;
    ASSERT_TRUE(powerGuardConfigure(&pg, &config));

    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L2/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L3/Current"), nullptr);
    EXPECT_EQ(intValue("PowerGuard/Consumption/Active"), 1);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/Power"), 3000.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L1/Current"), 16.0f);
    EXPECT_EQ(onChange_fake.call_count, 0u);
}

TEST_F(PowerGuardTest, reconfigureMorePhasesAddsInitialValues) {
    config.consumption.phaseCount = 1;
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    writeFloat("PowerGuard/Consumption/Ac/L1/Current", 16.0f);

    config.consumption.phaseCount = 3;
    ASSERT_TRUE(powerGuardConfigure(&pg, &config));

    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L1/Current"), 16.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L2/Current"), -1.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L3/Current"), -1.0f);

    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/L3/Current", 8.0f));
    EXPECT_EQ(onChange_fake.arg1_val, POWERGUARD_FIELD_L3_CURRENT);
    EXPECT_EQ(lastProposed.current[0], 16.0f);
    EXPECT_EQ(lastProposed.current[2], 8.0f);
}

TEST_F(PowerGuardTest, reconfigureRemovesDirection) {
    config.production.phaseCount = 1;
    config.production.onChange = onChangeOther;
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    config.consumption.phaseCount = 0;
    ASSERT_TRUE(powerGuardConfigure(&pg, &config));

    EXPECT_EQ(item("PowerGuard/Consumption/Active"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/Power"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L1/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L2/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L3/Current"), nullptr);
    EXPECT_NE(item("PowerGuard/Production/Active"), nullptr);

    config.production.phaseCount = 0;
    ASSERT_TRUE(powerGuardConfigure(&pg, &config));

    EXPECT_EQ(item("PowerGuard/Production/Active"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production/Ac/Power"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production/Ac/L1/Current"), nullptr);
}

/* Items which were invalidated, see removedPathsInvalidatedFirst */
static struct VeItem *invalidatedRoot;
static std::vector<std::string> invalidated;

static void onInvalidated(struct VeItem *item) {
    VeVariant v;
    char buf[128];

    if (!veVariantIsValid(veItemLocalValue(item, &v))) {
        veItemRid(invalidatedRoot, item, buf, sizeof(buf));
        invalidated.push_back(buf);
    }
}

/* D-Bus has no signal for a removed path. velib invalidates the item before
 * removing it and sends that, which is what PowerGuard sees. */
TEST_F(PowerGuardTest, removedPathsInvalidatedFirst) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    std::vector<std::string> paths = {"PowerGuard/Consumption/Active",
                                      "PowerGuard/Consumption/Ac/Power",
                                      "PowerGuard/Consumption/Ac/L1/Current",
                                      "PowerGuard/Consumption/Ac/L2/Current",
                                      "PowerGuard/Consumption/Ac/L3/Current"};
    for (std::string const &path : paths) {
        veItemSetChanged(item(path.c_str()), onInvalidated);
    }
    invalidatedRoot = &root;
    invalidated.clear();

    config.consumption.phaseCount = 1;
    ASSERT_TRUE(powerGuardConfigure(&pg, &config));
    EXPECT_EQ(invalidated,
              std::vector<std::string>(paths.begin() + 3, paths.end()));

    invalidated.clear();
    config.consumption.phaseCount = 0;
    ASSERT_TRUE(powerGuardConfigure(&pg, &config));
    EXPECT_EQ(invalidated,
              std::vector<std::string>(paths.begin(), paths.begin() + 3));
    EXPECT_EQ(onChange_fake.call_count, 0u);
}

TEST_F(PowerGuardTest, reconfigureAddsDirection) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    config.production.phaseCount = 3;
    config.production.onChange = onChangeOther;
    ASSERT_TRUE(powerGuardConfigure(&pg, &config));

    EXPECT_EQ(intValue("PowerGuard/Production/Active"), 0);
    EXPECT_EQ(floatValue("PowerGuard/Production/Ac/L3/Current"), -1.0f);
}

TEST_F(PowerGuardTest, reconfigureInvalidChangesNothing) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    config.consumption.phaseCount = 1;
    config.production.phaseCount = 1;
    config.production.onChange = NULL;
    EXPECT_FALSE(powerGuardConfigure(&pg, &config));

    EXPECT_NE(item("PowerGuard/Consumption/Ac/L3/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production"), nullptr);
}

TEST_F(PowerGuardTest, reconfigureBeforeInitFails) {
    EXPECT_FALSE(powerGuardConfigure(&pg, &config));
}

TEST_F(PowerGuardTest, reconfigureChangesCallback) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    config.consumption.onChange = onChangeOther;
    config.consumption.ctx = &productionCtx;
    ASSERT_TRUE(powerGuardConfigure(&pg, &config));

    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/Power", 1000.0f));
    EXPECT_EQ(onChange_fake.call_count, 0u);
    ASSERT_EQ(onChangeOther_fake.call_count, 1u);
    EXPECT_EQ(onChangeOther_fake.arg3_val, &productionCtx);
}

TEST_F(PowerGuardTest, getLimits) {
    config.consumption.phaseCount = 2;
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    writeInt("PowerGuard/Consumption/Active", 1);
    writeFloat("PowerGuard/Consumption/Ac/Power", 4000.0f);
    writeFloat("PowerGuard/Consumption/Ac/L2/Current", 10.0f);

    PowerGuardLimits limits;
    powerGuardGetLimits(&pg, POWERGUARD_CONSUMPTION, &limits);
    EXPECT_TRUE(limits.active);
    EXPECT_EQ(limits.power, 4000.0f);
    EXPECT_EQ(limits.current[0], -1.0f);
    EXPECT_EQ(limits.current[1], 10.0f);
    EXPECT_EQ(limits.current[2], -1.0f);

    powerGuardGetLimits(&pg, POWERGUARD_PRODUCTION, &limits);
    EXPECT_FALSE(limits.active);
    EXPECT_EQ(limits.power, -1.0f);
    EXPECT_EQ(limits.current[0], -1.0f);
}

TEST_F(PowerGuardTest, setActiveDoesNotInvokeCallback) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    writeInt("PowerGuard/Consumption/Active", 1);
    onChange_fake.call_count = 0;

    powerGuardSetActive(&pg, POWERGUARD_CONSUMPTION, veFalse);

    EXPECT_EQ(intValue("PowerGuard/Consumption/Active"), 0);
    EXPECT_EQ(onChange_fake.call_count, 0u);
}

TEST_F(PowerGuardTest, setLimitsDoesNotInvokeCallback) {
    config.consumption.phaseCount = 2;
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    PowerGuardLimits limits = {veTrue, 1500.0f, {6.0f, 7.0f, 8.0f}};
    powerGuardSetLimits(&pg, POWERGUARD_CONSUMPTION, &limits);

    EXPECT_EQ(intValue("PowerGuard/Consumption/Active"), 1);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/Power"), 1500.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L1/Current"), 6.0f);
    EXPECT_EQ(floatValue("PowerGuard/Consumption/Ac/L2/Current"), 7.0f);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L3"), nullptr);
    EXPECT_EQ(onChange_fake.call_count, 0u);
}

TEST_F(PowerGuardTest, ownerUpdatesIgnoredForUnsupportedDirection) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    PowerGuardLimits limits = {veTrue, 1500.0f, {6.0f, 7.0f, 8.0f}};
    powerGuardSetLimits(&pg, POWERGUARD_PRODUCTION, &limits);
    powerGuardSetActive(&pg, POWERGUARD_PRODUCTION, veTrue);

    EXPECT_EQ(item("PowerGuard/Production"), nullptr);
}

TEST_F(PowerGuardTest, deinitRemovesOnlyPowerGuardPaths) {
    VeVariant v;
    veItemCreateBasic(&root, "Mgmt/ProcessName", veVariantStr(&v, "test"));
    config.production.phaseCount = 3;
    config.production.onChange = onChangeOther;
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));

    powerGuardDeinit(&pg);

    EXPECT_EQ(item("PowerGuard/Consumption/Active"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/Power"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L1/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production/Active"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production/Ac/L3/Current"), nullptr);
    EXPECT_NE(item("Mgmt/ProcessName"), nullptr);
}

TEST_F(PowerGuardTest, invalidatedLimitIsUnset) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    writeFloat("PowerGuard/Consumption/Ac/Power", 3000.0f);

    veItemInvalidate(item("PowerGuard/Consumption/Ac/Power"));

    PowerGuardLimits limits;
    powerGuardGetLimits(&pg, POWERGUARD_CONSUMPTION, &limits);
    EXPECT_EQ(limits.power, -1.0f);

    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/L1/Current", 16.0f));
    EXPECT_EQ(lastProposed.power, -1.0f);
    EXPECT_EQ(lastProposed.current[0], 16.0f);
}

TEST_F(PowerGuardTest, invalidatedActiveIsInactive) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    writeInt("PowerGuard/Consumption/Active", 1);

    veItemInvalidate(item("PowerGuard/Consumption/Active"));

    PowerGuardLimits limits;
    powerGuardGetLimits(&pg, POWERGUARD_CONSUMPTION, &limits);
    EXPECT_FALSE(limits.active);

    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/Power", 2000.0f));
    EXPECT_FALSE(lastProposed.active);
}

/* Only possible when the service writes the items directly, bypassing the
 * library */
TEST_F(PowerGuardTest, nonNumericStoredValueIsUnset) {
    ASSERT_TRUE(powerGuardInit(&pg, &root, &config));
    VeVariant v;

    veItemOwnerSet(item("PowerGuard/Consumption/Active"),
                   veVariantStr(&v, "1"));
    veItemOwnerSet(item("PowerGuard/Consumption/Ac/Power"),
                   veVariantStr(&v, "3000"));

    PowerGuardLimits limits;
    powerGuardGetLimits(&pg, POWERGUARD_CONSUMPTION, &limits);
    EXPECT_FALSE(limits.active);
    EXPECT_EQ(limits.power, -1.0f);

    EXPECT_TRUE(writeFloat("PowerGuard/Consumption/Ac/L1/Current", 16.0f));
    EXPECT_FALSE(lastProposed.active);
    EXPECT_EQ(lastProposed.power, -1.0f);
}
