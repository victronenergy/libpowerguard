# AGENTS.md

Notes for coding agents working on libpowerguard. The user-facing docs are in [README.md](README.md). It holds the D-Bus API spec, the FAQ and integration snippets. Read it before you change behaviour.

## What this is

PowerGuard is a VenusOS service that sends consumption and production limits to devices under these D-Bus paths:

```
/PowerGuard/{Consumption,Production}/Active            int  (0 = inactive)
/PowerGuard/{Consumption,Production}/Ac/Power          double, W
/PowerGuard/{Consumption,Production}/Ac/L{1,2,3}/Current double, A
```

This repo has four helpers that publish those paths on a device service and pass incoming writes to a callback. The helpers are small. Most of the repo is tests.

| Dir | Lang | Base lib (submodule) | Source | Tests |
| --- | --- | --- | --- | --- |
| `velib/` | C99 | `ext/velib` (`VeItem`, private repo) | `inc/powerguard.h`, `src/powerguard.c`, `src/rules.mk` | `tests/` CMake + GoogleTest (fetched) + vendored `fff.h` |
| `veutil/` | C++17 / Qt6 | `ext/veutil` (`VeQItem`) | `inc/powerguard.hpp`, `src/powerguard.cpp`, `src/powerguard.pri` | `tests/` qmake + system gtest |
| `velib_python/` | Python 3 | `ext/velib_python` (`VeDbusService`) | `powerguard.py` | `tests/` unittest on a real session bus |
| `aiovelib/` | Python 3 / asyncio | `ext/aiovelib` (`Service`, dbus-fast) | `powerguard.py` | `tests/` unittest (`IsolatedAsyncioTestCase`) on a real session bus |

## Keep the helpers in sync

The helpers are meant to behave the same. The README's "All of them behave the same" list is the contract. When you change behaviour in one helper, make the same change in the other three, add a test to each of the four suites, and update the README. Test names already match across the suites (e.g. `writeRejected` / `WriteRejected` / `test_write_rejected`, the same name in both Python suites), so you can find a test's counterpart by name.

The shared behaviour:
- A direction with `phaseCount` 0 is unsupported and has no paths. A direction with 1..3 phases needs a callback. An invalid config returns false and changes nothing.
- New paths start with `Active = 0` and limits at `LIMIT_UNSET` (-1).
- A D-Bus write builds `proposed`, the full state of that direction as it would be after the write. That goes to `onChange(direction, changedField, proposed)`. If the callback returns false, the write is rejected and the old value stays. The value is stored **after** the callback returns, so the callback must not write the same path.
- Non-numeric writes are rejected before the callback runs (both Python helpers also reject `bool`). `Active` is stored as an int and limits as a float.
- Reconfiguring keeps the values of paths that remain, creates new paths with initial values, removes dropped paths, and never calls the callback.
- Removed paths are invalidated first, `Active` before the limits, because D-Bus has no removal signal and this is the only way PowerGuard notices. velib does it itself in `veItemDeleteBranch`. The C++ helper calls `produceValue(QVariant())`, which veutil's exporter sends before the item goes. Both Python helpers set them to `None` in one `with service` batch. The suites check this in `removedPathsInvalidatedFirst` / `RemovedPathsInvalidatedFirst` / `test_removed_paths_invalidated_first`.
- The owner-side setters `setActive` and `setLimits` run no callback. They do nothing for an unsupported direction and skip phases that have no path.
- Getting limits for an unsupported path or direction returns unset/false.

The helpers differ on purpose in a few places:
- **C**: `powerGuardInit` creates paths right away. The C++ and Python constructors create none until `configure()`. C uses `float`. C++ and Python use `double`.
- **C/C++**: empty parent items are left in place when paths are removed. velib_python removes empty parents itself. aiovelib exports each path as its own object and has no parent items.
- **C++**: `SetValue` returns 0 (ok) or 1 (rejected). veutil deletes items later, so `PowerGuardItem::detach()` cuts the link to the owner when an item is removed. The destructor removes all paths.
- **Python (velib_python)**: `SetValue` returns 0 (ok), 1 (non-numeric, via `coerce_value` raising) or 2 (rejected by the callback). `is_equal` always returns False, so writing the current value again still calls the callback. `configure()` copies the config, so later changes by the caller have no effect until the next `configure()`. `_on_change` checks for numbers again because `MockDbusService` skips the item's `coerce_value`. `remove()` drops all paths.
- **aiovelib**: same API and `configure()` copy as velib_python. `SetValue` returns 0 (ok) or 1 (non-numeric or rejected). The items set `valuetype` to a function that raises `TypeError` for non-numbers, because aiovelib's `SetValue` would otherwise turn `'5'` or `True` into a number. `_PowerGuardItem._set_value` skips aiovelib's same-value shortcut, so writing the current value again still calls the callback. `configure()` rejects an `async def` callback, because the write is answered right away. `set_limits()` sends one `ItemsChanged` through the service's `with` batch. `MockService` writes go through the item's `set_value()`, so `_on_change` needs no second number check.

