import subprocess

import pytest

from tests.client import StubProc
from tests.conftest import Device

MILLIS_CLOCK_TEST = "./build/stub/millis_clock_test"

LONG_PRESS_MS = 800  # long_press_duration_ms of a switch input
WRAP = 2**32


@pytest.mark.parametrize(
    "scenario",
    ["timer_wraps", "sleep_rc", "sleep_crystal", "suspend", "millis_wrap"],
)
def test_telink_millis_clock(scenario: str) -> None:
    res = subprocess.run(
        [MILLIS_CLOCK_TEST, scenario], capture_output=True, text=True, timeout=30
    )
    assert res.returncode == 0, res.stdout + res.stderr


def move_clock_to(device: Device, target_ms: int) -> None:
    """Steps the frozen clock forward to target_ms (taken modulo 2^32)."""
    now = int(device.status()["uptime_ms"])
    remaining = (target_ms - now) % WRAP
    # Steps below 2^31, so that tasks due in between are recognised as due
    while remaining > 0:
        step = min(remaining, 2**31 - 1)
        device.step_time(step)
        remaining -= step
    assert int(device.status()["uptime_ms"]) == target_ms % WRAP


def multistate(device: Device) -> str:
    return device.zcl_switch_get_multistate_value(1)


def test_long_press_across_millis_wrap() -> None:
    with StubProc(device_config="A;B;SA0u;RB0;M;") as proc:
        device = Device(proc)
        move_clock_to(device, WRAP - 300)

        device.press_button("A0")  # pressed before the wrap, debounced 60 ms later
        assert multistate(device) == "1"

        device.step_time(LONG_PRESS_MS - 200)  # past the wrap, not long yet
        assert int(device.status()["uptime_ms"]) < 1000
        assert multistate(device) == "1"

        device.step_time(200)
        assert multistate(device) == "2"  # long press


def test_short_press_across_millis_wrap() -> None:
    with StubProc(device_config="A;B;SA0u;RB0;M;") as proc:
        device = Device(proc)
        move_clock_to(device, WRAP - 100)

        device.press_button("A0")
        device.step_time(100)  # past the wrap
        assert int(device.status()["uptime_ms"]) < 1000
        assert multistate(device) == "1"

        device.release_button("A0")
        assert multistate(device) == "0"
        # a short press toggles the relay in the default relay mode
        assert device.get_gpio("B0", refresh=True)
