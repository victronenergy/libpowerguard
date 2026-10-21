#pragma once

/*
 * PowerGuard D-Bus API helper.
 *
 * Publishes the PowerGuard/... paths (see README.md) under an existing VeQItem
 * root of the service and forwards writes coming from D-Bus to the service
 * through a callback.
 *
 * Must be used from the Qt main thread, callbacks are invoked from it.
 */

#include <array>
#include <functional>

#include <QPointer>
#include <veutil/qt/ve_qitem.hpp>

class PowerGuardItem;

class PowerGuard {
  public:
    static constexpr int MAX_PHASES = 3;
    static constexpr double LIMIT_UNSET = -1.0;

    enum class Direction { CONSUMPTION = 0, PRODUCTION, COUNT };

    // The path which triggered the callback
    enum class Field { ACTIVE = 0, POWER, L1_CURRENT, L2_CURRENT, L3_CURRENT };

    // Limits which are not set, or not supported (phase >= phaseCount), are
    // LIMIT_UNSET.
    struct Limits {
        bool active = false;
        double power = LIMIT_UNSET; // W
        std::array<double, MAX_PHASES> current = {LIMIT_UNSET, LIMIT_UNSET,
                                                  LIMIT_UNSET}; // A, [0] = L1
    };

    /*
     * Called when one of the paths of a direction is written from D-Bus.
     * `proposed` is the state of the direction as it would be after the
     * write. Return true to accept the write, false to reject it, in which
     * case the path keeps its previous value.
     * The written value is applied after the callback returns, so the
     * callback must not change the written path itself.
     */
    using Callback = std::function<bool(Direction direction, Field changed,
                                        Limits const &proposed)>;

    struct DirectionConfig {
        int phaseCount = 0; // 0 = not supported (paths absent), 1..3
        Callback onChange;  // required when phaseCount > 0
    };

    struct Config {
        DirectionConfig consumption;
        DirectionConfig production;
    };

    // No path is published until configure() is called.
    explicit PowerGuard(VeQItem *root);

    // Removes all PowerGuard paths.
    ~PowerGuard();

    PowerGuard(PowerGuard const &) = delete;
    PowerGuard &operator=(PowerGuard const &) = delete;

    /*
     * Change the configuration at any time.
     * Paths which are no longer supported are removed, new paths are added
     * with Active = 0 and limits = LIMIT_UNSET and paths which remain keep
     * their value. No callback is invoked. Returns false, without changing
     * anything, when the config is invalid.
     */
    bool configure(Config const &config);

    // Current state of a direction. All fields are unset for an unsupported
    // direction.
    Limits limits(Direction direction) const;

    /*
     * Owner side updates, e.g. to give up limiting or revert a limit
     * asynchronously. No callback is invoked. Ignored for an unsupported
     * direction, limits of unsupported phases are ignored.
     */
    void setActive(Direction direction, bool active);
    void setLimits(Direction direction, Limits const &limits);

  private:
    friend class PowerGuardItem;

    struct DirectionItems {
        QPointer<VeQItem> active;
        QPointer<VeQItem> power;
        std::array<QPointer<VeQItem>, MAX_PHASES> current;
    };

    static bool isConfigValid(Config const &config);
    DirectionConfig const &directionConfig(Direction direction) const;
    void applyDirection(Direction direction);
    QPointer<VeQItem> createItem(Direction direction, Field field,
                                 QString const &path, QVariant const &initial,
                                 int decimals, QString const &unit);
    bool handleWrite(VeQItem *item, QVariant const &value);

    QPointer<VeQItem> mRoot;
    Config mConfig;
    std::array<DirectionItems, static_cast<int>(Direction::COUNT)> mDirections;
};
