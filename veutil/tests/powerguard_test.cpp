#include <gtest/gtest.h>

#include <memory>

#include "powerguard.hpp"
#include <veutil/qt/ve_qitem.hpp>
#include <veutil/qt/ve_qitem_utils.hpp>

using Direction = PowerGuard::Direction;
using Field = PowerGuard::Field;
using Limits = PowerGuard::Limits;

struct CallbackRecorder {
    bool returnValue = true;
    int callCount = 0;
    Direction direction = Direction::CONSUMPTION;
    Field changed = Field::ACTIVE;
    Limits proposed;

    PowerGuard::Callback callback() {
        return [this](Direction d, Field f, Limits const &l) {
            callCount++;
            direction = d;
            changed = f;
            proposed = l;
            return returnValue;
        };
    }
};

class PowerGuardTest : public ::testing::Test {
  protected:
    void SetUp() override {
        mProducer = new VeQItemProducer(VeQItems::getRoot(), "powerguard-test");
        mRoot = mProducer->services()->itemGetOrCreate("com.victronenergy.test",
                                                       false);
        mPowerGuard = std::make_unique<PowerGuard>(mRoot);

        mConfig.consumption.phaseCount = 3;
        mConfig.consumption.onChange = mConsumption.callback();
    }

    void TearDown() override {
        mPowerGuard.reset();
        mProducer->services()->itemDelete();
        delete mProducer;
    }

    VeQItem *item(QString const &path) { return mRoot->itemGet(path); }

    QVariant value(QString const &path) {
        VeQItem *i = item(path);
        EXPECT_NE(i, nullptr) << path.toStdString();
        return i ? i->getLocalValue() : QVariant();
    }

    // Simulates a write coming from D-Bus
    int write(QString const &path, QVariant const &v) {
        return item(path)->setValue(v);
    }

    VeQItemProducer *mProducer = nullptr;
    VeQItem *mRoot = nullptr;
    std::unique_ptr<PowerGuard> mPowerGuard;
    PowerGuard::Config mConfig;
    CallbackRecorder mConsumption;
    CallbackRecorder mProduction;
};

TEST_F(PowerGuardTest, NoPathsBeforeConfigure) {
    EXPECT_EQ(item("PowerGuard"), nullptr);
}

TEST_F(PowerGuardTest, ConfigureCreatesPathsWithInitialValues) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/Power"), QVariant(-1.0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L1/Current"), QVariant(-1.0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L2/Current"), QVariant(-1.0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L3/Current"), QVariant(-1.0));

    EXPECT_EQ(item("PowerGuard/Production"), nullptr);
    EXPECT_EQ(mConsumption.callCount, 0);
}

