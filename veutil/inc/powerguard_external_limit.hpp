#pragma once

/*
 * PowerGuard external limiting D-Bus API helper.
 *
 * Publishes the PowerGuard/ExternalLimit/... paths (see EXTERNAL_LIMITING.md)
 * under an existing VeQItem root of the service. The paths are read only on
 * D-Bus, only the owner sets them.
 *
 * A service implements either this API or the device API (powerguard.hpp),
 * never both.
 *
 * Must be used from the Qt main thread.
 */

#include <array>
#include <cstdint>

#include <QPointer>
#include <QString>
#include <veutil/qt/ve_qitem.hpp>

class PowerGuardExternalLimit {
  public:
    static constexpr int MAX_PHASES = 3;
    static constexpr double LIMIT_UNSET = -1.0;
    // Failsafe/Duration is published as INT32. 0x7FFFFFFF is velib's invalid
    // value, so no helper publishes it. Longer durations are clamped.
    static constexpr uint32_t DURATION_MAX = 0x7FFFFFFE;

    enum class Direction { CONSUMPTION = 0, PRODUCTION, COUNT };

    // Limits which are not set, or not published, are LIMIT_UNSET.
    struct Values {
        double power = LIMIT_UNSET; // W
        std::array<double, MAX_PHASES> current = {LIMIT_UNSET, LIMIT_UNSET,
                                                  LIMIT_UNSET}; // A, [0] = L1
    };

    struct State {
        bool active = false;
        Values limit;
        uint32_t failsafeDuration = 0; // s, at most DURATION_MAX
        Values failsafe;
    };

    /*
     * A direction is published when it has a power limit or at least one
     * phase. Each limit path comes with its failsafe path.
     */
    struct DirectionConfig {
        bool power = false; // Ac/Power and Failsafe/Ac/Power
        int phaseCount = 0; // Ac/Lx/Current and Failsafe/Ac/Lx/Current,
                            // x = 1..phaseCount
    };

    struct Config {
        bool name = false; // PowerGuard/ExternalLimit/Name
        DirectionConfig consumption;
        DirectionConfig production;
    };

    // No path is published until configure() is called.
    explicit PowerGuardExternalLimit(VeQItem *root);

    /*
     * Leaves the paths in place, so that PowerGuard applies the failsafe
     * values when the service goes away while the limit is active. Call
     * remove() to lift the limit on purpose.
     */
    ~PowerGuardExternalLimit() = default;

    PowerGuardExternalLimit(PowerGuardExternalLimit const &) = delete;
    PowerGuardExternalLimit &
    operator=(PowerGuardExternalLimit const &) = delete;

    /*
     * Change the configuration at any time.
     * Paths which are no longer supported are removed, new paths are added
     * with Active = 0, limits = LIMIT_UNSET, Failsafe/Duration = 0 and
     * Name = "", and paths which remain keep their value. Returns false,
     * without changing anything, when the config is invalid.
     * Removing the paths of an active direction lifts the external limit.
     */
    bool configure(Config const &config);

    // Removes all paths, which lifts the external limit.
    void remove();

    // "" when the name path is not published.
    QString name() const;
    // Ignored when the name path is not published.
    void setName(QString const &name);

    // Current state of a direction. Values which are not published are
    // unset, a direction which is not published is inactive.
    State state(Direction direction) const;

    /*
     * Publishes the whole state of a direction. Values of paths which are not
     * published are ignored.
     * When deactivating, Active is cleared first. Otherwise the failsafe
     * values come first, then the limits, then Active, so the published limit
     * always has its failsafe.
     */
    void setState(Direction direction, State const &state);

    // Ignored for a direction which is not published.
    void setActive(Direction direction, bool active);

  private:
    struct ValueItems {
        QPointer<VeQItem> power;
        std::array<QPointer<VeQItem>, MAX_PHASES> current;
    };

    struct DirectionItems {
        QPointer<VeQItem> active;
        ValueItems limit;
        QPointer<VeQItem> duration;
        ValueItems failsafe;
    };

    static bool isConfigValid(Config const &config);
    void applyDirection(Direction direction, DirectionConfig const &dirConfig);
    void applyValues(ValueItems &items, QString const &prefix,
                     DirectionConfig const &dirConfig);
    void ensureItem(QPointer<VeQItem> &item, bool wanted, QString const &path,
                    QVariant const &initial, int decimals, QString const &unit);

    QPointer<VeQItem> mRoot;
    QPointer<VeQItem> mName;
    std::array<DirectionItems, static_cast<int>(Direction::COUNT)> mDirections;
};
