#include "powerguard.hpp"

#include <veutil/qt/ve_qitem_utils.hpp>

// Values returned to D-Bus on SetValue, same as velib_python
static constexpr int SET_VALUE_OK = 0;
static constexpr int SET_VALUE_REJECTED = 1;

static QString const directionNames[] = {"Consumption", "Production"};

static int directionIndex(PowerGuard::Direction direction) {
    return static_cast<int>(direction);
}

static bool isNumeric(QVariant const &value) {
    switch (value.userType()) {
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
    case QMetaType::Short:
    case QMetaType::UShort:
    case QMetaType::UChar:
    case QMetaType::SChar:
    case QMetaType::Double:
    case QMetaType::Float:
        return true;
    default:
        return false;
    }
}

/*
 * Item published for each path, forwards writes coming from D-Bus to its
 * PowerGuard. Detached from it once removed from the tree, as veutil deletes
 * items later on.
 */
class PowerGuardItem : public VeQItemQuantity {
  public:
    PowerGuardItem(PowerGuard *owner, PowerGuard::Direction direction,
                   PowerGuard::Field field, int decimals, QString const &unit,
                   QVariant const &initial)
        : VeQItemQuantity(decimals, unit, initial), mOwner(owner),
          mDirection(direction), mField(field) {}

    int setValue(QVariant const &value) override {
        VeQItemQuantity::setValue(value);

        if (mOwner == nullptr || !mOwner->handleWrite(this, value)) {
            return SET_VALUE_REJECTED;
        }
        return SET_VALUE_OK;
    }

    void detach() { mOwner = nullptr; }

    PowerGuard::Direction direction() const { return mDirection; }
    PowerGuard::Field field() const { return mField; }

  private:
    PowerGuard *mOwner;
    PowerGuard::Direction mDirection;
    PowerGuard::Field mField;
};

static void deleteItem(QPointer<VeQItem> &item) {
    if (item.isNull()) {
        return;
    }

    static_cast<PowerGuardItem *>(item.data())->detach();
    // D-Bus has no signal for a removed path. The exporter sends this before
    // the item is removed, as velib does.
    item->produceValue(QVariant());
    item->itemDelete();
    item.clear();
}

static double itemDouble(VeQItem *item) {
    if (item == nullptr) {
        return PowerGuard::LIMIT_UNSET;
    }

    QVariant value = item->getLocalValue();
    if (!value.isValid() || !isNumeric(value)) {
        return PowerGuard::LIMIT_UNSET;
    }
    return value.toDouble();
}

static bool itemActive(VeQItem *item) {
    if (item == nullptr) {
        return false;
    }

    QVariant value = item->getLocalValue();
    if (!value.isValid() || !isNumeric(value)) {
        return false;
    }
    return value.toDouble() != 0;
}

PowerGuard::PowerGuard(VeQItem *root) : mRoot(root) {}

PowerGuard::~PowerGuard() { configure(Config()); }

bool PowerGuard::isConfigValid(Config const &config) {
    for (DirectionConfig const *dirConfig :
         {&config.consumption, &config.production}) {
        if (dirConfig->phaseCount < 0 || dirConfig->phaseCount > MAX_PHASES) {
            return false;
        }
        if (dirConfig->phaseCount > 0 && !dirConfig->onChange) {
            return false;
        }
    }
    return true;
}

PowerGuard::DirectionConfig const &
PowerGuard::directionConfig(Direction direction) const {
    return direction == Direction::CONSUMPTION ? mConfig.consumption
                                               : mConfig.production;
}

bool PowerGuard::configure(Config const &config) {
    if (mRoot.isNull() || !isConfigValid(config)) {
        return false;
    }

    mConfig = config;
    applyDirection(Direction::CONSUMPTION);
    applyDirection(Direction::PRODUCTION);
    return true;
}

