# PowerGuard D-Bus API

## Context

PowerGuard is a VenusOS service which has the responsibility to monitor an electrical system at different measurement points and limit the consumption or production of devices downstream of these points.  
Its sole purpose is to prevent fuses and breakers from popping in systems where the consumption or production is expected to occasionally go over the limits supported by a measurement point.

A common example, multiple EV chargers behind a grid connection point.  
A single EV charger at maximum power will not overload the system.  
However, if all EV chargers are at maximum power, it will exceed the capacity of the grid connection point.

Another example, Germany is deploying a regulation where the grid can send limits to households in an emergency situation to limit either consumption or production.  
EV chargers, heat pumps, PV inverters must follow those limits if they were ever to arise.  
Protocols are emerging with the likes of EEBUS to control these devices, but also to receive the limits from the grid meter/gateway.  
At Victron, VenusOS will be able to comply with this regulation and forward limits from the grid onto the devices, so long as these devices implement the PowerGuard API.  
That means a multi rs solar will not need to implement EEBUS to be used in Germany, implementing the PowerGuard API will be sufficient.

## API

**/PowerGuard/Consumption/Active**  
D-Bus type INT32 (i)  
0 \= inactive  
1 \= active  
Anything else \= active

**/PowerGuard/Consumption/Ac/Power**  
D-Bus type DOUBLE (d)  
Unit: W  
-1 \= unset

**/PowerGuard/Consumption/Ac/L1/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/Consumption/Ac/L2/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/Consumption/Ac/L3/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/Production/Active**  
D-Bus type INT32 (i)  
0 \= inactive  
1 \= active  
Anything else \= active

**/PowerGuard/Production/Ac/Power**  
D-Bus type DOUBLE (d)  
Unit: W  
-1 \= unset

**/PowerGuard/Production/Ac/L1/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/Production/Ac/L2/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/Production/Ac/L3/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

## FAQ

### Should the D-Bus paths be available at all times?

No, if for whatever reason control is not available, the paths can be removed or even not populated to start with.  
They can be added and removed at your discretion.
D-Bus has no signal for a removed path, so **invalidate the paths before removing them**, `Active` first, so PowerGuard notices.  
velib does this by itself; the helpers in this repository do it for veutil, velib_python and aiovelib too.

### Can a subset of the D-Bus paths be implemented?

Yes, if the device doesn’t produce, there is no need to implement the production paths.  
Equally, a single phase device only implements the current path of the phase it is connected to.  
PowerGuard applies `Ac/Lx/Current` to phase Lx, whatever the device's `/PhaseSetting`.

### Current and/or Power controlled?

Whether the device is current or power controlled, the internals should not leak through the API.  
The device **must** implement both paths.  
A consumption controlled device should at the minimum implement:  
/PowerGuard/Consumption/Active  
/PowerGuard/Consumption/Ac/Power  
/PowerGuard/Consumption/Ac/Lx/Current, for each phase the device is connected to

If both the current and power limits are set at the same time, **apply the most restrictive one**.

### Can a value be rejected?

Yes, if for whatever reason the value is unacceptable, reject it.

### Can a value be rejected asynchronously?

A new value can be accepted and later on reverted back, that is fine.  
If for whatever reason the limit cannot be respected anymore during limiting, it is acceptable to set the active flag to 0\.  
PowerGuard will eventually retry it.  
If limiting is no longer available, the paths can also be removed to prevent further retries.

### What if the limit resolution doesn’t match the internal resolution?

It is up to you to round it however you want, but it’s best to round on the conservative side.  
Let’s say the limit is 7.8A, but the device resolution is 1A, consider the limit to be 7A.  
PowerGuard will adapt.  
**Do not write the limit back to your device’s resolution**, keep the value as is, but round it internally.

### Is the API versioned?

Not yet.  
If the future requires versioning, a new path will be added, /PowerGuard/Version.  
The lack of a version will refer to this version of the API.

## External Limiting

See [EXTERNAL_LIMITING.md](EXTERNAL_LIMITING.md)

## Helper libraries