## Build, test, format

The submodules in `ext/` are marked `update = none` so projects that use this repo don't pull them in. To check them out here:

```sh
git submodule update --init --checkout
```

```sh
./scripts/test_velib.sh          # cmake + lcov; extra args go to gtest, e.g. --gtest_filter='PowerGuardTest.write*'
./scripts/test_veutil.sh         # qmake6, gtest, lcov; uses `nproc`
./scripts/test_velib_python.sh   # dbus-run-session; PYTHON=... must have dbus-python, PyGObject, coverage; extra args go to unittest
./scripts/test_aiovelib.sh       # dbus-run-session; PYTHON=... must have dbus-fast (or dbus-next), coverage; extra args go to unittest
WITH_HTML_COVERAGE=1 ./scripts/<script>   # report in coverage/<helper>/index.html
./scripts/check-formatting.sh    # clang-format --dry-run -Werror on velib/ and veutil/ (CI uses clang-format 21)
```

The scripts build into `build-tests/<helper>/` (gitignored). Coverage covers only the helper source file. CI (`.github/workflows/`) runs formatting and the four suites on Ubuntu on every push. velib is a private repo, so CI fetches it with a `DEPLOY_KEY` secret. veutil, velib_python and aiovelib are fetched over HTTPS. The aiovelib job installs dbus-fast and coverage with pip on `actions/setup-python`.

Style:
- C/C++: `.clang-format` (LLVM base, 4-space indent). `fff.h` is vendored, so leave it unformatted. Run `clang-format -i` on changed files.
- Python: **tabs**, as velib_python and aiovelib use. clang-format does not cover Python.
- Comments are short plain sentences. Public API docs go in the header, or in comments above the definitions in Python.
- Commits: conventional-commit style (`ci: ...`, `build(ci): ...`).

## Local environment notes

The checkout is shared between a macOS machine and a Linux VM (aarch64, `/home/nils/shared/Documents/libpowerguard`). Expected results: velib 31 tests, veutil 35, velib_python 38 (4 of them in `PowerGuardMockDbusServiceTest`), aiovelib 41 (5 of them in `PowerGuardMockServiceTest`). Both Python suites have 100% coverage of their `powerguard.py`.

The project was renamed from `powerguard-api`, so old paths may show up in caches. `build-tests/velib` and `build-tests/veutil` were generated at the old VM path `/home/nils/shared/Documents/powerguard-api`, so `test_velib.sh` fails with a CMakeCache mismatch on both machines. Delete those dirs (after asking) or build into another directory. `.vscode/settings.json` (gitignored) points to the old Mac path `/Users/nilscitoleux/Documents/powerguard-api`.

Linux VM (checked 2026-12-03):
- All four suites pass. The submodules are checked out, and `qmake6`, `nproc`, `dbus-run-session`, `cmake` and `lcov` are installed. `python3` is `~/venv/bin/python3` and has dbus-python, PyGObject, dbus-fast and coverage.
- `check-formatting.sh` passes, but the local clang-format is 18 while CI uses 21. A formatting difference between the two versions only shows up in CI.

macOS (checked 2026-12-03):
- `check-formatting.sh` passes (Homebrew clang-format 21).
- The velib suite passes in a fresh build dir.
- `test_veutil.sh` does not run because `qmake6` and `nproc` are missing. `test_velib_python.sh` does not run because `dbus-run-session` fails on launchd, and `test_aiovelib.sh` needs it too. Run these on the Linux VM or rely on CI.

## Integration (how consumers use it)

Consumers add this repo as the `ext/libpowerguard` submodule:
- velib make: `SUBDIRS += ext/libpowerguard/velib/src`, plus the include dir. The app config needs `CFG_WITH_VE_ITEM`, `CFG_WITH_ITEM_UTILS` and `CFG_WITH_FLOAT`.
- qmake: `include(ext/libpowerguard/veutil/src/powerguard.pri)`.
- Python: add `ext/libpowerguard/velib_python` or `ext/libpowerguard/aiovelib` to `sys.path`. Both modules are named `powerguard`.

If you rename these files or move them to other directories, consumer builds will break.
