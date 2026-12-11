#include "powerguard_external_limit.hpp"

#include <algorithm>

#include <veutil/qt/ve_qitem_utils.hpp>

// Value returned to D-Bus on SetValue, same as velib_python
static constexpr int SET_VALUE_REJECTED = 1;

static QString const directionNames[] = {"Consumption", "Production"};

static int directionIndex(PowerGuardExternalLimit::Direction direction) {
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

// Item published for each path. Only the owner sets it, D-Bus writes are
// rejected.
class PowerGuardReadOnlyItem : public VeQItemQuantity {
  public:
    PowerGuardReadOnlyItem(int decimals, QString const &unit,
                           QVariant const &initial)
        : VeQItemQuantity(decimals, unit, initial) {}

    int setValue(QVariant const &value) override {
        VeQItemQuantity::setValue(value);
        return SET_VALUE_REJECTED;
    }
};

static void deleteItem(QPointer<VeQItem> &item) {
    if (item.isNull()) {
        return;
    }

    // D-Bus has no signal for a removed path. The exporter sends this before
    // the item is removed, which is what PowerGuard sees, as with velib.
    item->produceValue(QVariant());
    item->itemDelete();
    item.clear();
}

static void produce(QPointer<VeQItem> const &item, QVariant const &value) {
    if (!item.isNull()) {
        item->produceValue(value);
    }
}

static QVariant localValue(VeQItem *item) {
    if (item == nullptr) {
        return QVariant();
    }

    QVariant value = item->getLocalValue();
    return isNumeric(value) ? value : QVariant();
}

static double itemDouble(VeQItem *item) {
    QVariant value = localValue(item);
    return value.isValid() ? value.toDouble()
                           : PowerGuardExternalLimit::LIMIT_UNSET;
}

// Other types or out of range values can only be stored bypassing the helper,
// read as 0, as in the C helper
static uint32_t itemDuration(VeQItem *item) {
    QVariant value = localValue(item);
    if (value.userType() != QMetaType::Int) {
        return 0;
    }

    int duration = value.toInt();
    return duration >= 0 &&
                   uint32_t(duration) <= PowerGuardExternalLimit::DURATION_MAX
               ? uint32_t(duration)
               : 0;
}

PowerGuardExternalLimit::PowerGuardExternalLimit(VeQItem *root) : mRoot(root) {}

bool PowerGuardExternalLimit::isConfigValid(Config const &config) {
    for (DirectionConfig const *dirConfig :
         {&config.consumption, &config.production}) {
        if (dirConfig->phaseCount < 0 || dirConfig->phaseCount > MAX_PHASES) {
            return false;
        }
    }
    return true;
}

bool PowerGuardExternalLimit::configure(Config const &config) {
    if (mRoot.isNull() || !isConfigValid(config)) {
        return false;
    }

    ensureItem(mName, config.name, "PowerGuard/ExternalLimit/Name",
               QVariant(QString()), -1, "");
    applyDirection(Direction::CONSUMPTION, config.consumption);
    applyDirection(Direction::PRODUCTION, config.production);
    return true;
}

void PowerGuardExternalLimit::remove() { configure(Config()); }

void PowerGuardExternalLimit::ensureItem(QPointer<VeQItem> &item, bool wanted,
                                         QString const &path,
                                         QVariant const &initial, int decimals,
                                         QString const &unit) {
    if (!wanted) {
        deleteItem(item);
        return;
    }
    if (!item.isNull()) {
        return;
    }

    int separator = path.lastIndexOf('/');
    VeQItem *parent = mRoot->itemGetOrCreate(path.left(separator), false);
    PowerGuardReadOnlyItem *created =
        new PowerGuardReadOnlyItem(decimals, unit, initial);
    parent->itemAddChild(path.mid(separator + 1), created);
    item = created;
}

void PowerGuardExternalLimit::applyValues(ValueItems &items,
                                          QString const &prefix,
                                          DirectionConfig const &dirConfig) {
    ensureItem(items.power, dirConfig.power, prefix + "/Ac/Power",
               QVariant(LIMIT_UNSET), 0, "W");
    for (int i = 0; i < MAX_PHASES; i++) {
        ensureItem(items.current[i], i < dirConfig.phaseCount,
                   prefix + QString("/Ac/L%1/Current").arg(i + 1),
                   QVariant(LIMIT_UNSET), 1, "A");
    }
}

void PowerGuardExternalLimit::applyDirection(Direction direction,
                                             DirectionConfig const &dirConfig) {
    QString prefix =
        "PowerGuard/ExternalLimit/" + directionNames[directionIndex(direction)];
    DirectionItems &items = mDirections[directionIndex(direction)];
    bool supported = dirConfig.power || dirConfig.phaseCount > 0;

    // Active first, so that a removed direction is no longer active before
    // its values disappear
    ensureItem(items.active, supported, prefix + "/Active", QVariant(0), -1,
               "");
    applyValues(items.limit, prefix, dirConfig);
    ensureItem(items.duration, supported, prefix + "/Failsafe/Duration",
               QVariant(0), 0, "s");
    applyValues(items.failsafe, prefix + "/Failsafe", dirConfig);
}

QString PowerGuardExternalLimit::name() const {
    if (mName.isNull()) {
        return QString();
    }

    QVariant value = mName->getLocalValue();
    return value.userType() == QMetaType::QString ? value.toString()
                                                  : QString();
}

void PowerGuardExternalLimit::setName(QString const &name) {
    produce(mName, QVariant(name));
}

PowerGuardExternalLimit::State
PowerGuardExternalLimit::state(Direction direction) const {
    DirectionItems const &items = mDirections[directionIndex(direction)];
    State state;

    QVariant active = localValue(items.active);
    state.active = active.isValid() && active.toDouble() != 0;
    state.limit.power = itemDouble(items.limit.power);
    state.failsafeDuration = itemDuration(items.duration);
    state.failsafe.power = itemDouble(items.failsafe.power);
    for (int i = 0; i < MAX_PHASES; i++) {
        state.limit.current[i] = itemDouble(items.limit.current[i]);
        state.failsafe.current[i] = itemDouble(items.failsafe.current[i]);
    }
    return state;
}

void PowerGuardExternalLimit::setState(Direction direction,
                                       State const &state) {
    DirectionItems &items = mDirections[directionIndex(direction)];

    if (!state.active) {
        produce(items.active, QVariant(0));
    }

    produce(items.duration,
            QVariant(int(std::min(state.failsafeDuration, DURATION_MAX))));
    produce(items.failsafe.power, QVariant(state.failsafe.power));
    for (int i = 0; i < MAX_PHASES; i++) {
        produce(items.failsafe.current[i], QVariant(state.failsafe.current[i]));
    }

    produce(items.limit.power, QVariant(state.limit.power));
    for (int i = 0; i < MAX_PHASES; i++) {
        produce(items.limit.current[i], QVariant(state.limit.current[i]));
    }

    if (state.active) {
        produce(items.active, QVariant(1));
    }
}

void PowerGuardExternalLimit::setActive(Direction direction, bool active) {
    produce(mDirections[directionIndex(direction)].active,
            QVariant(active ? 1 : 0));
}
