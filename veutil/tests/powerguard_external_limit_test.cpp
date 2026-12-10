#include <gtest/gtest.h>

#include <algorithm>
#include <memory>

#include "powerguard_external_limit.hpp"
#include <veutil/qt/ve_qitem.hpp>
#include <veutil/qt/ve_qitem_utils.hpp>

using Direction = PowerGuardExternalLimit::Direction;
using State = PowerGuardExternalLimit::State;
using Values = PowerGuardExternalLimit::Values;
using Config = PowerGuardExternalLimit::Config;

static QString const C = "PowerGuard/ExternalLimit/Consumption";
static QString const P = "PowerGuard/ExternalLimit/Production";
static QString const NAME = "PowerGuard/ExternalLimit/Name";

static QStringList directionPaths(QString const &prefix, bool power,
                                  int phaseCount) {
    QStringList paths = {prefix + "/Active", prefix + "/Failsafe/Duration"};
    if (power) {
        paths << prefix + "/Ac/Power" << prefix + "/Failsafe/Ac/Power";
    }
    for (int i = 1; i <= phaseCount; i++) {
        paths << prefix + QString("/Ac/L%1/Current").arg(i)
              << prefix + QString("/Failsafe/Ac/L%1/Current").arg(i);
    }
    paths.sort();
    return paths;
}

static Values values(double power, double l1, double l2, double l3) {
    Values v;
    v.power = power;
    v.current = {l1, l2, l3};
    return v;
}

static State fullState() {
    State state;
    state.active = true;
    state.limit = values(4000, 6, 7, 8);
    state.failsafeDuration = 120;
    state.failsafe = values(2000, 3, 4, 5);
    return state;
}

static bool operator==(Values const &a, Values const &b) {
    return a.power == b.power && a.current == b.current;
}

static bool operator==(State const &a, State const &b) {
    return a.active == b.active && a.limit == b.limit &&
           a.failsafeDuration == b.failsafeDuration && a.failsafe == b.failsafe;
}

static void PrintTo(State const &s, std::ostream *os) {
    *os << "{active=" << s.active << " power=" << s.limit.power << " current=["
        << s.limit.current[0] << "," << s.limit.current[1] << ","
        << s.limit.current[2] << "] duration=" << s.failsafeDuration
        << " failsafePower=" << s.failsafe.power << " failsafeCurrent=["
        << s.failsafe.current[0] << "," << s.failsafe.current[1] << ","
        << s.failsafe.current[2] << "]}";
}

class PowerGuardExternalLimitTest : public ::testing::Test {
  protected:
    void SetUp() override {
        mProducer = new VeQItemProducer(VeQItems::getRoot(), "external-test");
        mRoot = mProducer->services()->itemGetOrCreate("com.victronenergy.test",
                                                       false);
        mLimit = std::make_unique<PowerGuardExternalLimit>(mRoot);

        mConfig.consumption.power = true;
        mConfig.consumption.phaseCount = 3;
    }

