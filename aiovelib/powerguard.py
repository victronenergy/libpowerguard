# PowerGuard D-Bus API helper.
#
# Publishes the /PowerGuard/... paths (see README.md) on an existing aiovelib
# Service and forwards writes coming from D-Bus to the service through a
# callback.
#
# Requires aiovelib to be importable. All calls must be made from the asyncio
# event loop running the service, callbacks are invoked from it.

import dataclasses
from enum import IntEnum
from inspect import iscoroutinefunction
from typing import Callable, List, Optional

from aiovelib.service import IntegerItem, DoubleItem

MAX_PHASES = 3

# Value of a limit which is not set
LIMIT_UNSET = -1.0


class Direction(IntEnum):
	CONSUMPTION = 0
	PRODUCTION = 1


# The path which triggered the callback
class Field(IntEnum):
	ACTIVE = 0
	POWER = 1
	L1_CURRENT = 2
	L2_CURRENT = 3
	L3_CURRENT = 4


# Limits which are not set, or not supported (phase >= phase_count), are
# LIMIT_UNSET.
@dataclasses.dataclass
class Limits:
	active: bool = False
	power: float = LIMIT_UNSET  # W
	current: List[float] = dataclasses.field(default_factory=lambda: [LIMIT_UNSET] * MAX_PHASES)  # A, [0] = L1


# on_change(direction, changed, proposed) is called when one of the paths of
# a direction is written from D-Bus. `proposed` is the state of the direction
# as it would be after the write. Return True to accept the write, False to
# reject it, in which case the path keeps its previous value.
# The written value is applied after the callback returns, so the callback
# must not change the written path itself.
# The callback must be a plain function, not a coroutine function: the write
# is answered right away. To reject asynchronously, accept and revert later
# with set_limits().
@dataclasses.dataclass
class DirectionConfig:
	phase_count: int = 0  # 0 = not supported (paths absent), 1..3
	on_change: Optional[Callable[[Direction, Field, Limits], bool]] = None  # required when phase_count > 0


@dataclasses.dataclass
class Config:
	consumption: DirectionConfig = dataclasses.field(default_factory=DirectionConfig)
	production: DirectionConfig = dataclasses.field(default_factory=DirectionConfig)


_DIRECTION_NAMES = {
	Direction.CONSUMPTION: 'Consumption',
	Direction.PRODUCTION: 'Production',
}


def _is_numeric(value):
	# bool is an int in Python, but not a valid value for these paths
	return isinstance(value, (int, float)) and not isinstance(value, bool)


def _numeric(convert):
	# aiovelib converts writes with valuetype, which would accept '5' or True.
	# Raising TypeError makes SetValue return 1 before the callback runs.
	def valuetype(value):
		if not _is_numeric(value):
			raise TypeError('not a number')
		return convert(value)
	return staticmethod(valuetype)


class _PowerGuardItem(object):
	# Always forward writes to the callback, even when the value doesn't
	# change. The value is stored after the callback accepts it.
	def _set_value(self, v):
		if not self.onchange(v):
			raise ValueError(v)
		return self._set_local_value(v)


class _ActiveItem(_PowerGuardItem, IntegerItem):
	valuetype = _numeric(int)


class _LimitItem(_PowerGuardItem, DoubleItem):
	valuetype = _numeric(float)


def _path(direction, field):
	prefix = '/PowerGuard/' + _DIRECTION_NAMES[direction]
	if field == Field.ACTIVE:
		return prefix + '/Active'
	if field == Field.POWER:
		return prefix + '/Ac/Power'
	return prefix + '/Ac/L%d/Current' % (field - Field.L1_CURRENT + 1)


def _text(value, fmt):
	# The service could store anything bypassing the helper
	return fmt % value if _is_numeric(value) else str(value)


def _text_power(value):
	return _text(value, '%.0fW')


def _text_current(value):
	return _text(value, '%.1fA')


