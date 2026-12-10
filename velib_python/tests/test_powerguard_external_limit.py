#!/usr/bin/env python3

# Runs against a real VeDbusService, so a D-Bus session bus is needed, see
# scripts/test_velib_python.sh. Writes coming from D-Bus are simulated by
# calling SetValue on the exported items, with D-Bus typed values.

import os
import sys
import unittest

import dbus
from dbus.mainloop.glib import DBusGMainLoop

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path.insert(1, os.path.join(ROOT, 'velib_python'))
sys.path.insert(1, os.path.join(ROOT, 'ext', 'velib_python'))
sys.path.insert(1, os.path.join(ROOT, 'ext', 'velib_python', 'test'))

from vedbus import VeDbusService
from mock_dbus_service import MockDbusService
from powerguard_external_limit import (PowerGuardExternalLimit, Config, DirectionConfig, Direction,
	State, Values, LIMIT_UNSET, DURATION_MAX)

SET_VALUE_REJECTED = 1  # read only path

C = '/PowerGuard/ExternalLimit/Consumption'
P = '/PowerGuard/ExternalLimit/Production'
NAME = '/PowerGuard/ExternalLimit/Name'


def direction_paths(prefix, power, phase_count):
	paths = [prefix + '/Active', prefix + '/Failsafe/Duration']
	if power:
		paths += [prefix + '/Ac/Power', prefix + '/Failsafe/Ac/Power']
	for i in range(1, phase_count + 1):
		paths += [prefix + '/Ac/L%d/Current' % i, prefix + '/Failsafe/Ac/L%d/Current' % i]
	return paths


FULL_STATE = State(active=True, limit=Values(power=4000, current=[6, 7, 8]), failsafe_duration=120,
	failsafe=Values(power=2000, current=[3, 4, 5]))