    void TearDown() override {
        mLimit.reset();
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

    void collect(VeQItem *item, QStringList &paths) {
        if (item->isLeaf()) {
            paths << item->getRelId(mRoot);
        }
        for (VeQItem *child : item->itemChildren()) {
            collect(child, paths);
        }
    }

    QStringList published() {
        QStringList paths;
        if (VeQItem *pg = item("PowerGuard")) {
            collect(pg, paths);
        }
        for (QString &path : paths) {
            if (path.startsWith('/')) {
                path.remove(0, 1);
            }
        }
        paths.sort();
        return paths;
    }

    // Records the order in which the items change
    void record(QStringList const &paths) {
        for (QString const &path : paths) {
            QObject::connect(item(path), &VeQItem::valueChanged, mRoot,
                             [this, path]() { mChanges << path; });
        }
    }

    VeQItemProducer *mProducer = nullptr;
    VeQItem *mRoot = nullptr;
    std::unique_ptr<PowerGuardExternalLimit> mLimit;
    Config mConfig;
    QStringList mChanges;
};

TEST_F(PowerGuardExternalLimitTest, NoPathsBeforeConfigure) {
    EXPECT_EQ(item("PowerGuard"), nullptr);
}

TEST_F(PowerGuardExternalLimitTest, ConfigureCreatesPathsWithInitialValues) {
    ASSERT_TRUE(mLimit->configure(mConfig));

    EXPECT_EQ(published(), directionPaths(C, true, 3));
    EXPECT_EQ(value(C + "/Active"), QVariant(0));
    EXPECT_EQ(value(C + "/Ac/Power"), QVariant(-1.0));
    EXPECT_EQ(value(C + "/Ac/L3/Current"), QVariant(-1.0));
    EXPECT_EQ(value(C + "/Failsafe/Duration"), QVariant(0));
    EXPECT_EQ(value(C + "/Failsafe/Ac/Power"), QVariant(-1.0));
    EXPECT_EQ(value(C + "/Failsafe/Ac/L3/Current"), QVariant(-1.0));
}

TEST_F(PowerGuardExternalLimitTest, ConfigurePowerOnly) {
    Config config;
    config.consumption.power = true;
    ASSERT_TRUE(mLimit->configure(config));

    EXPECT_EQ(published(), directionPaths(C, true, 0));
}

TEST_F(PowerGuardExternalLimitTest, ConfigureCurrentOnly) {
    Config config;
    config.production.phaseCount = 1;
    ASSERT_TRUE(mLimit->configure(config));

    EXPECT_EQ(published(), directionPaths(P, false, 1));
}

TEST_F(PowerGuardExternalLimitTest, ConfigureBothDirections) {
    mConfig.production.power = true;
    mConfig.production.phaseCount = 1;
    ASSERT_TRUE(mLimit->configure(mConfig));

    QStringList expected =
        directionPaths(C, true, 3) + directionPaths(P, true, 1);
    expected.sort();
    EXPECT_EQ(published(), expected);
}

TEST_F(PowerGuardExternalLimitTest, NameOptional) {
    ASSERT_TRUE(mLimit->configure(mConfig));
    EXPECT_EQ(item(NAME), nullptr);
    EXPECT_EQ(mLimit->name(), "");
    mLimit->setName("EEBUS");
    EXPECT_EQ(item(NAME), nullptr);

    mConfig.name = true;
    ASSERT_TRUE(mLimit->configure(mConfig));
    EXPECT_EQ(value(NAME), QVariant(QString()));

    mLimit->setName("EEBUS");
    EXPECT_EQ(mLimit->name(), "EEBUS");
    EXPECT_EQ(value(NAME), QVariant(QString("EEBUS")));
    EXPECT_EQ(item(NAME)->getLocalText(), "EEBUS");
}

TEST_F(PowerGuardExternalLimitTest, ConfigureRejectsInvalidConfig) {
    for (int phaseCount : {4, -1}) {
        Config config;
        config.consumption.phaseCount = phaseCount;
        EXPECT_FALSE(mLimit->configure(config));
        EXPECT_EQ(item("PowerGuard"), nullptr);
    }
}

TEST_F(PowerGuardExternalLimitTest, ConfigureRejectsMissingRoot) {
    PowerGuardExternalLimit limit(nullptr);
    EXPECT_FALSE(limit.configure(mConfig));
}

TEST_F(PowerGuardExternalLimitTest, WriteRejected) {
    mConfig.name = true;
    ASSERT_TRUE(mLimit->configure(mConfig));

    for (QString const &path : published()) {
        EXPECT_EQ(write(path, 1000.0), 1) << path.toStdString();
        EXPECT_EQ(write(path, 1), 1) << path.toStdString();
    }
    EXPECT_EQ(write(NAME, QString("x")), 1);

    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), State());
    EXPECT_EQ(mLimit->name(), "");
}

