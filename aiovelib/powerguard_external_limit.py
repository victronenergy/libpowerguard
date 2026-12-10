# PowerGuard external limiting D-Bus API helper.
#
# Publishes the /PowerGuard/ExternalLimit/... paths (see EXTERNAL_LIMITING.md)
# on an existing aiovelib Service. The paths are read only on D-Bus, only the
# owner sets them.
#
# Requires aiovelib to be importable. All calls must be made from the asyncio
# event loop running the service.

import dataclasses
from enum import IntEnum
from typing import List

from aiovelib.service import IntegerItem, DoubleItem, TextItem

MAX_PHASES = 3

# Value of a limit which is not set
LIMIT_UNSET = -1.0

# Failsafe/Duration is published as INT32. 0x7FFFFFFF is velib's invalid
# value, so the C helper can't publish it, and no helper does.
DURATION_MAX = 0x7FFFFFFE


class Direction(IntEnum):
	CONSUMPTION = 0
	PRODUCTION = 1


# Limits which are not set, or not published, are LIMIT_UNSET.
@dataclasses.dataclass
class Values:
	power: float = LIMIT_UNSET  # W
	current: List[float] = dataclasses.field(default_factory=lambda: [LIMIT_UNSET] * MAX_PHASES)  # A, [0] = L1


@dataclasses.dataclass
class State:
	active: bool = False
	limit: Values = dataclasses.field(default_factory=Values)
	failsafe_duration: int = 0  # s
	failsafe: Values = dataclasses.field(default_factory=Values)


# A direction is published when it has a power limit or at least one phase.
# Each limit path comes with its failsafe path.
@dataclasses.dataclass
class DirectionConfig:
	power: bool = False  # Ac/Power and Failsafe/Ac/Power
	phase_count: int = 0  # Ac/Lx/Current and Failsafe/Ac/Lx/Current, x = 1..phase_count


@dataclasses.dataclass
class Config:
	name: bool = False  # /PowerGuard/ExternalLimit/Name
	consumption: DirectionConfig = dataclasses.field(default_factory=DirectionConfig)
	production: DirectionConfig = dataclasses.field(default_factory=DirectionConfig)


PREFIX = '/PowerGuard/ExternalLimit'
NAME_PATH = PREFIX + '/Name'


class _DirectionPaths(object):
	def __init__(self, name):
		prefix = PREFIX + '/' + name
		self.active = prefix + '/Active'
		self.power = prefix + '/Ac/Power'
		self.current = [prefix + '/Ac/L%d/Current' % (i + 1) for i in range(MAX_PHASES)]
		self.duration = prefix + '/Failsafe/Duration'
		self.failsafe_power = prefix + '/Failsafe/Ac/Power'
		self.failsafe_current = [prefix + '/Failsafe/Ac/L%d/Current' % (i + 1) for i in range(MAX_PHASES)]


_PATHS = {
	Direction.CONSUMPTION: _DirectionPaths('Consumption'),
	Direction.PRODUCTION: _DirectionPaths('Production'),
}


def _is_numeric(value):
	# bool is an int in Python, but not a valid value for these paths
	return isinstance(value, (int, float)) and not isinstance(value, bool)


def _is_duration(value):
	return _is_numeric(value) and isinstance(value, int) and 0 <= value <= DURATION_MAX


def _text(value, fmt):
	# The service could store anything bypassing the helper
	return fmt % value if _is_numeric(value) else str(value)


def _text_power(value):
	return _text(value, '%.0fW')


def _text_current(value):
	return _text(value, '%.1fA')


def _text_duration(value):
	return _text(value, '%ds')


class _ReadOnlyItem(object):
	# SetValue already returns 1 as the items are not writeable. This also
	# rejects set_value(), used to simulate writes with aiovelib's MockService,
	# even with the current value.
	def _set_value(self, v):
		raise ValueError(v)


class _NameItem(_ReadOnlyItem, TextItem):
	pass


class _ActiveItem(_ReadOnlyItem, IntegerItem):
	pass


class _LimitItem(_ReadOnlyItem, DoubleItem):
	pass


class _DurationItem(_ReadOnlyItem, IntegerItem):
	pass