TEST_F(PowerGuardTest, ConfigureSinglePhase) {
    mConfig.consumption.phaseCount = 1;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_NE(item("PowerGuard/Consumption/Active"), nullptr);
    EXPECT_NE(item("PowerGuard/Consumption/Ac/Power"), nullptr);
    EXPECT_NE(item("PowerGuard/Consumption/Ac/L1/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L2"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L3"), nullptr);
}

TEST_F(PowerGuardTest, ConfigureBothDirections) {
    mConfig.production.phaseCount = 1;
    mConfig.production.onChange = mProduction.callback();
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_NE(item("PowerGuard/Consumption/Ac/L3/Current"), nullptr);
    EXPECT_EQ(value("PowerGuard/Production/Active"), QVariant(0));
    EXPECT_EQ(value("PowerGuard/Production/Ac/Power"), QVariant(-1.0));
    EXPECT_EQ(value("PowerGuard/Production/Ac/L1/Current"), QVariant(-1.0));
    EXPECT_EQ(item("PowerGuard/Production/Ac/L2"), nullptr);
}

TEST_F(PowerGuardTest, ConfigureRejectsTooManyPhases) {
    mConfig.consumption.phaseCount = 4;
    EXPECT_FALSE(mPowerGuard->configure(mConfig));
    EXPECT_EQ(item("PowerGuard"), nullptr);
}

TEST_F(PowerGuardTest, ConfigureRejectsNegativePhases) {
    mConfig.consumption.phaseCount = -1;
    EXPECT_FALSE(mPowerGuard->configure(mConfig));
    EXPECT_EQ(item("PowerGuard"), nullptr);
}

TEST_F(PowerGuardTest, ConfigureRejectsMissingCallback) {
    mConfig.consumption.onChange = nullptr;
    EXPECT_FALSE(mPowerGuard->configure(mConfig));
    EXPECT_EQ(item("PowerGuard"), nullptr);
}

TEST_F(PowerGuardTest, ConfigureRejectsMissingRoot) {
    PowerGuard powerGuard(nullptr);
    EXPECT_FALSE(powerGuard.configure(mConfig));
}

TEST_F(PowerGuardTest, UnsupportedDirectionDoesNotNeedCallback) {
    mConfig.production.phaseCount = 0;
    mConfig.production.onChange = nullptr;
    EXPECT_TRUE(mPowerGuard->configure(mConfig));
}

TEST_F(PowerGuardTest, WriteAccepted) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", 3000.0), 0);

    ASSERT_EQ(mConsumption.callCount, 1);
    EXPECT_EQ(mConsumption.direction, Direction::CONSUMPTION);
    EXPECT_EQ(mConsumption.changed, Field::POWER);
    EXPECT_FALSE(mConsumption.proposed.active);
    EXPECT_EQ(mConsumption.proposed.power, 3000.0);
    EXPECT_EQ(mConsumption.proposed.current[0], -1.0);
    EXPECT_EQ(mConsumption.proposed.current[1], -1.0);
    EXPECT_EQ(mConsumption.proposed.current[2], -1.0);

    EXPECT_EQ(value("PowerGuard/Consumption/Ac/Power"), QVariant(3000.0));
}

TEST_F(PowerGuardTest, WriteRejected) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    mConsumption.returnValue = false;

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/L2/Current", 10.0), 1);

    ASSERT_EQ(mConsumption.callCount, 1);
    EXPECT_EQ(mConsumption.changed, Field::L2_CURRENT);
    EXPECT_EQ(mConsumption.proposed.current[1], 10.0);
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L2/Current"), QVariant(-1.0));
}

TEST_F(PowerGuardTest, ProposedContainsOtherPaths) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", 3000.0), 0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/L1/Current", 16.0), 0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/L3/Current", 6.0), 0);
    EXPECT_EQ(write("PowerGuard/Consumption/Active", 1), 0);

    ASSERT_EQ(mConsumption.callCount, 4);
    EXPECT_EQ(mConsumption.changed, Field::ACTIVE);
    EXPECT_TRUE(mConsumption.proposed.active);
    EXPECT_EQ(mConsumption.proposed.power, 3000.0);
    EXPECT_EQ(mConsumption.proposed.current[0], 16.0);
    EXPECT_EQ(mConsumption.proposed.current[1], -1.0);
    EXPECT_EQ(mConsumption.proposed.current[2], 6.0);
}

TEST_F(PowerGuardTest, ActiveAnyNonZeroValue) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Consumption/Active", 5), 0);
    EXPECT_TRUE(mConsumption.proposed.active);
    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(5));

    EXPECT_EQ(write("PowerGuard/Consumption/Active", 0), 0);
    EXPECT_FALSE(mConsumption.proposed.active);
    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(0));
}

TEST_F(PowerGuardTest, ActiveWrittenAsDoubleIsStoredAsInt) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Consumption/Active", 1.0), 0);
    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(1));
}

TEST_F(PowerGuardTest, LimitWrittenAsIntIsStoredAsDouble) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", 2000), 0);
    EXPECT_EQ(mConsumption.proposed.power, 2000.0);
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/Power"), QVariant(2000.0));
}