TEST_F(PowerGuardExternalLimitTest, State) {
    ASSERT_TRUE(mLimit->configure(mConfig));
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), State());

    mLimit->setState(Direction::CONSUMPTION, fullState());

    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), fullState());
    EXPECT_EQ(value(C + "/Active"), QVariant(1));
    EXPECT_EQ(value(C + "/Ac/Power"), QVariant(4000.0));
    EXPECT_EQ(value(C + "/Ac/L2/Current"), QVariant(7.0));
    EXPECT_EQ(value(C + "/Failsafe/Duration"), QVariant(120));
    EXPECT_EQ(value(C + "/Failsafe/Ac/Power"), QVariant(2000.0));
    EXPECT_EQ(value(C + "/Failsafe/Ac/L3/Current"), QVariant(5.0));
}

TEST_F(PowerGuardExternalLimitTest, UnsupportedDirectionReadsUnset) {
    ASSERT_TRUE(mLimit->configure(mConfig));

    EXPECT_EQ(mLimit->state(Direction::PRODUCTION), State());
}

TEST_F(PowerGuardExternalLimitTest, SetStateIgnoresMissingPaths) {
    Config config;
    config.consumption.power = true;
    ASSERT_TRUE(mLimit->configure(config));

    mLimit->setState(Direction::CONSUMPTION, fullState());

    State expected;
    expected.active = true;
    expected.limit.power = 4000;
    expected.failsafeDuration = 120;
    expected.failsafe.power = 2000;
    EXPECT_EQ(published(), directionPaths(C, true, 0));
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), expected);
}

// Failsafe first, then the limit, then Active
TEST_F(PowerGuardExternalLimitTest, SetStateOrderActivating) {
    mConfig.consumption.phaseCount = 1;
    ASSERT_TRUE(mLimit->configure(mConfig));
    record(published());

    mLimit->setState(Direction::CONSUMPTION, fullState());

    EXPECT_EQ(mChanges,
              QStringList({C + "/Failsafe/Duration", C + "/Failsafe/Ac/Power",
                           C + "/Failsafe/Ac/L1/Current", C + "/Ac/Power",
                           C + "/Ac/L1/Current", C + "/Active"}));
}

// Active first, then the failsafe, then the limit
TEST_F(PowerGuardExternalLimitTest, SetStateOrderDeactivating) {
    mConfig.consumption.phaseCount = 1;
    ASSERT_TRUE(mLimit->configure(mConfig));
    mLimit->setState(Direction::CONSUMPTION, fullState());
    record(published());

    mLimit->setState(Direction::CONSUMPTION, State());

    EXPECT_EQ(mChanges, QStringList({C + "/Active", C + "/Failsafe/Duration",
                                     C + "/Failsafe/Ac/Power",
                                     C + "/Failsafe/Ac/L1/Current",
                                     C + "/Ac/Power", C + "/Ac/L1/Current"}));
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), State());
}

TEST_F(PowerGuardExternalLimitTest, SetActive) {
    ASSERT_TRUE(mLimit->configure(mConfig));

    mLimit->setActive(Direction::CONSUMPTION, true);
    EXPECT_EQ(value(C + "/Active"), QVariant(1));
    mLimit->setActive(Direction::CONSUMPTION, false);
    EXPECT_EQ(value(C + "/Active"), QVariant(0));
}

TEST_F(PowerGuardExternalLimitTest,
       OwnerUpdatesIgnoredForUnsupportedDirection) {
    ASSERT_TRUE(mLimit->configure(mConfig));

    mLimit->setState(Direction::PRODUCTION, fullState());
    mLimit->setActive(Direction::PRODUCTION, true);

    EXPECT_EQ(published(), directionPaths(C, true, 3));
}

TEST_F(PowerGuardExternalLimitTest, DurationType) {
    ASSERT_TRUE(mLimit->configure(mConfig));
    State state;
    state.failsafeDuration = 0xFFFFFFFF;
    mLimit->setState(Direction::CONSUMPTION, state);

    // Clamped, published as INT32
    QVariant duration = value(C + "/Failsafe/Duration");
    EXPECT_EQ(duration.userType(), QMetaType::Int);
    EXPECT_EQ(duration.toInt(), 0x7FFFFFFE);
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION).failsafeDuration,
              PowerGuardExternalLimit::DURATION_MAX);

    state.failsafeDuration = PowerGuardExternalLimit::DURATION_MAX;
    mLimit->setState(Direction::CONSUMPTION, state);
    EXPECT_EQ(value(C + "/Failsafe/Duration"), QVariant(0x7FFFFFFE));
    EXPECT_EQ(value(C + "/Active").userType(), QMetaType::Int);
    EXPECT_EQ(value(C + "/Ac/Power").userType(), QMetaType::Double);
}

