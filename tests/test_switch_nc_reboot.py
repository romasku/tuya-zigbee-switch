"""momentary_nc must follow the input's pull, also after a power loss."""

import pytest

from tests.client import StubProc
from tests.conftest import DEBOUNCE_MS, Device
from tests.zcl_consts import (
    ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY,
    ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC,
)

SWITCH_EP = 1
PIN = "A0"


def set_level(d: Device, level: int) -> str:
    d.set_gpio(PIN, level)
    d.step_time(DEBOUNCE_MS + 10)
    return d.zcl_switch_get_multistate_value(SWITCH_EP)


# rest/press are the pin levels of a normally closed contact. At boot the stub
# reads a pull-up pin high and the others low, so "f" covers a contact already
# resting closed and "u"/"d" an open one.
@pytest.mark.parametrize("pull,rest,press", [("u", 0, 1), ("f", 0, 1), ("d", 1, 0)])
def test_momentary_nc_works_after_restart(pull: str, rest: int, press: int) -> None:
    config = f"X;Y;SA0{pull};RB0;"
    with StubProc(device_config=config) as proc:
        Device(proc).zcl_switch_mode_set(
            SWITCH_EP, ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC
        )

    with StubProc(device_config=config) as proc:
        d = Device(proc)

        assert set_level(d, rest) == "0"
        assert set_level(d, press) == "1"
        assert set_level(d, rest) == "0"


def test_mode_write_keeps_pull_down_polarity() -> None:
    with StubProc(device_config="X;Y;SA0d;RB0;") as proc:
        d = Device(proc)
        d.zcl_switch_mode_set(SWITCH_EP, ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY)

        assert set_level(d, 1) == "1"
        assert set_level(d, 0) == "0"
