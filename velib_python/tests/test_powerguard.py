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
from powerguard import (PowerGuard, Config, DirectionConfig, Direction, Field, Limits,
	LIMIT_UNSET)

SET_VALUE_OK = 0
SET_VALUE_INVALID = 1
SET_VALUE_REJECTED = 2


class CallbackRecorder(object):
	def __init__(self):
		self.return_value = True
		self.call_count = 0
		self.direction = None
		self.changed = None
		self.proposed = None

	def __call__(self, direction, changed, proposed):
		self.call_count += 1
		self.direction = direction
		self.changed = changed
		self.proposed = proposed
		return self.return_value


class PowerGuardTest(unittest.TestCase):
	@classmethod
	def setUpClass(cls):
		# Exporting objects requires a main loop, as in any velib_python service
		DBusGMainLoop(set_as_default=True)
		cls.bus = dbus.SessionBus()

	def setUp(self):
		self.service = VeDbusService('com.victronenergy.test', bus=self.bus, register=False)
		self.consumption = CallbackRecorder()
		self.production = CallbackRecorder()
		self.config = Config(consumption=DirectionConfig(phase_count=3, on_change=self.consumption))
		self.powerguard = PowerGuard(self.service)

	def tearDown(self):
		self.service.__del__()

	def write(self, path, value):
		return self.service._dbusobjects[path].SetValue(value)

	def text(self, path):
		return self.service._dbusobjects[path].GetText()

	def test_no_paths_before_configure(self):
		self.assertNotIn('/PowerGuard/Consumption/Active', self.service)

	def test_configure_creates_paths_with_initial_values(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L2/Current'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L3/Current'], -1.0)

		self.assertNotIn('/PowerGuard/Production/Active', self.service)
		self.assertEqual(self.consumption.call_count, 0)

	def test_configure_single_phase(self):
		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertIn('/PowerGuard/Consumption/Active', self.service)
		self.assertIn('/PowerGuard/Consumption/Ac/Power', self.service)
		self.assertIn('/PowerGuard/Consumption/Ac/L1/Current', self.service)
		self.assertNotIn('/PowerGuard/Consumption/Ac/L2/Current', self.service)
		self.assertNotIn('/PowerGuard/Consumption/Ac/L3/Current', self.service)

	def test_configure_both_directions(self):
		self.config.production = DirectionConfig(phase_count=1, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertIn('/PowerGuard/Consumption/Ac/L3/Current', self.service)
		self.assertEqual(self.service['/PowerGuard/Production/Active'], 0)
		self.assertEqual(self.service['/PowerGuard/Production/Ac/Power'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Production/Ac/L1/Current'], -1.0)
		self.assertNotIn('/PowerGuard/Production/Ac/L2/Current', self.service)

	def test_configure_rejects_invalid_phase_count(self):
		for phase_count in (4, -1, 1.0, None):
			self.config.consumption.phase_count = phase_count
			self.assertFalse(self.powerguard.configure(self.config))
			self.assertNotIn('/PowerGuard/Consumption/Active', self.service)

	def test_configure_rejects_missing_callback(self):
		self.config.consumption.on_change = None
		self.assertFalse(self.powerguard.configure(self.config))
		self.assertNotIn('/PowerGuard/Consumption/Active', self.service)

	def test_unsupported_direction_does_not_need_callback(self):
		self.config.production = DirectionConfig(phase_count=0, on_change=None)
		self.assertTrue(self.powerguard.configure(self.config))

	def test_config_changes_only_apply_on_configure(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.consumption.phase_count = 1
		self.config.consumption.on_change = self.production

		self.assertIn('/PowerGuard/Consumption/Ac/L3/Current', self.service)
		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(1000)), SET_VALUE_OK)
		self.assertEqual(self.consumption.call_count, 1)
		self.assertEqual(self.production.call_count, 0)

	def test_write_accepted(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(3000)), SET_VALUE_OK)

		self.assertEqual(self.consumption.call_count, 1)
		self.assertEqual(self.consumption.direction, Direction.CONSUMPTION)
		self.assertEqual(self.consumption.changed, Field.POWER)
		self.assertEqual(self.consumption.proposed, Limits(active=False, power=3000.0,
			current=[-1.0, -1.0, -1.0]))

		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 3000.0)
		self.assertEqual(self.text('/PowerGuard/Consumption/Ac/Power'), '3000W')

	def test_write_rejected(self):
		self.assertTrue(self.powerguard.configure(self.config))
		self.consumption.return_value = False

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/L2/Current', dbus.Double(10)),
			SET_VALUE_REJECTED)

		self.assertEqual(self.consumption.call_count, 1)
		self.assertEqual(self.consumption.changed, Field.L2_CURRENT)
		self.assertEqual(self.consumption.proposed.current[1], 10.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L2/Current'], -1.0)

	def test_write_same_value_invokes_callback(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(-1)), SET_VALUE_OK)
		self.assertEqual(self.consumption.call_count, 1)

	def test_proposed_contains_other_paths(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(3000))
		self.write('/PowerGuard/Consumption/Ac/L1/Current', dbus.Double(16))
		self.write('/PowerGuard/Consumption/Ac/L3/Current', dbus.Double(6))
		self.write('/PowerGuard/Consumption/Active', dbus.Int32(1))

		self.assertEqual(self.consumption.call_count, 4)
		self.assertEqual(self.consumption.changed, Field.ACTIVE)
		self.assertEqual(self.consumption.proposed, Limits(active=True, power=3000.0,
			current=[16.0, -1.0, 6.0]))

	def test_active_any_non_zero_value(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.write('/PowerGuard/Consumption/Active', dbus.Int32(5)), SET_VALUE_OK)
		self.assertTrue(self.consumption.proposed.active)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 5)

		self.assertEqual(self.write('/PowerGuard/Consumption/Active', dbus.Int32(0)), SET_VALUE_OK)
		self.assertFalse(self.consumption.proposed.active)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)

	def test_active_written_as_double_is_stored_as_int(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.write('/PowerGuard/Consumption/Active', dbus.Double(1)), SET_VALUE_OK)
		value = self.service['/PowerGuard/Consumption/Active']
		self.assertEqual(value, 1)
		self.assertIs(type(value), int)

	def test_limit_written_as_int_is_stored_as_float(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/Power', dbus.Int32(2000)), SET_VALUE_OK)
		self.assertEqual(self.consumption.proposed.power, 2000.0)
		value = self.service['/PowerGuard/Consumption/Ac/Power']
		self.assertEqual(value, 2000.0)
		self.assertIs(type(value), float)

	def test_other_numeric_types_accepted(self):
		self.assertTrue(self.powerguard.configure(self.config))

		for value in (dbus.UInt32(1000), dbus.Int64(1001), dbus.UInt64(1002), dbus.Int16(1003),
				dbus.UInt16(1004), dbus.Byte(100)):
			self.assertEqual(self.write('/PowerGuard/Consumption/Ac/Power', value), SET_VALUE_OK)

		self.assertEqual(self.consumption.call_count, 6)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 100.0)

	def test_non_numeric_write_rejected(self):
		self.assertTrue(self.powerguard.configure(self.config))

		for value in (dbus.String('1000'), dbus.Boolean(True), dbus.Array([], signature='i')):
			self.assertEqual(self.write('/PowerGuard/Consumption/Ac/Power', value), SET_VALUE_INVALID)

		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], -1.0)

	def test_production_uses_its_own_callback(self):
		self.config.production = DirectionConfig(phase_count=1, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.write('/PowerGuard/Production/Ac/Power', dbus.Double(500)), SET_VALUE_OK)

		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.production.call_count, 1)
		self.assertEqual(self.production.direction, Direction.PRODUCTION)
		self.assertEqual(self.production.changed, Field.POWER)
		self.assertEqual(self.service['/PowerGuard/Production/Ac/Power'], 500.0)

	def test_current_text(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.write('/PowerGuard/Consumption/Ac/L1/Current', dbus.Double(7.8))
		self.assertEqual(self.text('/PowerGuard/Consumption/Ac/L1/Current'), '7.8A')
		self.assertEqual(self.text('/PowerGuard/Consumption/Active'), '0')

	def test_reconfigure_fewer_phases_keeps_remaining_values(self):
		self.assertTrue(self.powerguard.configure(self.config))
		self.write('/PowerGuard/Consumption/Active', dbus.Int32(1))
		self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(3000))
		self.write('/PowerGuard/Consumption/Ac/L1/Current', dbus.Double(16))
		self.write('/PowerGuard/Consumption/Ac/L2/Current', dbus.Double(16))
		self.consumption.call_count = 0

		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertNotIn('/PowerGuard/Consumption/Ac/L2/Current', self.service)
		self.assertNotIn('/PowerGuard/Consumption/Ac/L3/Current', self.service)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 1)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 3000.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], 16.0)
		self.assertEqual(self.consumption.call_count, 0)

	def test_reconfigure_more_phases_adds_initial_values(self):
		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))
		self.write('/PowerGuard/Consumption/Ac/L1/Current', dbus.Double(16))

		self.config.consumption.phase_count = 3
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], 16.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L2/Current'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L3/Current'], -1.0)

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/L3/Current', dbus.Double(8)), SET_VALUE_OK)
		self.assertEqual(self.consumption.changed, Field.L3_CURRENT)
		self.assertEqual(self.consumption.proposed.current, [16.0, -1.0, 8.0])

	def test_reconfigure_removes_direction(self):
		self.config.production = DirectionConfig(phase_count=1, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.consumption.phase_count = 0
		self.assertTrue(self.powerguard.configure(self.config))

		for path in ('Active', 'Ac/Power', 'Ac/L1/Current', 'Ac/L2/Current', 'Ac/L3/Current'):
			self.assertNotIn('/PowerGuard/Consumption/' + path, self.service)
		self.assertIn('/PowerGuard/Production/Active', self.service)

		self.config.production.phase_count = 0
		self.assertTrue(self.powerguard.configure(self.config))

		for path in ('Active', 'Ac/Power', 'Ac/L1/Current'):
			self.assertNotIn('/PowerGuard/Production/' + path, self.service)

	# D-Bus has no signal for a removed path. They are invalidated first, in
	# one ItemsChanged with Active first, which is what PowerGuard sees.
	def test_removed_paths_invalidated_first(self):
		self.assertTrue(self.powerguard.configure(self.config))
		items_changed = []
		self.service.root.ItemsChanged = lambda changes: items_changed.append(dict(changes))
		paths = ['/PowerGuard/Consumption/' + p for p in
			('Active', 'Ac/Power', 'Ac/L1/Current', 'Ac/L2/Current', 'Ac/L3/Current')]

		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))
		self.powerguard.remove()

		self.assertEqual([list(c.keys()) for c in items_changed], [paths[3:], paths[:3]])
		for changes in items_changed:
			for path, change in changes.items():
				self.assertEqual(list(change['Value']), [], path)
		self.assertEqual(self.consumption.call_count, 0)

	def test_reconfigure_adds_direction(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.production = DirectionConfig(phase_count=3, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.service['/PowerGuard/Production/Active'], 0)
		self.assertEqual(self.service['/PowerGuard/Production/Ac/L3/Current'], -1.0)

	def test_reconfigure_invalid_changes_nothing(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.consumption.phase_count = 1
		self.config.production = DirectionConfig(phase_count=1, on_change=None)
		self.assertFalse(self.powerguard.configure(self.config))

		self.assertIn('/PowerGuard/Consumption/Ac/L3/Current', self.service)
		self.assertNotIn('/PowerGuard/Production/Active', self.service)

	def test_reconfigure_changes_callback(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.consumption.on_change = self.production
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(1000)), SET_VALUE_OK)
		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.production.call_count, 1)

	def test_limits(self):
		self.config.consumption.phase_count = 2
		self.assertTrue(self.powerguard.configure(self.config))
		self.write('/PowerGuard/Consumption/Active', dbus.Int32(1))
		self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(4000))
		self.write('/PowerGuard/Consumption/Ac/L2/Current', dbus.Double(10))

		self.assertEqual(self.powerguard.limits(Direction.CONSUMPTION),
			Limits(active=True, power=4000.0, current=[-1.0, 10.0, -1.0]))
		self.assertEqual(self.powerguard.limits(Direction.PRODUCTION), Limits())

	def test_set_active_does_not_invoke_callback(self):
		self.assertTrue(self.powerguard.configure(self.config))
		self.write('/PowerGuard/Consumption/Active', dbus.Int32(1))
		self.consumption.call_count = 0

		self.powerguard.set_active(Direction.CONSUMPTION, False)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)

		self.powerguard.set_active(Direction.CONSUMPTION, True)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 1)

		self.assertEqual(self.consumption.call_count, 0)

	# Values of unpublished phases are not read, so the list can be shorter
	def test_set_limits_ignores_unpublished_phases(self):
		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))

		self.powerguard.set_limits(Direction.CONSUMPTION, Limits(active=True, power=4000, current=[6]))
		expected = Limits(active=True, power=4000, current=[6, LIMIT_UNSET, LIMIT_UNSET])
		self.assertEqual(self.powerguard.limits(Direction.CONSUMPTION), expected)

		# Too short for the published phases: nothing is sent
		self.config.consumption.phase_count = 2
		self.assertTrue(self.powerguard.configure(self.config))
		with self.assertRaises(IndexError):
			self.powerguard.set_limits(Direction.CONSUMPTION, Limits(power=1000, current=[8]))
		self.assertEqual(self.powerguard.limits(Direction.CONSUMPTION), expected)
		self.assertEqual(self.consumption.call_count, 0)

	def test_set_limits_does_not_invoke_callback(self):
		self.config.consumption.phase_count = 2
		self.assertTrue(self.powerguard.configure(self.config))

		limits = Limits(active=True, power=1500, current=[6, 7, 8])
		self.powerguard.set_limits(Direction.CONSUMPTION, limits)

		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 1)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 1500.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], 6.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L2/Current'], 7.0)
		self.assertNotIn('/PowerGuard/Consumption/Ac/L3/Current', self.service)

		limits.active = False
		self.powerguard.set_limits(Direction.CONSUMPTION, limits)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)

		self.assertEqual(self.consumption.call_count, 0)

	def test_owner_updates_ignored_for_unsupported_direction(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.powerguard.set_limits(Direction.PRODUCTION, Limits(active=True, power=1500))
		self.powerguard.set_active(Direction.PRODUCTION, True)

		self.assertNotIn('/PowerGuard/Production/Active', self.service)
		self.assertNotIn('/PowerGuard/Production/Ac/Power', self.service)

	def test_remove_only_removes_powerguard_paths(self):
		self.service.add_path('/Mgmt/ProcessName', 'test')
		self.config.production = DirectionConfig(phase_count=3, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.powerguard.remove()

		self.assertEqual(list(self.service._dbusobjects.keys()), ['/Mgmt/ProcessName'])

	def test_invalidated_limit_is_unset(self):
		self.assertTrue(self.powerguard.configure(self.config))
		self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(3000))

		self.service['/PowerGuard/Consumption/Ac/Power'] = None

		self.assertEqual(self.powerguard.limits(Direction.CONSUMPTION).power, LIMIT_UNSET)

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/L1/Current', dbus.Double(16)), SET_VALUE_OK)
		self.assertEqual(self.consumption.proposed.power, LIMIT_UNSET)
		self.assertEqual(self.consumption.proposed.current[0], 16.0)

	def test_invalidated_active_is_inactive(self):
		self.assertTrue(self.powerguard.configure(self.config))
		self.write('/PowerGuard/Consumption/Active', dbus.Int32(1))

		self.service['/PowerGuard/Consumption/Active'] = None

		self.assertFalse(self.powerguard.limits(Direction.CONSUMPTION).active)

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/Power', dbus.Double(2000)), SET_VALUE_OK)
		self.assertFalse(self.consumption.proposed.active)

	# Only possible when the service writes the paths directly, bypassing the
	# helper
	def test_non_numeric_stored_value_is_unset(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.service['/PowerGuard/Consumption/Active'] = '1'
		self.service['/PowerGuard/Consumption/Ac/Power'] = '3000'
		self.assertEqual(self.text('/PowerGuard/Consumption/Ac/Power'), '3000')

		limits = self.powerguard.limits(Direction.CONSUMPTION)
		self.assertFalse(limits.active)
		self.assertEqual(limits.power, LIMIT_UNSET)

		self.assertEqual(self.write('/PowerGuard/Consumption/Ac/L1/Current', dbus.Double(16)), SET_VALUE_OK)
		self.assertFalse(self.consumption.proposed.active)
		self.assertEqual(self.consumption.proposed.power, LIMIT_UNSET)


# Services commonly unit test with velib_python's MockDbusService, the helper
# must keep working with it
class PowerGuardMockDbusServiceTest(unittest.TestCase):
	def setUp(self):
		self.service = MockDbusService('com.victronenergy.test')
		self.consumption = CallbackRecorder()
		self.powerguard = PowerGuard(self.service)
		self.assertTrue(self.powerguard.configure(
			Config(consumption=DirectionConfig(phase_count=1, on_change=self.consumption))))

	def test_paths_created(self):
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], -1.0)

	def test_write(self):
		self.service.set_value('/PowerGuard/Consumption/Ac/Power', 3000.0)

		self.assertEqual(self.consumption.changed, Field.POWER)
		self.assertEqual(self.consumption.proposed.power, 3000.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 3000.0)

	# The mock doesn't go through the item, so the callback has to check
	def test_non_numeric_write_rejected(self):
		self.service.set_value('/PowerGuard/Consumption/Ac/Power', '3000')
		self.service.set_value('/PowerGuard/Consumption/Ac/Power', True)

		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], -1.0)

	def test_remove(self):
		self.powerguard.remove()

		self.assertNotIn('/PowerGuard/Consumption/Active', self.service)


if __name__ == '__main__':
	unittest.main()