TEST_F(PowerGuardExternalLimitTest, Text) {
    ASSERT_TRUE(mLimit->configure(mConfig));
    mLimit->setState(Direction::CONSUMPTION, fullState());

    EXPECT_EQ(item(C + "/Ac/Power")->getLocalText(), "4000W");
    EXPECT_EQ(item(C + "/Ac/L1/Current")->getLocalText(), "6.0A");
    EXPECT_EQ(item(C + "/Failsafe/Duration")->getLocalText(), "120s");
    EXPECT_EQ(item(C + "/Failsafe/Ac/Power")->getLocalText(), "2000W");
    EXPECT_EQ(item(C + "/Failsafe/Ac/L1/Current")->getLocalText(), "3.0A");
}

TEST_F(PowerGuardExternalLimitTest, ReconfigureKeepsRemainingValues) {
    ASSERT_TRUE(mLimit->configure(mConfig));
    mLimit->setState(Direction::CONSUMPTION, fullState());

    mConfig.consumption.phaseCount = 1;
    ASSERT_TRUE(mLimit->configure(mConfig));

    State expected = fullState();
    expected.limit = values(4000, 6, -1, -1);
    expected.failsafe = values(2000, 3, -1, -1);
    EXPECT_EQ(published(), directionPaths(C, true, 1));
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), expected);
}

TEST_F(PowerGuardExternalLimitTest, ReconfigureAddsPathsWithInitialValues) {
    Config config;
    config.consumption.power = true;
    ASSERT_TRUE(mLimit->configure(config));
    mLimit->setState(Direction::CONSUMPTION, fullState());

    ASSERT_TRUE(mLimit->configure(mConfig));

    State expected = fullState();
    expected.limit = values(4000, -1, -1, -1);
    expected.failsafe = values(2000, -1, -1, -1);
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), expected);
}

TEST_F(PowerGuardExternalLimitTest, ReconfigureRemovesDirection) {
    mConfig.production.power = true;
    ASSERT_TRUE(mLimit->configure(mConfig));

    mConfig.consumption = PowerGuardExternalLimit::DirectionConfig();
    ASSERT_TRUE(mLimit->configure(mConfig));

    EXPECT_EQ(published(), directionPaths(P, true, 0));
}

// D-Bus has no signal for a removed path. The items are invalidated before
// they are removed, the exporter sends that, which is what PowerGuard sees.
TEST_F(PowerGuardExternalLimitTest, RemovedPathsInvalidatedFirst) {
    mConfig.consumption.phaseCount = 1;
    ASSERT_TRUE(mLimit->configure(mConfig));
    mLimit->setState(Direction::CONSUMPTION, fullState());
    QStringList invalidated;
    for (QString const &path : published()) {
        VeQItem *i = item(path);
        QObject::connect(i, &VeQItem::valueChanged, mRoot,
                         [&invalidated, i, path]() {
                             if (!i->getLocalValue().isValid()) {
                                 invalidated << path;
                             }
                         });
    }

    mLimit->remove();

    EXPECT_EQ(invalidated,
              QStringList({C + "/Active", C + "/Ac/Power", C + "/Ac/L1/Current",
                           C + "/Failsafe/Duration", C + "/Failsafe/Ac/Power",
                           C + "/Failsafe/Ac/L1/Current"}));
}

TEST_F(PowerGuardExternalLimitTest, ReconfigureInvalidChangesNothing) {
    ASSERT_TRUE(mLimit->configure(mConfig));
    mLimit->setState(Direction::CONSUMPTION, fullState());

    Config config;
    config.consumption.phaseCount = 4;
    EXPECT_FALSE(mLimit->configure(config));

    EXPECT_EQ(published(), directionPaths(C, true, 3));
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), fullState());
}