class PowerGuard(object):
	# No path is published until configure() is called.
	def __init__(self, service):
		self._service = service
		self._config = Config()
		# Published paths, path -> (direction, field)
		self._paths = {}

	# Change the configuration at any time.
	# Paths which are no longer supported are removed, new paths are added
	# with Active = 0 and limits = LIMIT_UNSET and paths which remain keep
	# their value. No callback is invoked. Returns False, without changing
	# anything, when the config is invalid.
	def configure(self, config):
		if not self._is_config_valid(config):
			return False

		# Copied so later changes by the caller only apply on configure()
		self._config = Config(
			consumption=dataclasses.replace(config.consumption),
			production=dataclasses.replace(config.production))
		for direction in Direction:
			self._apply_direction(direction)
		return True

	# Removes all PowerGuard paths.
	def remove(self):
		self.configure(Config())

	# Current state of a direction. All fields are unset for an unsupported
	# direction.
	def limits(self, direction):
		limits = Limits()
		limits.active = self._read(_path(direction, Field.ACTIVE), False) != 0
		limits.power = self._read(_path(direction, Field.POWER), LIMIT_UNSET)
		for i in range(MAX_PHASES):
			limits.current[i] = self._read(_path(direction, Field.L1_CURRENT + i), LIMIT_UNSET)
		return limits

	# Owner side updates, e.g. to give up limiting or revert a limit
	# asynchronously. No callback is invoked. Ignored for an unsupported
	# direction, limits of unsupported phases are ignored. set_limits() sends
	# a single ItemsChanged for all paths.
	def set_active(self, direction, active):
		path = _path(direction, Field.ACTIVE)
		if path in self._paths:
			self._service.get_item(path).set_local_value(1 if active else 0)

	def set_limits(self, direction, limits):
		# Only the values of published paths are read, so a current list can be
		# shorter than MAX_PHASES. Converted before anything is sent, so an
		# invalid value changes nothing.
		values = []
		for field in Field:
			path = _path(direction, field)
			if path not in self._paths:
				continue
			if field == Field.ACTIVE:
				value = 1 if limits.active else 0
			elif field == Field.POWER:
				value = float(limits.power)
			else:
				value = float(limits.current[field - Field.L1_CURRENT])
			values.append((path, value))

		with self._service as changes:
			for path, value in values:
				changes[path] = value

	@staticmethod
	def _is_config_valid(config):
		for dir_config in (config.consumption, config.production):
			if not isinstance(dir_config.phase_count, int) or not 0 <= dir_config.phase_count <= MAX_PHASES:
				return False
			if dir_config.phase_count == 0:
				continue
			if not callable(dir_config.on_change) or iscoroutinefunction(dir_config.on_change):
				return False
		return True

	def _direction_config(self, direction):
		if direction == Direction.CONSUMPTION:
			return self._config.consumption
		return self._config.production

	def _apply_direction(self, direction):
		phase_count = self._direction_config(direction).phase_count
		fields = []
		if phase_count > 0:
			fields = [Field.ACTIVE, Field.POWER] + [Field.L1_CURRENT + i for i in range(phase_count)]

		removed = [_path(direction, f) for f in Field if f not in fields and _path(direction, f) in self._paths]
		# D-Bus has no signal for a removed path. Invalidating them first, in
		# one ItemsChanged with Active first, is what PowerGuard sees.
		if removed:
			with self._service as changes:
				for path in removed:
					changes[path] = None
		for path in removed:
			self._delete(path)

		for field in fields:
			path = _path(direction, field)
			if path not in self._paths:
				self._create(direction, field, path)

	def _create(self, direction, field, path):
		def onchange(value):
			return self._on_change(direction, field, value)

		if field == Field.ACTIVE:
			item = _ActiveItem(path, 0, writeable=True, onchange=onchange)
		elif field == Field.POWER:
			item = _LimitItem(path, LIMIT_UNSET, writeable=True, onchange=onchange, text=_text_power)
		else:
			item = _LimitItem(path, LIMIT_UNSET, writeable=True, onchange=onchange, text=_text_current)

		self._service.add_item(item)
		self._paths[path] = (direction, field)

	def _delete(self, path):
		self._service.remove_item(path)
		del self._paths[path]

	def _read(self, path, default):
		if path not in self._paths:
			return default
		value = self._service[path]
		if not _is_numeric(value):
			return default
		return value

	def _on_change(self, direction, field, value):
		proposed = self.limits(direction)
		if field == Field.ACTIVE:
			proposed.active = value != 0
		elif field == Field.POWER:
			proposed.power = float(value)
		else:
			proposed.current[field - Field.L1_CURRENT] = float(value)

		return bool(self._direction_config(direction).on_change(direction, field, proposed))
