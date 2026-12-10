#!/usr/bin/env python3

# Runs against a real aiovelib Service, so a D-Bus session bus is needed, see
# scripts/test_aiovelib.sh. Writes coming from D-Bus are sent by a second bus
# connection calling SetValue on the exported items, with D-Bus typed values.

import os
import sys
import unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path.insert(1, os.path.join(ROOT, 'aiovelib'))
sys.path.insert(1, os.path.join(ROOT, 'ext', 'aiovelib'))

from aiovelib.service import Service, IntegerItem, IFACE
from aiovelib.service import Variant, Message, MessageType
from aiovelib.test.service import MockService
from powerguard import (PowerGuard, Config, DirectionConfig, Direction, Field, Limits,
	LIMIT_UNSET)

try:
	from dbus_fast.aio import MessageBus
except ImportError:
	from dbus_next.aio import MessageBus

SERVICE_NAME = 'com.victronenergy.test'

SET_VALUE_OK = 0
SET_VALUE_FAILED = 1  # non numeric or rejected by the callback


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


class PowerGuardTest(unittest.IsolatedAsyncioTestCase):
	async def asyncSetUp(self):
		self.service_bus = await MessageBus().connect()
		self.client_bus = await MessageBus().connect()
		self.service = Service(self.service_bus, SERVICE_NAME)
		await self.service.register()

		self.consumption = CallbackRecorder()
		self.production = CallbackRecorder()
		self.config = Config(consumption=DirectionConfig(phase_count=3, on_change=self.consumption))
		self.powerguard = PowerGuard(self.service)

	async def asyncTearDown(self):
		await self.service.close()
		self.client_bus.disconnect()
		self.service_bus.disconnect()

	async def call(self, path, member, signature='', body=()):
		return await self.client_bus.call(Message(destination=SERVICE_NAME, path=path,
			interface=IFACE, member=member, signature=signature, body=list(body)))

	async def write(self, path, signature, value):
		reply = await self.call(path, 'SetValue', 'v', [Variant(signature, value)])
		self.assertEqual(reply.message_type, MessageType.METHOD_RETURN, reply.body)
		return reply.body[0]

	async def text(self, path):
		reply = await self.call(path, 'GetText')
		self.assertEqual(reply.message_type, MessageType.METHOD_RETURN, reply.body)
		return reply.body[0]

	async def exported(self, path):
		reply = await self.call(path, 'GetValue')
		return reply.message_type == MessageType.METHOD_RETURN

	def has_path(self, path):
		return self.service.get_item(path) is not None

	async def test_no_paths_before_configure(self):
		self.assertFalse(self.has_path('/PowerGuard/Consumption/Active'))

	async def test_configure_creates_paths_with_initial_values(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L2/Current'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L3/Current'], -1.0)
		self.assertTrue(await self.exported('/PowerGuard/Consumption/Ac/L3/Current'))

		self.assertFalse(self.has_path('/PowerGuard/Production/Active'))
		self.assertEqual(self.consumption.call_count, 0)

	async def test_configure_single_phase(self):
		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertTrue(self.has_path('/PowerGuard/Consumption/Active'))
		self.assertTrue(self.has_path('/PowerGuard/Consumption/Ac/Power'))
		self.assertTrue(self.has_path('/PowerGuard/Consumption/Ac/L1/Current'))
		self.assertFalse(self.has_path('/PowerGuard/Consumption/Ac/L2/Current'))
		self.assertFalse(self.has_path('/PowerGuard/Consumption/Ac/L3/Current'))

	async def test_configure_both_directions(self):
		self.config.production = DirectionConfig(phase_count=1, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertTrue(self.has_path('/PowerGuard/Consumption/Ac/L3/Current'))
		self.assertEqual(self.service['/PowerGuard/Production/Active'], 0)
		self.assertEqual(self.service['/PowerGuard/Production/Ac/Power'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Production/Ac/L1/Current'], -1.0)
		self.assertFalse(self.has_path('/PowerGuard/Production/Ac/L2/Current'))

	async def test_configure_rejects_invalid_phase_count(self):
		for phase_count in (4, -1, 1.0, None):
			self.config.consumption.phase_count = phase_count
			self.assertFalse(self.powerguard.configure(self.config))
			self.assertFalse(self.has_path('/PowerGuard/Consumption/Active'))

	async def test_configure_rejects_missing_callback(self):
		self.config.consumption.on_change = None
		self.assertFalse(self.powerguard.configure(self.config))
		self.assertFalse(self.has_path('/PowerGuard/Consumption/Active'))

	# The write is answered before a coroutine could decide
	async def test_configure_rejects_async_callback(self):
		async def on_change(direction, changed, proposed):
			return True

		self.config.consumption.on_change = on_change
		self.assertFalse(self.powerguard.configure(self.config))
		self.assertFalse(self.has_path('/PowerGuard/Consumption/Active'))

	async def test_unsupported_direction_does_not_need_callback(self):
		self.config.production = DirectionConfig(phase_count=0, on_change=None)
		self.assertTrue(self.powerguard.configure(self.config))

	async def test_config_changes_only_apply_on_configure(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.consumption.phase_count = 1
		self.config.consumption.on_change = self.production

		self.assertTrue(self.has_path('/PowerGuard/Consumption/Ac/L3/Current'))
		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/Power', 'd', 1000.0), SET_VALUE_OK)
		self.assertEqual(self.consumption.call_count, 1)
		self.assertEqual(self.production.call_count, 0)

	async def test_write_accepted(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/Power', 'd', 3000.0), SET_VALUE_OK)

		self.assertEqual(self.consumption.call_count, 1)
		self.assertEqual(self.consumption.direction, Direction.CONSUMPTION)
		self.assertEqual(self.consumption.changed, Field.POWER)
		self.assertEqual(self.consumption.proposed, Limits(active=False, power=3000.0,
			current=[-1.0, -1.0, -1.0]))

		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 3000.0)
		self.assertEqual(await self.text('/PowerGuard/Consumption/Ac/Power'), '3000W')

	async def test_write_rejected(self):
		self.assertTrue(self.powerguard.configure(self.config))
		self.consumption.return_value = False

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/L2/Current', 'd', 10.0),
			SET_VALUE_FAILED)

		self.assertEqual(self.consumption.call_count, 1)
		self.assertEqual(self.consumption.changed, Field.L2_CURRENT)
		self.assertEqual(self.consumption.proposed.current[1], 10.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L2/Current'], -1.0)

	async def test_write_same_value_invokes_callback(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/Power', 'd', -1.0), SET_VALUE_OK)
		self.assertEqual(self.consumption.call_count, 1)

	async def test_proposed_contains_other_paths(self):
		self.assertTrue(self.powerguard.configure(self.config))

		await self.write('/PowerGuard/Consumption/Ac/Power', 'd', 3000.0)
		await self.write('/PowerGuard/Consumption/Ac/L1/Current', 'd', 16.0)
		await self.write('/PowerGuard/Consumption/Ac/L3/Current', 'd', 6.0)
		await self.write('/PowerGuard/Consumption/Active', 'i', 1)

		self.assertEqual(self.consumption.call_count, 4)
		self.assertEqual(self.consumption.changed, Field.ACTIVE)
		self.assertEqual(self.consumption.proposed, Limits(active=True, power=3000.0,
			current=[16.0, -1.0, 6.0]))

	async def test_active_any_non_zero_value(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(await self.write('/PowerGuard/Consumption/Active', 'i', 5), SET_VALUE_OK)
		self.assertTrue(self.consumption.proposed.active)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 5)

		self.assertEqual(await self.write('/PowerGuard/Consumption/Active', 'i', 0), SET_VALUE_OK)
		self.assertFalse(self.consumption.proposed.active)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)

	async def test_active_written_as_double_is_stored_as_int(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(await self.write('/PowerGuard/Consumption/Active', 'd', 1.0), SET_VALUE_OK)
		value = self.service['/PowerGuard/Consumption/Active']
		self.assertEqual(value, 1)
		self.assertIs(type(value), int)

	async def test_limit_written_as_int_is_stored_as_float(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/Power', 'i', 2000), SET_VALUE_OK)
		self.assertEqual(self.consumption.proposed.power, 2000.0)
		value = self.service['/PowerGuard/Consumption/Ac/Power']
		self.assertEqual(value, 2000.0)
		self.assertIs(type(value), float)

	async def test_other_numeric_types_accepted(self):
		self.assertTrue(self.powerguard.configure(self.config))

		for signature, value in (('u', 1000), ('x', 1001), ('t', 1002), ('n', 1003), ('q', 1004),
				('y', 100)):
			self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/Power', signature, value),
				SET_VALUE_OK)

		self.assertEqual(self.consumption.call_count, 6)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 100.0)

	async def test_non_numeric_write_rejected(self):
		self.assertTrue(self.powerguard.configure(self.config))

		for signature, value in (('s', '1000'), ('b', True), ('ai', [])):
			self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/Power', signature, value),
				SET_VALUE_FAILED)

		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], -1.0)

	# Active is published as INT32, larger values don't fit
	async def test_active_out_of_range_rejected(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(await self.write('/PowerGuard/Consumption/Active', 'x', 2**31), SET_VALUE_FAILED)

		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)

	async def test_production_uses_its_own_callback(self):
		self.config.production = DirectionConfig(phase_count=1, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(await self.write('/PowerGuard/Production/Ac/Power', 'd', 500.0), SET_VALUE_OK)

		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.production.call_count, 1)
		self.assertEqual(self.production.direction, Direction.PRODUCTION)
		self.assertEqual(self.production.changed, Field.POWER)
		self.assertEqual(self.service['/PowerGuard/Production/Ac/Power'], 500.0)

	async def test_current_text(self):
		self.assertTrue(self.powerguard.configure(self.config))

		await self.write('/PowerGuard/Consumption/Ac/L1/Current', 'd', 7.8)
		self.assertEqual(await self.text('/PowerGuard/Consumption/Ac/L1/Current'), '7.8A')
		self.assertEqual(await self.text('/PowerGuard/Consumption/Active'), '0')

	async def test_reconfigure_fewer_phases_keeps_remaining_values(self):
		self.assertTrue(self.powerguard.configure(self.config))
		await self.write('/PowerGuard/Consumption/Active', 'i', 1)
		await self.write('/PowerGuard/Consumption/Ac/Power', 'd', 3000.0)
		await self.write('/PowerGuard/Consumption/Ac/L1/Current', 'd', 16.0)
		await self.write('/PowerGuard/Consumption/Ac/L2/Current', 'd', 16.0)
		self.consumption.call_count = 0

		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertFalse(self.has_path('/PowerGuard/Consumption/Ac/L2/Current'))
		self.assertFalse(self.has_path('/PowerGuard/Consumption/Ac/L3/Current'))
		self.assertFalse(await self.exported('/PowerGuard/Consumption/Ac/L2/Current'))
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 1)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 3000.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], 16.0)
		self.assertEqual(self.consumption.call_count, 0)

	async def test_reconfigure_more_phases_adds_initial_values(self):
		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))
		await self.write('/PowerGuard/Consumption/Ac/L1/Current', 'd', 16.0)

		self.config.consumption.phase_count = 3
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], 16.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L2/Current'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L3/Current'], -1.0)

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/L3/Current', 'd', 8.0), SET_VALUE_OK)
		self.assertEqual(self.consumption.changed, Field.L3_CURRENT)
		self.assertEqual(self.consumption.proposed.current, [16.0, -1.0, 8.0])

	async def test_reconfigure_removes_direction(self):
		self.config.production = DirectionConfig(phase_count=1, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.consumption.phase_count = 0
		self.assertTrue(self.powerguard.configure(self.config))

		for path in ('Active', 'Ac/Power', 'Ac/L1/Current', 'Ac/L2/Current', 'Ac/L3/Current'):
			self.assertFalse(self.has_path('/PowerGuard/Consumption/' + path))
			self.assertFalse(await self.exported('/PowerGuard/Consumption/' + path))
		self.assertTrue(self.has_path('/PowerGuard/Production/Active'))

		self.config.production.phase_count = 0
		self.assertTrue(self.powerguard.configure(self.config))

		for path in ('Active', 'Ac/Power', 'Ac/L1/Current'):
			self.assertFalse(self.has_path('/PowerGuard/Production/' + path))

	# D-Bus has no signal for a removed path. They are invalidated first, in
	# one ItemsChanged with Active first, which is what PowerGuard sees.
	async def test_removed_paths_invalidated_first(self):
		self.assertTrue(self.powerguard.configure(self.config))
		items_changed = []
		send_items_changed = self.service.send_items_changed

		def record(changes):
			items_changed.append(dict(changes))
			send_items_changed(changes)
		self.service.send_items_changed = record
		paths = ['/PowerGuard/Consumption/' + p for p in
			('Active', 'Ac/Power', 'Ac/L1/Current', 'Ac/L2/Current', 'Ac/L3/Current')]

		self.config.consumption.phase_count = 1
		self.assertTrue(self.powerguard.configure(self.config))
		self.powerguard.remove()

		self.assertEqual([list(c.keys()) for c in items_changed], [paths[3:], paths[:3]])
		for changes in items_changed:
			for path, change in changes.items():
				self.assertEqual(change['Value'].value, [], path)
		self.assertEqual(self.consumption.call_count, 0)

	async def test_reconfigure_adds_direction(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.production = DirectionConfig(phase_count=3, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(self.service['/PowerGuard/Production/Active'], 0)
		self.assertEqual(self.service['/PowerGuard/Production/Ac/L3/Current'], -1.0)

	async def test_reconfigure_invalid_changes_nothing(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.consumption.phase_count = 1
		self.config.production = DirectionConfig(phase_count=1, on_change=None)
		self.assertFalse(self.powerguard.configure(self.config))

		self.assertTrue(self.has_path('/PowerGuard/Consumption/Ac/L3/Current'))
		self.assertFalse(self.has_path('/PowerGuard/Production/Active'))

	async def test_reconfigure_changes_callback(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.config.consumption.on_change = self.production
		self.assertTrue(self.powerguard.configure(self.config))

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/Power', 'd', 1000.0), SET_VALUE_OK)
		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.production.call_count, 1)

	async def test_limits(self):
		self.config.consumption.phase_count = 2
		self.assertTrue(self.powerguard.configure(self.config))
		await self.write('/PowerGuard/Consumption/Active', 'i', 1)
		await self.write('/PowerGuard/Consumption/Ac/Power', 'd', 4000.0)
		await self.write('/PowerGuard/Consumption/Ac/L2/Current', 'd', 10.0)

		self.assertEqual(self.powerguard.limits(Direction.CONSUMPTION),
			Limits(active=True, power=4000.0, current=[-1.0, 10.0, -1.0]))
		self.assertEqual(self.powerguard.limits(Direction.PRODUCTION), Limits())

	async def test_set_active_does_not_invoke_callback(self):
		self.assertTrue(self.powerguard.configure(self.config))
		await self.write('/PowerGuard/Consumption/Active', 'i', 1)
		self.consumption.call_count = 0

		self.powerguard.set_active(Direction.CONSUMPTION, False)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)

		self.powerguard.set_active(Direction.CONSUMPTION, True)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 1)

		self.assertEqual(self.consumption.call_count, 0)

	# Values of unpublished phases are not read, so the list can be shorter
	async def test_set_limits_ignores_unpublished_phases(self):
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

	async def test_set_limits_does_not_invoke_callback(self):
		self.config.consumption.phase_count = 2
		self.assertTrue(self.powerguard.configure(self.config))

		limits = Limits(active=True, power=1500, current=[6, 7, 8])
		self.powerguard.set_limits(Direction.CONSUMPTION, limits)

		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 1)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 1500.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], 6.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L2/Current'], 7.0)
		self.assertFalse(self.has_path('/PowerGuard/Consumption/Ac/L3/Current'))

		limits.active = False
		self.powerguard.set_limits(Direction.CONSUMPTION, limits)
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)

		self.assertEqual(self.consumption.call_count, 0)

	async def test_owner_updates_ignored_for_unsupported_direction(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.powerguard.set_limits(Direction.PRODUCTION, Limits(active=True, power=1500))
		self.powerguard.set_active(Direction.PRODUCTION, True)

		self.assertFalse(self.has_path('/PowerGuard/Production/Active'))
		self.assertFalse(self.has_path('/PowerGuard/Production/Ac/Power'))

	async def test_remove_only_removes_powerguard_paths(self):
		self.service.add_item(IntegerItem('/DeviceInstance', 0))
		self.config.production = DirectionConfig(phase_count=3, on_change=self.production)
		self.assertTrue(self.powerguard.configure(self.config))

		self.powerguard.remove()

		self.assertEqual(list(self.service.objects.keys()), ['/DeviceInstance'])
		self.assertFalse(await self.exported('/PowerGuard/Production/Active'))

	async def test_invalidated_limit_is_unset(self):
		self.assertTrue(self.powerguard.configure(self.config))
		await self.write('/PowerGuard/Consumption/Ac/Power', 'd', 3000.0)

		self.service.get_item('/PowerGuard/Consumption/Ac/Power').set_local_value(None)

		self.assertEqual(self.powerguard.limits(Direction.CONSUMPTION).power, LIMIT_UNSET)

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/L1/Current', 'd', 16.0), SET_VALUE_OK)
		self.assertEqual(self.consumption.proposed.power, LIMIT_UNSET)
		self.assertEqual(self.consumption.proposed.current[0], 16.0)

	async def test_invalidated_active_is_inactive(self):
		self.assertTrue(self.powerguard.configure(self.config))
		await self.write('/PowerGuard/Consumption/Active', 'i', 1)

		self.service.get_item('/PowerGuard/Consumption/Active').set_local_value(None)

		self.assertFalse(self.powerguard.limits(Direction.CONSUMPTION).active)

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/Power', 'd', 2000.0), SET_VALUE_OK)
		self.assertFalse(self.consumption.proposed.active)

	# The items refuse non numeric values, so only possible when the service
	# assigns item.value directly, bypassing the helper
	async def test_non_numeric_stored_value_is_unset(self):
		self.assertTrue(self.powerguard.configure(self.config))

		self.service.get_item('/PowerGuard/Consumption/Active').value = '1'
		self.service.get_item('/PowerGuard/Consumption/Ac/Power').value = '3000'
		self.assertEqual(str(self.service.get_item('/PowerGuard/Consumption/Ac/Power')), '3000')

		limits = self.powerguard.limits(Direction.CONSUMPTION)
		self.assertFalse(limits.active)
		self.assertEqual(limits.power, LIMIT_UNSET)

		self.assertEqual(await self.write('/PowerGuard/Consumption/Ac/L1/Current', 'd', 16.0), SET_VALUE_OK)
		self.assertFalse(self.consumption.proposed.active)
		self.assertEqual(self.consumption.proposed.power, LIMIT_UNSET)


# Services commonly unit test with aiovelib's MockService, the helper must
# keep working with it
class PowerGuardMockServiceTest(unittest.IsolatedAsyncioTestCase):
	async def asyncSetUp(self):
		self.service = MockService(SERVICE_NAME)
		self.changes = []
		self.service.send_items_changed = self.changes.append
		self.consumption = CallbackRecorder()
		self.powerguard = PowerGuard(self.service)
		self.assertTrue(self.powerguard.configure(
			Config(consumption=DirectionConfig(phase_count=1, on_change=self.consumption))))

	async def asyncTearDown(self):
		await self.service.close()

	def item(self, path):
		return self.service.get_item(path)

	async def test_paths_created(self):
		self.assertEqual(self.service['/PowerGuard/Consumption/Active'], 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], -1.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/L1/Current'], -1.0)

	async def test_write(self):
		self.assertEqual(self.item('/PowerGuard/Consumption/Ac/Power').set_value(3000.0), SET_VALUE_OK)

		self.assertEqual(self.consumption.changed, Field.POWER)
		self.assertEqual(self.consumption.proposed.power, 3000.0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], 3000.0)
		self.assertEqual(list(self.changes[-1].keys()), ['/PowerGuard/Consumption/Ac/Power'])

	async def test_non_numeric_write_rejected(self):
		item = self.item('/PowerGuard/Consumption/Ac/Power')
		self.assertEqual(item.set_value('3000'), SET_VALUE_FAILED)
		self.assertEqual(item.set_value(True), SET_VALUE_FAILED)

		self.assertEqual(self.consumption.call_count, 0)
		self.assertEqual(self.service['/PowerGuard/Consumption/Ac/Power'], -1.0)
		self.assertEqual(self.changes, [])

	# One ItemsChanged for all paths of the direction
	async def test_set_limits_sends_one_items_changed(self):
		self.powerguard.set_limits(Direction.CONSUMPTION, Limits(active=True, power=1500, current=[6, 7, 8]))

		self.assertEqual(len(self.changes), 1)
		self.assertEqual(sorted(self.changes[0].keys()), [
			'/PowerGuard/Consumption/Ac/L1/Current',
			'/PowerGuard/Consumption/Ac/Power',
			'/PowerGuard/Consumption/Active'])

	async def test_remove(self):
		self.powerguard.remove()

		self.assertIsNone(self.item('/PowerGuard/Consumption/Active'))


if __name__ == '__main__':
	unittest.main()