TEST_F(PowerGuardExternalLimitTest, RemoveOnlyRemovesExternalLimitPaths) {
    mRoot->itemGetOrCreateAndProduce("Mgmt/ProcessName", "test");
    mConfig.name = true;
    mConfig.production.power = true;
    mConfig.production.phaseCount = 3;
    ASSERT_TRUE(mLimit->configure(mConfig));

    mLimit->remove();

    EXPECT_EQ(published(), QStringList());
    EXPECT_NE(item("Mgmt/ProcessName"), nullptr);
}

// The failsafe only applies when the service goes away with its paths
TEST_F(PowerGuardExternalLimitTest, DestructorKeepsPaths) {
    mConfig.name = true;
    ASSERT_TRUE(mLimit->configure(mConfig));
    mLimit->setState(Direction::CONSUMPTION, fullState());

    mLimit.reset();

    EXPECT_EQ(value(C + "/Active"), QVariant(1));
    EXPECT_EQ(value(C + "/Failsafe/Ac/Power"), QVariant(2000.0));
    EXPECT_NE(item(NAME), nullptr);
}

TEST_F(PowerGuardExternalLimitTest, RemoveAfterRootDeleted) {
    // Not part of the tree, so it can be deleted right away
    VeQItem *root = new VeQItemLocal(mProducer);
    auto limit = std::make_unique<PowerGuardExternalLimit>(root);
    ASSERT_TRUE(limit->configure(mConfig));

    delete root;

    EXPECT_FALSE(limit->configure(mConfig));
    limit->remove();
    EXPECT_EQ(limit->state(Direction::CONSUMPTION), State());
    EXPECT_EQ(limit->name(), "");
}

TEST_F(PowerGuardExternalLimitTest, InvalidatedValuesAreUnset) {
    mConfig.name = true;
    ASSERT_TRUE(mLimit->configure(mConfig));
    mLimit->setState(Direction::CONSUMPTION, fullState());

    item(C + "/Active")->produceValue(QVariant());
    item(C + "/Ac/Power")->produceValue(QVariant());
    item(C + "/Failsafe/Duration")->produceValue(QVariant());

    State state = mLimit->state(Direction::CONSUMPTION);
    EXPECT_FALSE(state.active);
    EXPECT_EQ(state.limit.power, -1.0);
    EXPECT_EQ(state.failsafeDuration, 0u);
}

// Only possible when the service writes the items directly, bypassing the
// helper
TEST_F(PowerGuardExternalLimitTest, NonNumericStoredValueIsUnset) {
    mConfig.name = true;
    ASSERT_TRUE(mLimit->configure(mConfig));

    item(C + "/Active")->produceValue(QString("1"));
    item(C + "/Ac/Power")->produceValue(QString("3000"));
    item(C + "/Failsafe/Duration")->produceValue(QString("60"));
    item(NAME)->produceValue(5);

    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION), State());
    EXPECT_EQ(mLimit->name(), "");

    item(C + "/Failsafe/Duration")->produceValue(-5);
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION).failsafeDuration, 0u);
}

// Only possible when the service writes the items directly, bypassing the
// helper
TEST_F(PowerGuardExternalLimitTest, InvalidStoredDurationIsZero) {
    ASSERT_TRUE(mLimit->configure(mConfig));
    VeQItem *duration = item(C + "/Failsafe/Duration");

    for (QVariant value : {QVariant(-5), QVariant(0x7FFFFFFF), QVariant(1.5),
                           QVariant(60u), QVariant(qlonglong(0x100000001LL))}) {
        duration->produceValue(value);
        EXPECT_EQ(mLimit->state(Direction::CONSUMPTION).failsafeDuration, 0u)
            << value.toString().toStdString();
    }

    duration->produceValue(int(PowerGuardExternalLimit::DURATION_MAX));
    EXPECT_EQ(mLimit->state(Direction::CONSUMPTION).failsafeDuration,
              PowerGuardExternalLimit::DURATION_MAX);
}