class PowerGuardExternalLimitTest(unittest.TestCase):
	@classmethod
	def setUpClass(cls):
		# Exporting objects requires a main loop, as in any velib_python service
		DBusGMainLoop(set_as_default=True)
		cls.bus = dbus.SessionBus()

	def setUp(self):
		self.service = VeDbusService('com.victronenergy.test', bus=self.bus, register=False)
		self.config = Config(consumption=DirectionConfig(power=True, phase_count=3))
		self.limit = PowerGuardExternalLimit(self.service)

		# Batched updates, see set_state(). Copied, the service clears it after
		# sending.
		self.items_changed = []
		self.service.root.ItemsChanged = lambda changes: self.items_changed.append(dict(changes))

	def tearDown(self):
		self.service.__del__()

	def write(self, path, value):
		return self.service._dbusobjects[path].SetValue(value)

	def value(self, path):
		return self.service._dbusobjects[path].GetValue()

	def text(self, path):
		return self.service._dbusobjects[path].GetText()

	def published(self):
		return sorted(p for p in self.service._dbusobjects if p.startswith('/PowerGuard/'))

	def test_no_paths_before_configure(self):
		self.assertEqual(self.published(), [])

	def test_configure_creates_paths_with_initial_values(self):
		self.assertTrue(self.limit.configure(self.config))

		self.assertEqual(self.published(), sorted(direction_paths(C, True, 3)))
		self.assertEqual(self.service[C + '/Active'], 0)
		self.assertEqual(self.service[C + '/Ac/Power'], -1.0)
		self.assertEqual(self.service[C + '/Ac/L3/Current'], -1.0)
		self.assertEqual(self.service[C + '/Failsafe/Duration'], 0)
		self.assertEqual(self.service[C + '/Failsafe/Ac/Power'], -1.0)
		self.assertEqual(self.service[C + '/Failsafe/Ac/L3/Current'], -1.0)

	def test_configure_power_only(self):
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True))))

		self.assertEqual(self.published(), sorted(direction_paths(C, True, 0)))

	def test_configure_current_only(self):
		self.assertTrue(self.limit.configure(Config(production=DirectionConfig(phase_count=1))))

		self.assertEqual(self.published(), sorted(direction_paths(P, False, 1)))

	def test_configure_both_directions(self):
		self.config.production = DirectionConfig(power=True, phase_count=1)
		self.assertTrue(self.limit.configure(self.config))

		self.assertEqual(self.published(), sorted(direction_paths(C, True, 3) + direction_paths(P, True, 1)))

	def test_name_optional(self):
		self.assertTrue(self.limit.configure(self.config))
		self.assertNotIn(NAME, self.service)
		self.assertEqual(self.limit.name(), '')
		self.limit.set_name('EEBUS')
		self.assertNotIn(NAME, self.service)

		self.config.name = True
		self.assertTrue(self.limit.configure(self.config))
		self.assertEqual(self.service[NAME], '')

		self.limit.set_name('EEBUS')
		self.assertEqual(self.limit.name(), 'EEBUS')
		self.assertEqual(self.value(NAME), dbus.String('EEBUS'))

	def test_configure_rejects_invalid_config(self):
		invalid = [
			Config(consumption=DirectionConfig(phase_count=4)),
			Config(consumption=DirectionConfig(phase_count=-1)),
			Config(consumption=DirectionConfig(phase_count=1.0)),
			Config(consumption=DirectionConfig(phase_count=None)),
			Config(consumption=DirectionConfig(phase_count=True)),
			Config(production=DirectionConfig(power=1)),
			Config(name=None),
		]
		for config in invalid:
			self.assertFalse(self.limit.configure(config), config)
			self.assertEqual(self.published(), [])

	def test_config_changes_only_apply_on_configure(self):
		self.assertTrue(self.limit.configure(self.config))

		self.config.consumption.phase_count = 1
		self.config.name = True

		self.assertIn(C + '/Ac/L3/Current', self.service)
		self.assertNotIn(NAME, self.service)

	def test_write_rejected(self):
		self.config.name = True
		self.assertTrue(self.limit.configure(self.config))

		for path in self.published():
			self.assertEqual(self.write(path, dbus.Double(1000)), SET_VALUE_REJECTED, path)
			self.assertEqual(self.write(path, dbus.Int32(1)), SET_VALUE_REJECTED, path)
		self.assertEqual(self.write(NAME, dbus.String('x')), SET_VALUE_REJECTED)

		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State())
		self.assertEqual(self.limit.name(), '')

	def test_state(self):
		self.assertTrue(self.limit.configure(self.config))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State())

		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.assertEqual(self.limit.state(Direction.CONSUMPTION), FULL_STATE)
		self.assertEqual(self.service[C + '/Active'], 1)
		self.assertEqual(self.service[C + '/Ac/Power'], 4000.0)
		self.assertEqual(self.service[C + '/Ac/L2/Current'], 7.0)
		self.assertEqual(self.service[C + '/Failsafe/Duration'], 120)
		self.assertEqual(self.service[C + '/Failsafe/Ac/Power'], 2000.0)
		self.assertEqual(self.service[C + '/Failsafe/Ac/L3/Current'], 5.0)

	def test_unsupported_direction_reads_unset(self):
		self.assertTrue(self.limit.configure(self.config))

		self.assertEqual(self.limit.state(Direction.PRODUCTION), State())

	def test_set_state_ignores_missing_paths(self):
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True))))

		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.assertEqual(self.published(), sorted(direction_paths(C, True, 0)))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State(active=True,
			limit=Values(power=4000), failsafe_duration=120, failsafe=Values(power=2000)))

	# Values of unpublished phases are not read, so the lists can be shorter
	def test_set_state_ignores_unpublished_phases(self):
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True, phase_count=1))))
		active = State(active=True, limit=Values(4000, [6]), failsafe_duration=60, failsafe=Values(2000, [3]))

		self.limit.set_state(Direction.CONSUMPTION, active)
		expected = State(active=True, limit=Values(4000, [6, LIMIT_UNSET, LIMIT_UNSET]), failsafe_duration=60,
			failsafe=Values(2000, [3, LIMIT_UNSET, LIMIT_UNSET]))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), expected)

		self.limit.set_state(Direction.CONSUMPTION, State(limit=Values(current=[LIMIT_UNSET]),
			failsafe=Values(current=[LIMIT_UNSET])))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State())

		# Too short for the published phases: nothing is sent
		self.limit.set_state(Direction.CONSUMPTION, active)
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True, phase_count=2))))
		with self.assertRaises(IndexError):
			self.limit.set_state(Direction.CONSUMPTION, State(limit=Values(current=[8]), failsafe=Values(current=[3])))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), expected)

	def test_set_state_sends_one_items_changed(self):
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True, phase_count=1))))

		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.assertEqual(len(self.items_changed), 1)
		self.assertEqual(sorted(self.items_changed[0].keys()), sorted(direction_paths(C, True, 1)))

	# Failsafe first, then the limit, then Active
	def test_set_state_order_activating(self):
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True, phase_count=1))))

		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.assertEqual(list(self.items_changed[0].keys()), [
			C + '/Failsafe/Duration', C + '/Failsafe/Ac/Power', C + '/Failsafe/Ac/L1/Current',
			C + '/Ac/Power', C + '/Ac/L1/Current', C + '/Active'])

	# Active first, then the failsafe, then the limit
	def test_set_state_order_deactivating(self):
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True, phase_count=1))))
		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.limit.set_state(Direction.CONSUMPTION, State())

		self.assertEqual(list(self.items_changed[1].keys()), [
			C + '/Active', C + '/Failsafe/Duration', C + '/Failsafe/Ac/Power', C + '/Failsafe/Ac/L1/Current',
			C + '/Ac/Power', C + '/Ac/L1/Current'])
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State())

	def test_set_state_rejects_invalid_duration(self):
		self.assertTrue(self.limit.configure(self.config))

		for duration in (-1, DURATION_MAX + 1, 1.0, '1', True, None):
			with self.assertRaises(ValueError):
				self.limit.set_state(Direction.CONSUMPTION, State(active=True, failsafe_duration=duration))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State())

		self.limit.set_state(Direction.CONSUMPTION, State(failsafe_duration=DURATION_MAX))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION).failsafe_duration, DURATION_MAX)

	def test_set_active(self):
		self.assertTrue(self.limit.configure(self.config))

		self.limit.set_active(Direction.CONSUMPTION, True)
		self.assertEqual(self.service[C + '/Active'], 1)
		self.limit.set_active(Direction.CONSUMPTION, False)
		self.assertEqual(self.service[C + '/Active'], 0)

	def test_owner_updates_ignored_for_unsupported_direction(self):
		self.assertTrue(self.limit.configure(self.config))

		self.limit.set_state(Direction.PRODUCTION, FULL_STATE)
		self.limit.set_active(Direction.PRODUCTION, True)

		self.assertEqual(self.published(), sorted(direction_paths(C, True, 3)))

	def test_duration_type(self):
		self.assertTrue(self.limit.configure(self.config))
		self.limit.set_state(Direction.CONSUMPTION, State(failsafe_duration=DURATION_MAX))

		self.assertEqual(self.value(C + '/Failsafe/Duration'), dbus.Int32(DURATION_MAX))
		self.assertIsInstance(self.value(C + '/Failsafe/Duration'), dbus.Int32)
		self.assertIsInstance(self.value(C + '/Active'), dbus.Int32)
		self.assertIsInstance(self.value(C + '/Ac/Power'), dbus.Double)

	def test_text(self):
		self.assertTrue(self.limit.configure(self.config))
		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.assertEqual(self.text(C + '/Ac/Power'), '4000W')
		self.assertEqual(self.text(C + '/Ac/L1/Current'), '6.0A')
		self.assertEqual(self.text(C + '/Failsafe/Duration'), '120s')
		self.assertEqual(self.text(C + '/Failsafe/Ac/Power'), '2000W')
		self.assertEqual(self.text(C + '/Failsafe/Ac/L1/Current'), '3.0A')

	def test_reconfigure_keeps_remaining_values(self):
		self.assertTrue(self.limit.configure(self.config))
		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.config.consumption.phase_count = 1
		self.assertTrue(self.limit.configure(self.config))

		self.assertEqual(self.published(), sorted(direction_paths(C, True, 1)))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State(active=True,
			limit=Values(power=4000, current=[6, -1, -1]), failsafe_duration=120,
			failsafe=Values(power=2000, current=[3, -1, -1])))

	def test_reconfigure_adds_paths_with_initial_values(self):
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True))))
		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.assertTrue(self.limit.configure(self.config))

		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State(active=True,
			limit=Values(power=4000), failsafe_duration=120, failsafe=Values(power=2000)))

	def test_reconfigure_removes_direction(self):
		self.config.production = DirectionConfig(power=True)
		self.assertTrue(self.limit.configure(self.config))

		self.config.consumption = DirectionConfig()
		self.assertTrue(self.limit.configure(self.config))

		self.assertEqual(self.published(), sorted(direction_paths(P, True, 0)))
		self.assertNotIn(C, self.service._dbusnodes)

	# D-Bus has no signal for a removed path. They are invalidated first, in
	# one ItemsChanged with Active first, which is what PowerGuard sees.
	def test_removed_paths_invalidated_first(self):
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True, phase_count=1))))
		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)
		self.items_changed.clear()

		self.limit.remove()

		self.assertEqual(len(self.items_changed), 1)
		self.assertEqual(list(self.items_changed[0].keys()), [
			C + '/Active', C + '/Ac/Power', C + '/Ac/L1/Current',
			C + '/Failsafe/Duration', C + '/Failsafe/Ac/Power', C + '/Failsafe/Ac/L1/Current'])
		for path, change in self.items_changed[0].items():
			self.assertEqual(list(change['Value']), [], path)
		self.assertEqual(self.published(), [])

	def test_reconfigure_invalid_changes_nothing(self):
		self.assertTrue(self.limit.configure(self.config))
		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.assertFalse(self.limit.configure(Config(consumption=DirectionConfig(phase_count=4))))

		self.assertEqual(self.published(), sorted(direction_paths(C, True, 3)))
		self.assertEqual(self.limit.state(Direction.CONSUMPTION), FULL_STATE)

	def test_remove_only_removes_external_limit_paths(self):
		self.service.add_path('/DeviceInstance', 0)
		self.config.name = True
		self.config.production = DirectionConfig(power=True, phase_count=3)
		self.assertTrue(self.limit.configure(self.config))

		self.limit.remove()

		self.assertEqual(list(self.service._dbusobjects.keys()), ['/DeviceInstance'])

	# Only possible when the service writes the paths directly, bypassing the
	# helper
	def test_non_numeric_stored_value_is_unset(self):
		self.config.name = True
		self.assertTrue(self.limit.configure(self.config))

		self.service[C + '/Active'] = '1'
		self.service[C + '/Ac/Power'] = '3000'
		self.service[C + '/Failsafe/Duration'] = None
		self.service[NAME] = 5
		self.assertEqual(self.text(C + '/Ac/Power'), '3000')

		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State())
		self.assertEqual(self.limit.name(), '')

	# Only possible when the service writes the path directly, bypassing the
	# helper. state() must stay accepted by set_state().
	def test_invalid_stored_duration_is_zero(self):
		self.assertTrue(self.limit.configure(self.config))

		for duration in (-5, 1.5, DURATION_MAX + 1, True):
			self.service[C + '/Failsafe/Duration'] = duration
			state = self.limit.state(Direction.CONSUMPTION)
			self.assertEqual(state.failsafe_duration, 0, duration)
			self.limit.set_state(Direction.CONSUMPTION, state)

		self.service[C + '/Failsafe/Duration'] = DURATION_MAX
		self.assertEqual(self.limit.state(Direction.CONSUMPTION).failsafe_duration, DURATION_MAX)