This repository provides helpers implementing the API above, so a service only has to decide whether to accept a limit and apply it.  
They publish the paths under an existing item of your service and forward writes coming from D-Bus to a callback.  
For services which are the source of an external limit, see [External limiting helpers](#external-limiting-helpers).

| Directory | Language | Base library |
| --- | --- | --- |
| `velib/` | C | velib (`VeItem`) |
| `veutil/` | C++ / Qt | veutil (`VeQItem`) |
| `velib_python/` | Python | velib_python (`VeDbusService`) |
| `aiovelib/` | Python / asyncio | aiovelib (`Service`) |

All of them behave the same:

- Paths are created with `Active = 0` and limits at `-1`.
- The callback receives the whole state of the direction as it would be after the write, so it can apply the most restrictive limit. Rejecting a write keeps the previous value.
- Writes which are not numeric are rejected without invoking the callback.
- Reconfiguring keeps the values of the paths which remain and invokes no callback. Dropping a direction while it is active is up to the service to handle.
- Paths are removed when no longer supported. The C and C++ helpers leave empty parents in place, velib_python removes them itself. aiovelib has no parent items.
- Paths are invalidated before they are removed, `Active` first, as D-Bus has no signal for a removed path. The Python helpers send this in a single `ItemsChanged`, velib and veutil send one per path.
- The owner side setters update the paths from the service side, e.g. to give up limiting or revert a value asynchronously.

Add the repository as a submodule:

```sh
git submodule add git@github.com:victronenergy/libpowerguard.git ext/libpowerguard
```

### C / velib

With the velib make system, add to your `rules.mk`:

```make
SUBDIRS += ext/libpowerguard/velib/src
INCLUDES += ext/libpowerguard/velib/inc
$T_DEPS += $(call subtree_tgts,$(d)/ext/libpowerguard/velib/src)
```

Your `velib_config_app.h` needs `CFG_WITH_VE_ITEM`, `CFG_WITH_ITEM_UTILS` and `CFG_WITH_FLOAT`, which any service publishing values on D-Bus already has.

```c
#include <powerguard.h>

static veBool onChange(
    PowerGuardDirection direction,
    PowerGuardField changed,
    PowerGuardLimits const* proposed,
    void* ctx) {
    MyDevice* device = ctx;

    /* Unset limits are POWERGUARD_LIMIT_UNSET (-1) */
    if (proposed->power != POWERGUARD_LIMIT_UNSET && proposed->power < device->minPower) {
        return veFalse; /* reject, the path keeps its previous value */
    }

    applyMostRestrictive(device, proposed);
    return veTrue;
}

PowerGuardConfig config = {
    .consumption = {.phaseCount = 3, .onChange = onChange, .ctx = device},
    .production  = {.phaseCount = 0}, /* not supported, paths absent */
};
powerGuardInit(&device->powerGuard, device->root, &config);

/* Later on, e.g. the device turns out to be single phase: L2 and L3 are removed */
config.consumption.phaseCount = 1;
powerGuardConfigure(&device->powerGuard, &config);

/* Limiting can no longer be respected */
powerGuardSetActive(&device->powerGuard, POWERGUARD_CONSUMPTION, veFalse);
```

### C++ / veutil

With qmake, add to your `.pro`:

```qmake
include(ext/libpowerguard/veutil/src/powerguard.pri)
```

```cpp
#include "powerguard.hpp"

PowerGuard::Config config;
config.consumption.phaseCount = 3;
config.consumption.onChange = [this](PowerGuard::Direction direction,
                                     PowerGuard::Field changed,
                                     PowerGuard::Limits const &proposed) {
    // Unset limits are PowerGuard::LIMIT_UNSET (-1)
    if (proposed.power != PowerGuard::LIMIT_UNSET && proposed.power < mMinPower) {
        return false; // reject, the path keeps its previous value
    }

    applyMostRestrictive(proposed);
    return true;
};

mPowerGuard = std::make_unique<PowerGuard>(mServiceRoot); // no paths yet
mPowerGuard->configure(config);

// Later on, e.g. the device turns out to be single phase: L2 and L3 are removed
config.consumption.phaseCount = 1;
mPowerGuard->configure(config);

// Limiting can no longer be respected
mPowerGuard->setActive(PowerGuard::Direction::CONSUMPTION, false);
```

Rejected writes return `1` to the D-Bus `SetValue` call and accepted writes `0`, as velib_python does.  
Destroying the `PowerGuard` removes its paths.

### Python / velib_python

Make the module importable next to velib_python:

```python
sys.path.insert(1, os.path.join(os.path.dirname(__file__), 'ext/libpowerguard/velib_python'))
```

```python
from powerguard import PowerGuard, Config, DirectionConfig, Direction, LIMIT_UNSET

def on_change(direction, changed, proposed):
	# Unset limits are LIMIT_UNSET (-1)
	if proposed.power != LIMIT_UNSET and proposed.power < MIN_POWER:
		return False  # reject, the path keeps its previous value

	apply_most_restrictive(proposed)
	return True

config = Config(consumption=DirectionConfig(phase_count=3, on_change=on_change))

powerguard = PowerGuard(service)  # a VeDbusService, no paths yet
powerguard.configure(config)

# Later on, e.g. the device turns out to be single phase: L2 and L3 are removed
config.consumption.phase_count = 1
powerguard.configure(config)

# Limiting can no longer be respected
powerguard.set_active(Direction.CONSUMPTION, False)
```

`SetValue` returns `0` when accepted, `1` for a non numeric value and `2` when rejected by the callback, as any velib_python path.  
Unlike velib_python's default behaviour, writing the current value again still invokes the callback, like the other helpers.  
`powerguard.remove()` removes the paths. The helper also works with velib_python's `MockDbusService` in your own unit tests.

### Python / aiovelib

Make the module importable next to aiovelib:

```python
sys.path.insert(1, os.path.join(os.path.dirname(__file__), 'ext/libpowerguard/aiovelib'))
```

The API is the same as the velib_python helper, on an aiovelib `Service`:

```python
from powerguard import PowerGuard, Config, DirectionConfig, Direction, LIMIT_UNSET

def on_change(direction, changed, proposed):
	# Unset limits are LIMIT_UNSET (-1)
	if proposed.power != LIMIT_UNSET and proposed.power < MIN_POWER:
		return False  # reject, the path keeps its previous value

	apply_most_restrictive(proposed)
	return True

async def main():
	bus = await MessageBus(bus_type=BusType.SYSTEM).connect()
	async with Service(bus, 'com.victronenergy.evcharger.example') as service:
		powerguard = PowerGuard(service)  # no paths yet
		powerguard.configure(Config(consumption=DirectionConfig(phase_count=3, on_change=on_change)))
		await service.register()

		# Limiting can no longer be respected
		powerguard.set_active(Direction.CONSUMPTION, False)

		await bus.wait_for_disconnect()
```

`on_change` must be a plain function, `configure()` rejects an `async def` callback: the write is answered right away. To reject asynchronously, accept the write and revert it later with `set_limits()`.  
`SetValue` returns `0` when accepted and `1` for a non numeric value or when rejected by the callback, as any aiovelib path.  
Unlike aiovelib's default behaviour, writing the current value again still invokes the callback, like the other helpers.  
`set_limits()` sends a single `ItemsChanged` for all the paths of the direction.  
`powerguard.remove()` removes the paths, and so does closing the service. The helper also works with aiovelib's `MockService` in your own unit tests.

### External limiting helpers

Each directory also has a helper for the [external limiting API](EXTERNAL_LIMITING.md), for services which are the source of a limit, e.g. dbus-eebus.  
A service implements either the device API or the external limiting API, never both, so it uses one of the two helpers.

| Directory | Files |
| --- | --- |
| `velib/` | `inc/powerguard_external_limit.h`, `src/powerguard_external_limit.c` (built by the same `rules.mk`) |
| `veutil/` | `inc/powerguard_external_limit.hpp`, `src/powerguard_external_limit.cpp`, included with `src/powerguard_external_limit.pri` |
| `velib_python/` | `powerguard_external_limit.py` |
| `aiovelib/` | `powerguard_external_limit.py` |

All of them behave the same:

- The paths are read only on D-Bus, only the service sets them. `SetValue` returns `1`, or `-1` with the C helper as velib replies to any rejected write.
- A direction is published when it has a power limit, at least one phase, or both. Each limit path comes with its failsafe path, and a direction always has `Active` and `Failsafe/Duration`. `Name` is optional.
- Paths are created with `Active = 0`, limits at `-1`, `Failsafe/Duration = 0` and `Name = ""`.
- Setting the state of a direction orders the updates so PowerGuard never sees a limit without its failsafe: when deactivating, `Active` is cleared first, otherwise the failsafe values come first, then the limits, then `Active`. The Python helpers send them in a single `ItemsChanged`.
- Reconfiguring keeps the values of the paths which remain. Removing the paths of an active direction lifts the limit.
- Paths are invalidated before they are removed, `Active` first, as D-Bus has no signal for a removed path. The Python helpers send this in a single `ItemsChanged`, velib and veutil send one per path.
- The paths are only removed by an explicit call. Destroying the helper leaves them in place, so that PowerGuard applies the failsafe values when the service goes away while limiting.

`Failsafe/Duration` is published as `INT32`, at most `0x7FFFFFFE` (`0x7FFFFFFF` is velib's invalid value). The C and C++ helpers clamp longer durations.

C / velib:

```c
#include <powerguard_external_limit.h>

PowerGuardExternalLimitConfig config = {
    .name = veTrue,
    .consumption = {.power = veTrue, .phaseCount = 3},
    .production = {.power = veTrue}, /* power only */
};
powerGuardExternalLimitInit(&eebus->limit, eebus->root, &config);
powerGuardExternalLimitSetName(&eebus->limit, "EEBUS"); /* copied */

/* Start from unset values: a limit left at 0 would be a 0 W or 0 A limit */
PowerGuardExternalLimitState state;
powerGuardExternalLimitStateInit(&state);
state.active = veTrue;
state.limit.power = 4200;
state.failsafeDuration = 7200;
state.failsafe.power = 4200;
powerGuardExternalLimitSetState(&eebus->limit, POWERGUARD_CONSUMPTION, &state);

/* The limit is lifted */
powerGuardExternalLimitSetActive(&eebus->limit, POWERGUARD_CONSUMPTION, veFalse);

/* Limiting is no longer offered at all */
powerGuardExternalLimitRemove(&eebus->limit);
```

C++ / veutil, with `include(ext/libpowerguard/veutil/src/powerguard_external_limit.pri)`:

```cpp
#include "powerguard_external_limit.hpp"

PowerGuardExternalLimit::Config config;
config.name = true;
config.consumption.power = true;
config.consumption.phaseCount = 3;

mLimit = std::make_unique<PowerGuardExternalLimit>(mServiceRoot); // no paths yet
mLimit->configure(config);
mLimit->setName("EEBUS");

PowerGuardExternalLimit::State state;
state.active = true;
state.limit.power = 4200;
state.failsafeDuration = 7200;
state.failsafe.power = 4200;
mLimit->setState(PowerGuardExternalLimit::Direction::CONSUMPTION, state);

// Limiting is no longer offered at all, destroying mLimit keeps the paths
mLimit->remove();
```

Python, with velib_python or aiovelib (same API):

```python
from powerguard_external_limit import (PowerGuardExternalLimit, Config, DirectionConfig, Direction,
	State, Values)

limit = PowerGuardExternalLimit(service)  # no paths yet
limit.configure(Config(name=True, consumption=DirectionConfig(power=True, phase_count=3)))
limit.set_name('EEBUS')

limit.set_state(Direction.CONSUMPTION, State(active=True, limit=Values(power=4200),
	failsafe_duration=7200, failsafe=Values(power=4200)))

# Limiting is no longer offered at all
limit.remove()
```

`set_state()` raises `ValueError`, without changing anything, when `failsafe_duration` is not an `int` between `0` and `DURATION_MAX` (`0x7FFFFFFE`).

## Tests

The base libraries are submodules in `ext/`, marked `update = none` so projects adding this repository don't check them out, even with `--recursive`, as they already have their own copy.  
To get them when working on this repository, `--checkout` is required:

```sh
git submodule update --init --checkout
```

Each helper has its own test suite, built with coverage.
Extra arguments are forwarded to the test binary:

```sh
./scripts/test_velib.sh                        # needs cmake
./scripts/test_veutil.sh                       # needs qmake6 (Qt 6) and gtest
./scripts/test_velib_python.sh                 # needs dbus-python, PyGObject and coverage
./scripts/test_aiovelib.sh                     # needs dbus-fast and coverage
./scripts/test_velib.sh --gtest_filter='PowerGuardTest.write*'
```

To also generate an HTML report in `coverage/<helper>/index.html`:

```sh
WITH_HTML_COVERAGE=1 ./scripts/test_velib.sh
```

The velib and veutil tests run against their item trees directly, D-Bus writes are simulated by calling the item setters.  
The velib_python tests use a real `VeDbusService` on a throwaway session bus (`dbus-run-session`) and call `SetValue` on its items with D-Bus typed values.  
The aiovelib tests export a real aiovelib `Service` on a throwaway session bus and send `SetValue` calls to it from a second bus connection.
