import pytest

from tests.client import StubProc
from tests.conftest import Device
from tests.zcl_consts import (
    ZCL_ATTR_BASIC_MULTI_PRESS_RESET_COUNT,
    ZCL_CLUSTER_BASIC,
)

HAL_ZIGBEE_NETWORK_NOT_JOINED = 0
HAL_ZIGBEE_NETWORK_JOINED = 1
HAL_ZIGBEE_NETWORK_JOINING = 2


def test_tries_to_join_on_startup_not_joined() -> None:
    with StubProc(device_config="A;B;LB0;", joined=False) as proc:
        device = Device(proc)

        data = device.status()
        assert data["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)


def test_led_is_blinking() -> None:
    with StubProc(device_config="A;B;LB0;", joined=False) as proc:
        device = Device(proc)

        state = device.get_gpio("B0", refresh=True)
        for _ in range(4):
            device.step_time(500)
            assert device.get_gpio("B0", refresh=True) != state
            state = not state


def test_led_stops_blinking_after_join() -> None:
    with StubProc(device_config="A;B;LB0;", joined=False) as proc:
        device = Device(proc)

        device.set_network(HAL_ZIGBEE_NETWORK_JOINED)

        state = device.get_gpio("B0", refresh=True)
        for _ in range(4):
            device.step_time(500)
            assert device.get_gpio("B0", refresh=True) == state


def test_shared_switch_indicator_turns_off_after_join() -> None:
    with StubProc(device_config="A;B;SA0u;IA1;", joined=False) as proc:
        device = Device(proc)

        assert device.get_gpio("A1", refresh=True)

        device.set_network(HAL_ZIGBEE_NETWORK_JOINED)

        assert not device.get_gpio("A1", refresh=True)


def test_auto_joining_after_kicked() -> None:
    with StubProc(device_config="A;B;LB0;") as proc:
        device = Device(proc)

        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)

        data = device.status()
        assert data["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)


def test_led_blinks_after_kicked() -> None:
    with StubProc(device_config="A;B;LB0;") as proc:
        device = Device(proc)

        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)

        state = device.get_gpio("B0", refresh=True)
        for _ in range(4):
            device.step_time(500)
            assert device.get_gpio("B0", refresh=True) != state
            state = not state


@pytest.mark.parametrize(
    "device_config,button",
    [
        ("A;B;SA0u;RB1;", "A0"),
        ("A;B;XA0A1u;CB0B1;", "A0"),
        ("A;B;XA0A1u;CB0B1;", "A1"),
    ],
    ids=["switch", "cover_switch_open", "cover_switch_close"],
)
def test_leaves_on_multipress(device_config: str, button: str) -> None:
    with StubProc(device_config=device_config) as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)

        # 9 presses should not cause the device to leave the network
        for _ in range(9):
            device.click_button(button)

        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)

        # 10th press should cause the device to leave the network
        device.click_button(button)
        assert device.status()["joined"] != str(HAL_ZIGBEE_NETWORK_JOINED)


def test_leaves_on_multipress_configurable() -> None:
    with StubProc(device_config="A;B;SA0u;RB1;") as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)

        # Set multi-press count to reset to 5 via Basic cluster
        device.write_zigbee_attr(
            1,
            ZCL_CLUSTER_BASIC,
            ZCL_ATTR_BASIC_MULTI_PRESS_RESET_COUNT,
            5,
        )

        # 4 presses should not cause the device to leave the network
        for _ in range(4):
            device.click_button("A0")

        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)

        # 5th press should cause the device to leave the network
        device.click_button("A0")
        assert device.status()["joined"] != str(HAL_ZIGBEE_NETWORK_JOINED)


def test_multipress_reset_disabled_when_zero() -> None:
    with StubProc(device_config="A;B;SA0u;RB1;") as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)

        # Disable multi-press reset by setting to 0 via Basic cluster
        device.write_zigbee_attr(
            1,
            ZCL_CLUSTER_BASIC,
            ZCL_ATTR_BASIC_MULTI_PRESS_RESET_COUNT,
            0,
        )

        # Pressing up to 15 times should never cause the device to leave
        for i in range(1, 16):
            device.click_button("A0")
            assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED), (
                f"Device unexpectedly reset after {i} presses"
            )