TEST_F(PowerGuardTest, OtherNumericTypesAccepted) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", QVariant(1000u)), 0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", QVariant(1001LL)), 0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", QVariant(1002ULL)), 0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power",
                    QVariant::fromValue<short>(1003)),
              0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power",
                    QVariant::fromValue<ushort>(1004)),
              0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power",
                    QVariant::fromValue<uchar>(100)),
              0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power",
                    QVariant::fromValue<signed char>(101)),
              0);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", QVariant(1005.5f)), 0);

    EXPECT_EQ(mConsumption.callCount, 8);
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/Power"), QVariant(1005.5));
}

TEST_F(PowerGuardTest, NonNumericWriteRejected) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", QString("1000")), 1);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", QVariant()), 1);
    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", true), 1);

    EXPECT_EQ(mConsumption.callCount, 0);
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/Power"), QVariant(-1.0));
}

TEST_F(PowerGuardTest, ProductionUsesItsOwnCallback) {
    mConfig.production.phaseCount = 1;
    mConfig.production.onChange = mProduction.callback();
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Production/Ac/Power", 500.0), 0);

    EXPECT_EQ(mConsumption.callCount, 0);
    ASSERT_EQ(mProduction.callCount, 1);
    EXPECT_EQ(mProduction.direction, Direction::PRODUCTION);
    EXPECT_EQ(mProduction.changed, Field::POWER);
    EXPECT_EQ(value("PowerGuard/Production/Ac/Power"), QVariant(500.0));
}

TEST_F(PowerGuardTest, ReconfigureFewerPhasesKeepsRemainingValues) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    write("PowerGuard/Consumption/Active", 1);
    write("PowerGuard/Consumption/Ac/Power", 3000.0);
    write("PowerGuard/Consumption/Ac/L1/Current", 16.0);
    write("PowerGuard/Consumption/Ac/L2/Current", 16.0);
    mConsumption.callCount = 0;

    mConfig.consumption.phaseCount = 1;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L2/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L3/Current"), nullptr);
    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(1));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/Power"), QVariant(3000.0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L1/Current"), QVariant(16.0));
    EXPECT_EQ(mConsumption.callCount, 0);
}

TEST_F(PowerGuardTest, ReconfigureMorePhasesAddsInitialValues) {
    mConfig.consumption.phaseCount = 1;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    write("PowerGuard/Consumption/Ac/L1/Current", 16.0);

    mConfig.consumption.phaseCount = 3;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L1/Current"), QVariant(16.0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L2/Current"), QVariant(-1.0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L3/Current"), QVariant(-1.0));

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/L3/Current", 8.0), 0);
    EXPECT_EQ(mConsumption.changed, Field::L3_CURRENT);
    EXPECT_EQ(mConsumption.proposed.current[0], 16.0);
    EXPECT_EQ(mConsumption.proposed.current[2], 8.0);
}

TEST_F(PowerGuardTest, ReconfigureRemovesDirection) {
    mConfig.production.phaseCount = 1;
    mConfig.production.onChange = mProduction.callback();
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    mConfig.consumption.phaseCount = 0;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(item("PowerGuard/Consumption/Active"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/Power"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L1/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L2/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L3/Current"), nullptr);
    EXPECT_NE(item("PowerGuard/Production/Active"), nullptr);

    mConfig.production.phaseCount = 0;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(item("PowerGuard/Production/Active"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production/Ac/Power"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production/Ac/L1/Current"), nullptr);
}

TEST_F(PowerGuardTest, ReconfigureAddsDirection) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    mConfig.production.phaseCount = 3;
    mConfig.production.onChange = mProduction.callback();
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(value("PowerGuard/Production/Active"), QVariant(0));
    EXPECT_EQ(value("PowerGuard/Production/Ac/L3/Current"), QVariant(-1.0));
}