class PowerGuardExternalLimit(object):
	# No path is published until configure() is called.
	def __init__(self, service):
		self._service = service
		self._config = Config()
		# Published paths
		self._paths = set()

	# Change the configuration at any time.
	# Paths which are no longer supported are removed, new paths are added
	# with Active = 0, limits = LIMIT_UNSET, Failsafe/Duration = 0 and
	# Name = '', and paths which remain keep their value. Returns False,
	# without changing anything, when the config is invalid.
	# Removing the paths of an active direction lifts the external limit.
	def configure(self, config):
		if not self._is_config_valid(config):
			return False

		# Copied so later changes by the caller only apply on configure()
		self._config = Config(
			name=config.name,
			consumption=dataclasses.replace(config.consumption),
			production=dataclasses.replace(config.production))

		wanted = self._wanted_paths()
		removed = [p for p in self._all_paths() if p in self._paths and p not in wanted]
		# D-Bus has no signal for a removed path. Invalidating them first, in
		# one ItemsChanged with Active first, is what PowerGuard sees.
		if removed:
			with self._service as changes:
				for path in removed:
					changes[path] = None
		for path in removed:
			self._delete(path)
		for path, (itemtype, initial, text) in wanted.items():
			if path not in self._paths:
				self._create(path, itemtype, initial, text)
		return True

	# Removes all paths, which lifts the external limit. Only call this to
	# give up limiting on purpose: when the service goes away while the
	# limit is active, PowerGuard applies the failsafe values instead.
	def remove(self):
		self.configure(Config())

	# '' when the name path is not published.
	def name(self):
		if NAME_PATH not in self._paths:
			return ''
		value = self._service[NAME_PATH]
		return value if isinstance(value, str) else ''

	# Ignored when the name path is not published.
	def set_name(self, name):
		if NAME_PATH in self._paths:
			self._service.get_item(NAME_PATH).set_local_value(str(name))

	# Current state of a direction. Values which are not published are
	# unset, a direction which is not published is inactive.
	def state(self, direction):
		paths = _PATHS[direction]
		state = State()
		state.active = self._read(paths.active, 0) != 0
		state.limit.power = self._read(paths.power, LIMIT_UNSET)
		# Out of range values can only be stored bypassing the helper
		duration = self._read(paths.duration, 0)
		state.failsafe_duration = duration if _is_duration(duration) else 0
		state.failsafe.power = self._read(paths.failsafe_power, LIMIT_UNSET)
		for i in range(MAX_PHASES):
			state.limit.current[i] = self._read(paths.current[i], LIMIT_UNSET)
			state.failsafe.current[i] = self._read(paths.failsafe_current[i], LIMIT_UNSET)
		return state

	# Publishes the whole state of a direction in one ItemsChanged. Values of
	# paths which are not published are ignored.
	# When deactivating, Active is cleared first. Otherwise the failsafe
	# values come first, then the limits, then Active, so the published
	# limit always has its failsafe.
	# Raises ValueError, without changing anything, when failsafe_duration
	# is not an int in 0..DURATION_MAX.
	def set_state(self, direction, state):
		duration = state.failsafe_duration
		if not _is_duration(duration):
			raise ValueError('failsafe_duration must be an int in 0..%d' % DURATION_MAX)

		paths = _PATHS[direction]
		values = [(paths.duration, duration)]
		values += self._published_values(paths.failsafe_power, paths.failsafe_current, state.failsafe)
		values += self._published_values(paths.power, paths.current, state.limit)
		if state.active:
			values.append((paths.active, 1))
		else:
			values.insert(0, (paths.active, 0))

		with self._service as changes:
			for path, value in values:
				if path in self._paths:
					changes[path] = value

	# Ignored for a direction which is not published.
	def set_active(self, direction, active):
		path = _PATHS[direction].active
		if path in self._paths:
			self._service.get_item(path).set_local_value(1 if active else 0)

	# Only reads the values of published paths, so a current list can be
	# shorter than MAX_PHASES and unpublished values are ignored. Converted
	# before anything is sent, so an invalid value changes nothing.
	def _published_values(self, power_path, current_paths, values):
		result = []
		if power_path in self._paths:
			result.append((power_path, float(values.power)))
		for i, path in enumerate(current_paths):
			if path in self._paths:
				result.append((path, float(values.current[i])))
		return result

	@staticmethod
	def _is_config_valid(config):
		if not isinstance(config.name, bool):
			return False
		for dir_config in (config.consumption, config.production):
			if not isinstance(dir_config.power, bool):
				return False
			if not isinstance(dir_config.phase_count, int) or isinstance(dir_config.phase_count, bool):
				return False
			if not 0 <= dir_config.phase_count <= MAX_PHASES:
				return False
		return True

	@staticmethod
	def _all_paths():
		paths = [NAME_PATH]
		for p in _PATHS.values():
			paths += [p.active, p.power] + p.current + [p.duration, p.failsafe_power] + p.failsafe_current
		return paths

	# path -> (item type, initial value, text), in creation order
	def _wanted_paths(self):
		wanted = {}
		if self._config.name:
			wanted[NAME_PATH] = (_NameItem, '', None)
		for direction, dir_config in ((Direction.CONSUMPTION, self._config.consumption),
				(Direction.PRODUCTION, self._config.production)):
			if not dir_config.power and dir_config.phase_count == 0:
				continue
			paths = _PATHS[direction]
			wanted[paths.active] = (_ActiveItem, 0, None)
			if dir_config.power:
				wanted[paths.power] = (_LimitItem, LIMIT_UNSET, _text_power)
			for i in range(dir_config.phase_count):
				wanted[paths.current[i]] = (_LimitItem, LIMIT_UNSET, _text_current)
			wanted[paths.duration] = (_DurationItem, 0, _text_duration)
			if dir_config.power:
				wanted[paths.failsafe_power] = (_LimitItem, LIMIT_UNSET, _text_power)
			for i in range(dir_config.phase_count):
				wanted[paths.failsafe_current[i]] = (_LimitItem, LIMIT_UNSET, _text_current)
		return wanted

	def _create(self, path, itemtype, initial, text):
		self._service.add_item(itemtype(path, initial, writeable=False, text=text))
		self._paths.add(path)

	def _delete(self, path):
		self._service.remove_item(path)
		self._paths.remove(path)

	def _read(self, path, default):
		if path not in self._paths:
			return default
		value = self._service[path]
		if not _is_numeric(value):
			return default
		return value