def test_leaves_on_onboard_button_long_press() -> None:
    with StubProc(device_config="A;B;BA0u;") as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)

        device.press_button("A0")
        device.step_time(3000)

        assert device.status()["joined"] != str(HAL_ZIGBEE_NETWORK_JOINING)


def test_announces_after_join() -> None:
    with StubProc(device_config="A;B;LB0;", joined=False) as proc:
        device = Device(proc)

        device.set_network(HAL_ZIGBEE_NETWORK_JOINED)

        device.wait_for_announce()


BATTERY_PAIRING_TIMEOUT_MS = 180_000


def _steering_events_count(device: Device) -> int:
    return sum(1 for e in device._events if e.kind == "zcl_start_network_steering")


def _assert_led_blinking(device: Device, pin: str) -> None:
    state = device.get_gpio(pin, refresh=True)
    for _ in range(4):
        device.step_time(500)
        assert device.get_gpio(pin, refresh=True) != state
        state = not state


def _assert_led_stays_off(device: Device, pin: str) -> None:
    assert not device.get_gpio(pin, refresh=True)
    for _ in range(4):
        device.step_time(500)
        assert not device.get_gpio(pin, refresh=True)


def test_battery_device_starts_pairing_and_blinking_on_boot() -> None:
    with StubProc(device_config="A;B;BTC5;LB0;SA0u;", joined=False) as proc:
        device = Device(proc)

        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        _assert_led_blinking(device, "B0")


def test_battery_device_stops_pairing_and_led_after_timeout() -> None:
    with StubProc(device_config="A;B;BTC5;LB0;SA0u;", joined=False) as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)

        # Before 3 minutes, failed steering attempt restarts steering and does
        # not reset the pairing window deadline.
        device.step_time(60_000)
        device.clear_events()
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        assert _steering_events_count(device) == 1

        # Advance to the 3-minute mark (remaining 120s).
        device.step_time(120_000)
        _assert_led_stays_off(device, "B0")

        # Once the in-flight steering attempt ends, no new steering starts and
        # LED stays off.
        device.clear_events()
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert _steering_events_count(device) == 0
        _assert_led_stays_off(device, "B0")


@pytest.mark.parametrize(
    "device_config,button_pin,led_pin",
    [
        ("A;B;BTC5;LB0;SA0u;", "A0", "B0"),
        ("A;B;BTC5;LB0;BA0u;", "A0", "B0"),
        ("A;B;BTC5;SA0u;IA1;", "A0", "A1"),
    ],
    ids=["switch_dedicated_led", "onboard_btn_dedicated_led", "switch_shared_led"],
)
def test_battery_button_reopens_pairing_window_after_timeout(
    device_config: str, button_pin: str, led_pin: str
) -> None:
    with StubProc(device_config=device_config, joined=False) as proc:
        device = Device(proc)

        # Let initial 3-minute pairing window expire and steering finish.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        _assert_led_stays_off(device, led_pin)

        # Pressing any button re-opens the 3-minute pairing window.
        device.clear_events()
        device.click_button(button_pin)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        assert _steering_events_count(device) == 1
        _assert_led_blinking(device, led_pin)

        # The re-opened window expires again after 3 minutes.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        _assert_led_stays_off(device, led_pin)