TEST_F(PowerGuardTest, ReconfigureInvalidChangesNothing) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    mConfig.consumption.phaseCount = 1;
    mConfig.production.phaseCount = 1;
    mConfig.production.onChange = nullptr;
    EXPECT_FALSE(mPowerGuard->configure(mConfig));

    EXPECT_NE(item("PowerGuard/Consumption/Ac/L3/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production"), nullptr);
}

TEST_F(PowerGuardTest, ReconfigureChangesCallback) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    mConfig.consumption.onChange = mProduction.callback();
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", 1000.0), 0);
    EXPECT_EQ(mConsumption.callCount, 0);
    EXPECT_EQ(mProduction.callCount, 1);
}

// D-Bus has no signal for a removed path. The items are invalidated before
// they are removed, the exporter sends that, which is what PowerGuard sees.
TEST_F(PowerGuardTest, RemovedPathsInvalidatedFirst) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    QStringList paths = {"PowerGuard/Consumption/Active",
                         "PowerGuard/Consumption/Ac/Power",
                         "PowerGuard/Consumption/Ac/L1/Current",
                         "PowerGuard/Consumption/Ac/L2/Current",
                         "PowerGuard/Consumption/Ac/L3/Current"};
    QStringList invalidated;
    for (QString const &path : paths) {
        VeQItem *i = item(path);
        QObject::connect(i, &VeQItem::valueChanged, mRoot,
                         [&invalidated, i, path]() {
                             if (!i->getLocalValue().isValid()) {
                                 invalidated << path;
                             }
                         });
    }

    mConfig.consumption.phaseCount = 1;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    EXPECT_EQ(invalidated, paths.mid(3));

    invalidated.clear();
    mConfig.consumption.phaseCount = 0;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    EXPECT_EQ(invalidated, paths.mid(0, 3));
    EXPECT_EQ(mConsumption.callCount, 0);
}

TEST_F(PowerGuardTest, WriteToRemovedItemRejected) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    VeQItem *removed = item("PowerGuard/Consumption/Ac/L3/Current");

    mConfig.consumption.phaseCount = 2;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    // veutil deletes items later on, the item is still alive until then
    EXPECT_EQ(removed->setValue(QVariant(8.0)), 1);
    EXPECT_EQ(mConsumption.callCount, 0);
}

TEST_F(PowerGuardTest, Limits) {
    mConfig.consumption.phaseCount = 2;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    write("PowerGuard/Consumption/Active", 1);
    write("PowerGuard/Consumption/Ac/Power", 4000.0);
    write("PowerGuard/Consumption/Ac/L2/Current", 10.0);

    Limits limits = mPowerGuard->limits(Direction::CONSUMPTION);
    EXPECT_TRUE(limits.active);
    EXPECT_EQ(limits.power, 4000.0);
    EXPECT_EQ(limits.current[0], -1.0);
    EXPECT_EQ(limits.current[1], 10.0);
    EXPECT_EQ(limits.current[2], -1.0);

    limits = mPowerGuard->limits(Direction::PRODUCTION);
    EXPECT_FALSE(limits.active);
    EXPECT_EQ(limits.power, -1.0);
    EXPECT_EQ(limits.current[0], -1.0);
}

TEST_F(PowerGuardTest, SetActiveDoesNotInvokeCallback) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    write("PowerGuard/Consumption/Active", 1);
    mConsumption.callCount = 0;

    mPowerGuard->setActive(Direction::CONSUMPTION, false);
    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(0));

    mPowerGuard->setActive(Direction::CONSUMPTION, true);
    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(1));

    EXPECT_EQ(mConsumption.callCount, 0);
}

