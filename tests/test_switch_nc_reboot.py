"""A stored momentary_nc mode must keep its polarity after a power loss."""

import pytest

from tests.client import StubProc
from tests.conftest import Device
from tests.zcl_consts import ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC

SWITCH_EP = 1
PIN = "A0"


# The stub boots a pull-up pin high (NC contact open) and a pull-down pin low
# (NC contact closed, its resting position).
@pytest.mark.parametrize("pull", ["u", "d"])
def test_momentary_nc_works_after_restart(pull: str) -> None:
    config = f"X;Y;SA0{pull};RB0;"
    with StubProc(device_config=config) as proc:
        Device(proc).zcl_switch_mode_set(
            SWITCH_EP, ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC
        )

    with StubProc(device_config=config) as proc:
        d = Device(proc)

        d.press_button(PIN)  # low: released
        assert d.zcl_switch_get_multistate_value(SWITCH_EP) == "0"

        d.release_button(PIN)  # high: pressed
        assert d.zcl_switch_get_multistate_value(SWITCH_EP) == "1"