# Services commonly unit test with velib_python's MockDbusService, the helper
# must keep working with it
class PowerGuardExternalLimitMockDbusServiceTest(unittest.TestCase):
	def setUp(self):
		self.service = MockDbusService('com.victronenergy.test')
		self.limit = PowerGuardExternalLimit(self.service)
		self.assertTrue(self.limit.configure(Config(consumption=DirectionConfig(power=True))))

	def test_paths_created(self):
		self.assertEqual(self.service[C + '/Active'], 0)
		self.assertEqual(self.service[C + '/Ac/Power'], -1.0)
		self.assertEqual(self.service[C + '/Failsafe/Duration'], 0)
		self.assertEqual(self.service[C + '/Failsafe/Ac/Power'], -1.0)

	def test_write_rejected(self):
		self.service.set_value(C + '/Ac/Power', 3000.0)

		self.assertEqual(self.service[C + '/Ac/Power'], -1.0)

	def test_set_state(self):
		self.limit.set_state(Direction.CONSUMPTION, FULL_STATE)

		self.assertEqual(self.limit.state(Direction.CONSUMPTION), State(active=True,
			limit=Values(power=4000), failsafe_duration=120, failsafe=Values(power=2000)))

	def test_remove(self):
		self.limit.remove()

		self.assertNotIn(C + '/Active', self.service)


if __name__ == '__main__':
	unittest.main()