TEST_F(PowerGuardTest, SetLimitsDoesNotInvokeCallback) {
    mConfig.consumption.phaseCount = 2;
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    Limits limits;
    limits.active = true;
    limits.power = 1500.0;
    limits.current = {6.0, 7.0, 8.0};
    mPowerGuard->setLimits(Direction::CONSUMPTION, limits);

    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(1));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/Power"), QVariant(1500.0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L1/Current"), QVariant(6.0));
    EXPECT_EQ(value("PowerGuard/Consumption/Ac/L2/Current"), QVariant(7.0));
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L3"), nullptr);

    limits.active = false;
    mPowerGuard->setLimits(Direction::CONSUMPTION, limits);
    EXPECT_EQ(value("PowerGuard/Consumption/Active"), QVariant(0));

    EXPECT_EQ(mConsumption.callCount, 0);
}

TEST_F(PowerGuardTest, OwnerUpdatesIgnoredForUnsupportedDirection) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    Limits limits;
    limits.active = true;
    limits.power = 1500.0;
    mPowerGuard->setLimits(Direction::PRODUCTION, limits);
    mPowerGuard->setActive(Direction::PRODUCTION, true);

    EXPECT_EQ(item("PowerGuard/Production"), nullptr);
}

TEST_F(PowerGuardTest, DestructorRemovesOnlyPowerGuardPaths) {
    mRoot->itemGetOrCreateAndProduce("Mgmt/ProcessName", "test");
    mConfig.production.phaseCount = 3;
    mConfig.production.onChange = mProduction.callback();
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    mPowerGuard.reset();

    EXPECT_EQ(item("PowerGuard/Consumption/Active"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/Power"), nullptr);
    EXPECT_EQ(item("PowerGuard/Consumption/Ac/L1/Current"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production/Active"), nullptr);
    EXPECT_EQ(item("PowerGuard/Production/Ac/L3/Current"), nullptr);
    EXPECT_NE(item("Mgmt/ProcessName"), nullptr);
}

TEST_F(PowerGuardTest, DestructorAfterRootDeleted) {
    // Not part of the tree, so it can be deleted right away
    VeQItem *root = new VeQItemLocal(mProducer);
    auto powerGuard = std::make_unique<PowerGuard>(root);
    ASSERT_TRUE(powerGuard->configure(mConfig));

    delete root;

    EXPECT_FALSE(powerGuard->configure(mConfig));
    EXPECT_FALSE(powerGuard->limits(Direction::CONSUMPTION).active);
    powerGuard.reset();
}

TEST_F(PowerGuardTest, InvalidatedLimitIsUnset) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    write("PowerGuard/Consumption/Ac/Power", 3000.0);

    item("PowerGuard/Consumption/Ac/Power")->produceValue(QVariant());

    EXPECT_EQ(mPowerGuard->limits(Direction::CONSUMPTION).power, -1.0);

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/L1/Current", 16.0), 0);
    EXPECT_EQ(mConsumption.proposed.power, -1.0);
    EXPECT_EQ(mConsumption.proposed.current[0], 16.0);
}

TEST_F(PowerGuardTest, InvalidatedActiveIsInactive) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));
    write("PowerGuard/Consumption/Active", 1);

    item("PowerGuard/Consumption/Active")->produceValue(QVariant());

    EXPECT_FALSE(mPowerGuard->limits(Direction::CONSUMPTION).active);

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/Power", 2000.0), 0);
    EXPECT_FALSE(mConsumption.proposed.active);
}

// Only possible when the service writes the items directly, bypassing the
// helper
TEST_F(PowerGuardTest, NonNumericStoredValueIsUnset) {
    ASSERT_TRUE(mPowerGuard->configure(mConfig));

    item("PowerGuard/Consumption/Active")->produceValue(QString("1"));
    item("PowerGuard/Consumption/Ac/Power")->produceValue(QString("3000"));

    Limits limits = mPowerGuard->limits(Direction::CONSUMPTION);
    EXPECT_FALSE(limits.active);
    EXPECT_EQ(limits.power, -1.0);

    EXPECT_EQ(write("PowerGuard/Consumption/Ac/L1/Current", 16.0), 0);
    EXPECT_FALSE(mConsumption.proposed.active);
    EXPECT_EQ(mConsumption.proposed.power, -1.0);
}