QPointer<VeQItem> PowerGuard::createItem(Direction direction, Field field,
                                         QString const &path,
                                         QVariant const &initial, int decimals,
                                         QString const &unit) {
    int separator = path.lastIndexOf('/');
    VeQItem *parent = mRoot->itemGetOrCreate(path.left(separator), false);
    PowerGuardItem *item =
        new PowerGuardItem(this, direction, field, decimals, unit, initial);

    parent->itemAddChild(path.mid(separator + 1), item);
    return item;
}

void PowerGuard::applyDirection(Direction direction) {
    int phaseCount = directionConfig(direction).phaseCount;
    QString prefix = "PowerGuard/" + directionNames[directionIndex(direction)];
    DirectionItems &items = mDirections[directionIndex(direction)];

    // Active first, so that a removed direction is no longer active before
    // its limits disappear
    if (phaseCount == 0) {
        deleteItem(items.active);
        deleteItem(items.power);
        for (QPointer<VeQItem> &current : items.current) {
            deleteItem(current);
        }
        return;
    }

    if (items.active.isNull()) {
        items.active = createItem(direction, Field::ACTIVE, prefix + "/Active",
                                  QVariant(0), -1, "");
    }

    if (items.power.isNull()) {
        items.power = createItem(direction, Field::POWER, prefix + "/Ac/Power",
                                 QVariant(LIMIT_UNSET), 0, "W");
    }

    for (int i = 0; i < MAX_PHASES; i++) {
        if (i >= phaseCount) {
            deleteItem(items.current[i]);
        } else if (items.current[i].isNull()) {
            items.current[i] = createItem(
                direction,
                static_cast<Field>(static_cast<int>(Field::L1_CURRENT) + i),
                prefix + QString("/Ac/L%1/Current").arg(i + 1),
                QVariant(LIMIT_UNSET), 1, "A");
        }
    }
}

bool PowerGuard::handleWrite(VeQItem *item, QVariant const &value) {
    PowerGuardItem *pgItem = static_cast<PowerGuardItem *>(item);
    Direction direction = pgItem->direction();
    Field field = pgItem->field();

    if (!value.isValid() || !isNumeric(value)) {
        return false;
    }
    double number = value.toDouble();

    Limits proposed = limits(direction);
    if (field == Field::ACTIVE) {
        proposed.active = number != 0;
    } else if (field == Field::POWER) {
        proposed.power = number;
    } else {
        proposed.current[static_cast<int>(field) -
                         static_cast<int>(Field::L1_CURRENT)] = number;
    }

    if (!directionConfig(direction).onChange(direction, field, proposed)) {
        return false;
    }

    if (field == Field::ACTIVE) {
        item->produceValue(QVariant(static_cast<int>(number)));
    } else {
        item->produceValue(QVariant(number));
    }
    return true;
}

PowerGuard::Limits PowerGuard::limits(Direction direction) const {
    DirectionItems const &items = mDirections[directionIndex(direction)];
    Limits limits;

    limits.active = itemActive(items.active);
    limits.power = itemDouble(items.power);
    for (int i = 0; i < MAX_PHASES; i++) {
        limits.current[i] = itemDouble(items.current[i]);
    }
    return limits;
}

void PowerGuard::setActive(Direction direction, bool active) {
    DirectionItems &items = mDirections[directionIndex(direction)];

    if (items.active.isNull()) {
        return;
    }
    items.active->produceValue(QVariant(active ? 1 : 0));
}

void PowerGuard::setLimits(Direction direction, Limits const &limits) {
    DirectionItems &items = mDirections[directionIndex(direction)];

    if (items.active.isNull()) {
        return;
    }

    items.active->produceValue(QVariant(limits.active ? 1 : 0));
    items.power->produceValue(QVariant(limits.power));
    for (int i = 0; i < MAX_PHASES; i++) {
        if (!items.current[i].isNull()) {
            items.current[i]->produceValue(QVariant(limits.current[i]));
        }
    }
}