def test_battery_kicked_opens_fresh_pairing_window() -> None:
    with StubProc(device_config="A;B;BTC5;LB0;SA0u;", joined=True) as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)
        assert not device.get_gpio("B0", refresh=True)

        # Stepping past 3 minutes while joined has no effect.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS + 10_000)

        # Being kicked opens a fresh 3-minute pairing window.
        device.clear_events()
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        assert _steering_events_count(device) == 1
        _assert_led_blinking(device, "B0")

        # Still allowed before 3 minutes elapse (2000ms already stepped by blink check).
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS - 3000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)

        # Expires once the full 3 minutes elapse.
        device.step_time(1000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        _assert_led_stays_off(device, "B0")


def test_battery_join_cancels_pairing_timeout_timer() -> None:
    with StubProc(device_config="A;B;BTC5;LB0;SA0u;", joined=False) as proc:
        device = Device(proc)

        # Join after 100s (before the initial 180s timer would fire).
        device.step_time(100_000)
        device.set_network(HAL_ZIGBEE_NETWORK_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)

        # Wait 10s, then get kicked — if the old timer wasn't cancelled, it
        # would fire in 70s instead of giving a full fresh 180s window.
        device.step_time(10_000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)

        # At +100s after kick (past the original 180s mark), pairing must still be active.
        device.step_time(100_000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        _assert_led_blinking(device, "B0")

        # At +180s total after kick, pairing expires.
        device.step_time(80_000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        _assert_led_stays_off(device, "B0")


def test_battery_button_reopen_preserves_existing_switch_callback() -> None:
    with StubProc(device_config="A;B;BTC5;LB0;SA0u;RB1;", joined=False) as proc:
        device = Device(proc)

        # Expire initial pairing window.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        _assert_led_stays_off(device, "B0")

        # Pressing switch A0 must both reopen the pairing window AND still run
        # the switch's normal on_press callback (toggling relay B1).
        initial_relay = device.get_gpio("B1", refresh=True)
        device.clear_events()
        device.press_button("A0")
        assert device.get_gpio("B1", refresh=True) != initial_relay
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        assert _steering_events_count(device) == 1
        device.release_button("A0")
        assert device.get_gpio("B1", refresh=True) == initial_relay
        _assert_led_blinking(device, "B0")


@pytest.mark.parametrize(
    "device_config,trigger",
    [
        ("A;B;BTC5;LB0;BA0u;", "long_press"),
        ("A;B;BTC5;LB0;SA0u;RB1;", "multi_press"),
    ],
    ids=["onboard_long_press", "switch_multi_press"],
)
def test_battery_local_factory_reset_opens_fresh_pairing_window(
    device_config: str, trigger: str
) -> None:
    with StubProc(device_config=device_config, joined=True) as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINED)
        assert not device.get_gpio("B0", refresh=True)

        device.step_time(BATTERY_PAIRING_TIMEOUT_MS + 10_000)

        device.clear_events()
        if trigger == "long_press":
            device.press_button("A0")
            device.step_time(2500)
            device.release_button("A0")
        else:
            for _ in range(10):
                device.click_button("A0")

        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        assert _steering_events_count(device) == 1
        _assert_led_blinking(device, "B0")

        # Expires after the fresh 3-minute window.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        _assert_led_stays_off(device, "B0")


def test_battery_long_press_reset_spanning_timeout_reopens_fresh_window() -> None:
    with StubProc(device_config="A;B;BTC5;LB0;BA0u;", joined=False) as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)

        # Start holding onboard reset button 1s before the 180s timeout expires.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS - 1000)
        device.press_button("A0")

        # Hold for 2.5s so the 180s timeout fires mid-hold, then long-press
        # triggers factory reset at ~181.5s.
        device.clear_events()
        device.step_time(2500)
        device.release_button("A0")

        # Must be actively steering & blinking with a full fresh 3-minute window.
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        assert _steering_events_count(device) == 1
        _assert_led_blinking(device, "B0")

        # Still active well past the original 180s mark (at +170s from reset).
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS - 10_000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)

        # Expires after the full fresh 180s window.
        device.step_time(10_000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        _assert_led_stays_off(device, "B0")


def test_battery_multipress_reset_near_timeout_refreshes_window() -> None:
    with StubProc(device_config="A;B;BTC5;LB0;SA0u;", joined=False) as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)

        # Trigger 10x multi-press factory reset near the end of the initial window.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS - 10_000)
        device.clear_events()
        for _ in range(10):
            device.click_button("A0")

        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        assert _steering_events_count(device) == 1
        _assert_led_blinking(device, "B0")

        # Past the original 180s deadline (+30s from reset), pairing must still
        # be active because the reset refreshed the full 180s window.
        device.step_time(30_000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)

        # Expires after the remaining ~150s of the refreshed 180s window.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS - 30_000)
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        _assert_led_stays_off(device, "B0")


def test_mains_device_keeps_pairing_and_blinking_past_timeout() -> None:
    with StubProc(device_config="A;B;LB0;SA0u;", joined=False) as proc:
        device = Device(proc)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)

        # Well past 3 minutes, mains device continues blinking and auto-steering.
        device.step_time(BATTERY_PAIRING_TIMEOUT_MS + 60_000)
        _assert_led_blinking(device, "B0")

        device.clear_events()
        device.set_network(HAL_ZIGBEE_NETWORK_NOT_JOINED)
        assert device.status()["joined"] == str(HAL_ZIGBEE_NETWORK_JOINING)
        assert _steering_events_count(device) == 1
        _assert_led_blinking(device, "B0")
