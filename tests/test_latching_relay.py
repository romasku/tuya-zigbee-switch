from dataclasses import dataclass
from typing import Iterator

import pytest

from tests.client import StubProc
from tests.conftest import Device, wait_for
from tests.zcl_consts import (
    ZCL_ATTR_START_UP_ONOFF,
    ZCL_CLUSTER_ON_OFF,
    ZCL_START_UP_ONOFF_SET_ONOFF_TO_PREVIOUS,
    ZCL_START_UP_ONOFF_SET_ONOFF_TOGGLE,
)


@dataclass
class LatchingRelayTestConfig:
    on_pin: str
    off_pin: str
    ep: int


@pytest.fixture()
def pins_config() -> list[LatchingRelayTestConfig]:
    return [
        LatchingRelayTestConfig(on_pin="B0", off_pin="C0", ep=1),
        LatchingRelayTestConfig(on_pin="B1", off_pin="C1", ep=2),
        LatchingRelayTestConfig(on_pin="B2", off_pin="C2", ep=3),
        LatchingRelayTestConfig(on_pin="B3", off_pin="A3", ep=4),
    ]


@pytest.fixture()
def latching_device(pins_config: list[LatchingRelayTestConfig]) -> Iterator[Device]:
    cfg = "X;Y;" + ";".join(f"R{cfg.on_pin}{cfg.off_pin}" for cfg in pins_config) + ";"
    p = StubProc(device_config=cfg).start()
    try:
        yield Device(p)
    finally:
        p.stop()


@pytest.fixture()
def latching_simultenious_device(
    pins_config: list[LatchingRelayTestConfig],
) -> Iterator[Device]:
    cfg = (
        "X;Y;PD0;"
        + ";".join(f"R{cfg.on_pin}{cfg.off_pin}" for cfg in pins_config)
        + ";"
    )
    p = StubProc(device_config=cfg).start()
    try:
        yield Device(p)
    finally:
        p.stop()


LATCHING_DELAY_DEVICE_RELAY_PULSE = 20
LATCHING_DELAY_DEVICE_PULSE_DELAY = 500


@pytest.fixture()
def latching_delay_device(
    pins_config: list[LatchingRelayTestConfig],
) -> Iterator[Device]:
    cfg = (
        f"X;Y;LP{LATCHING_DELAY_DEVICE_RELAY_PULSE};PD{LATCHING_DELAY_DEVICE_PULSE_DELAY};"
        + ";".join(f"R{cfg.on_pin}{cfg.off_pin}" for cfg in pins_config)
        + ";"
    )
    print(cfg)
    p = StubProc(device_config=cfg).start()
    try:
        yield Device(p)
    finally:
        p.stop()


def count_pins_high(device: Device, pins_config: list[LatchingRelayTestConfig]) -> int:
    return sum(1 for cfg in pins_config if device.get_gpio(cfg.on_pin) is True) + sum(
        1 for cfg in pins_config if device.get_gpio(cfg.off_pin) is True
    )


def test_on_pulse(
    latching_device: Device, pins_config: list[LatchingRelayTestConfig]
) -> None:
    cfg = pins_config[0]
    latching_device.call_zigbee_cmd(cfg.ep, ZCL_CLUSTER_ON_OFF, 0x01)
    wait_for(lambda: latching_device.get_gpio(cfg.on_pin) is True)
    assert latching_device.get_gpio(cfg.off_pin) is False
    duration = 0
    while latching_device.get_gpio(cfg.on_pin) is True:
        duration += 1
        latching_device.step_time(1)
    assert 50 <= duration <= 200


def test_off_pulse(
    latching_device: Device, pins_config: list[LatchingRelayTestConfig]
) -> None:
    cfg = pins_config[0]
    latching_device.call_zigbee_cmd(cfg.ep, ZCL_CLUSTER_ON_OFF, 0x00)
    wait_for(lambda: latching_device.get_gpio(cfg.off_pin) is True)
    assert latching_device.get_gpio(cfg.on_pin) is False
    duration = 0
    while latching_device.get_gpio(cfg.off_pin) is True:
        duration += 1
        latching_device.step_time(1)
    assert 50 <= duration <= 200


def test_mutual_exclusion_between_pins(
    latching_device: Device, pins_config: list[LatchingRelayTestConfig]
) -> None:
    for cfg in pins_config:
        latching_device.call_zigbee_cmd(cfg.ep, ZCL_CLUSTER_ON_OFF, 0x01)
        wait_for(lambda: latching_device.get_gpio(cfg.on_pin) is True)
        assert latching_device.get_gpio(cfg.off_pin) is False
        latching_device.step_time(200)  # Allow pulse to finish

        latching_device.call_zigbee_cmd(cfg.ep, ZCL_CLUSTER_ON_OFF, 0x00)
        wait_for(lambda: latching_device.get_gpio(cfg.on_pin) is False)
        assert latching_device.get_gpio(cfg.off_pin) is True
        latching_device.step_time(200)  # Allow pulse to finish


@dataclass
class PulseInfo:
    pin: str
    pulse_start_time: int
    pulse_end_time: int | None

    @property
    def duration(self) -> int | None:
        if self.pulse_end_time is None:
            return None
        return self.pulse_end_time - self.pulse_start_time


class PulseTracker:
    def __init__(self, gpios: list[str]) -> None:
        self.pulses: list[PulseInfo] = []
        self.current_time = 0
        self.gpios = gpios

    def reset(self) -> None:
        self.pulses = []

    def ended_pulses(self) -> list[PulseInfo]:
        return [p for p in self.pulses if p.pulse_end_time is not None]

    def active_pulses(self) -> list[PulseInfo]:
        return [p for p in self.pulses if p.pulse_end_time is None]

    def refresh(self, time_passed: int, device: Device) -> None:
        self.current_time += time_passed
        for pin in self.gpios:
            pin_state = device.get_gpio(pin)
            pulse = next(
                (p for p in self.pulses if p.pin == pin and p.pulse_end_time is None),
                None,
            )
            if pin_state is True and pulse is None:
                # New pulse started
                self.pulses.append(
                    PulseInfo(
                        pin=pin, pulse_start_time=self.current_time, pulse_end_time=None
                    )
                )
            elif pin_state is False and pulse is not None:
                # Pulse ended
                pulse.pulse_end_time = self.current_time


def test_mutual_exclusion_between_relays(
    latching_device: Device, pins_config: list[LatchingRelayTestConfig]
) -> None:
    def toggle_all_relays(cmd: int) -> None:
        for cfg in pins_config:
            latching_device.call_zigbee_cmd(cfg.ep, ZCL_CLUSTER_ON_OFF, cmd)

    tracker = PulseTracker(
        gpios=[cfg.on_pin for cfg in pins_config] + [cfg.off_pin for cfg in pins_config]
    )

    for iteration in range(10):
        tracker.reset()
        toggle_all_relays(0x01 if iteration % 2 == 0 else 0x00)
        tracker.refresh(0, latching_device)

        while len(tracker.ended_pulses()) < len(pins_config):
            latching_device.step_time(10)
            tracker.refresh(10, latching_device)
            assert len(tracker.active_pulses()) <= 1

        for pulse in tracker.ended_pulses():
            assert pulse.duration is not None
            assert 80 <= pulse.duration <= 120


def test_mutual_no_exclusion_between_relays_all_on(
    latching_simultenious_device: Device, pins_config: list[LatchingRelayTestConfig]
) -> None:
    for cfg in pins_config:
        latching_simultenious_device.call_zigbee_cmd(cfg.ep, ZCL_CLUSTER_ON_OFF, 0x01)
    relays_activated = [False] * len(pins_config)
    time_passed = 0
    while not all(relays_activated):
        for i, cfg in enumerate(pins_config):
            if not relays_activated[i]:
                if latching_simultenious_device.get_gpio(cfg.on_pin) is True:
                    relays_activated[i] = True
        latching_simultenious_device.step_time(10)
        time_passed += 10
    assert time_passed <= 120  # No longer than a single pulse


# A0 is encoded as 0, so this tests that it works correctly
def test_off_pin_is_a0() -> None:
    cfg = "X;Y;RC2A0;"
    p = StubProc(device_config=cfg).start()
    try:
        device = Device(p)

        device.call_zigbee_cmd(1, ZCL_CLUSTER_ON_OFF, 0x01)

        time_passed = 0

        while device.get_gpio("C2") is True:
            device.step_time(10)
            time_passed += 10
            assert time_passed < 1000, "Timed out waiting for ON pulse to end"

        time_passed = 0

        device.call_zigbee_cmd(1, ZCL_CLUSTER_ON_OFF, 0x00)

        while device.get_gpio("A0") is True:
            device.step_time(10)
            time_passed += 10
            assert time_passed < 1000, "Timed out waiting for ON pulse to end"

    finally:
        p.stop()


def test_latch_pulse_and_pulse_delay(
    latching_delay_device: Device, pins_config: list[LatchingRelayTestConfig]
) -> None:
    def toggle_all_relays(cmd: int) -> None:
        for cfg in pins_config:
            latching_delay_device.call_zigbee_cmd(cfg.ep, ZCL_CLUSTER_ON_OFF, cmd)

    tracker = PulseTracker(
        gpios=[cfg.on_pin for cfg in pins_config] + [cfg.off_pin for cfg in pins_config]
    )

    for iteration in range(10):
        tracker.reset()
        toggle_all_relays(0x01 if iteration % 2 == 0 else 0x00)
        tracker.refresh(0, latching_delay_device)

        while len(tracker.ended_pulses()) < len(pins_config):
            latching_delay_device.step_time(10)
            tracker.refresh(10, latching_delay_device)
            assert len(tracker.active_pulses()) <= 1

        for i, pulse in enumerate(tracker.ended_pulses()):
            assert pulse.duration is not None
            assert LATCHING_DELAY_DEVICE_RELAY_PULSE - 20 <= pulse.duration <= LATCHING_DELAY_DEVICE_RELAY_PULSE + 20
            if i == 0:
                ended_pulses_0_start_time = pulse.pulse_start_time
            else:
                exp_time = ended_pulses_0_start_time + i * LATCHING_DELAY_DEVICE_PULSE_DELAY
                assert exp_time - 20 <= pulse.pulse_start_time <= exp_time + 20


def _advance_time(device: Device, total_ms: int, step_ms: int = 50) -> None:
    remaining = total_ms
    while remaining > 0:
        chunk = min(step_ms, remaining)
        device.step_time(chunk)
        remaining -= chunk


def test_latching_nvm_deferred_during_pulse_and_cooldown() -> None:
    cfg = "X;Y;LP20;PD500;RB0C0;"
    endpoint = 1

    # Session 1: configure PREVIOUS mode, turn ON, reboot mid-pulse (t=10 ms)
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        device.write_zigbee_attr(
            endpoint,
            ZCL_CLUSTER_ON_OFF,
            ZCL_ATTR_START_UP_ONOFF,
            ZCL_START_UP_ONOFF_SET_ONOFF_TO_PREVIOUS,
        )
        device.zcl_relay_on(endpoint)
        device.step_time(10)
        assert device.get_gpio("B0", refresh=True) is True

    # Session 2: must still boot OFF; turn ON, reboot during PD500 cooldown (t=100 ms)
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "0"
        _advance_time(device, 600)
        device.zcl_relay_on(endpoint)
        _advance_time(device, 100)
        assert device.get_gpio("B0", refresh=True) is False

    # Session 3: must still boot OFF; turn ON and wait past PD500 cooldown
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "0"
        _advance_time(device, 600)
        device.zcl_relay_on(endpoint)
        _advance_time(device, 550)

    # Session 4: ON state is now persisted and restored across reboot
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "1"


def test_latching_multigang_nvm_deferred_and_coalesced() -> None:
    cfg = "X;Y;LP20;PD500;RB0C0;RB1C1;RB2C2;"

    # Session 1: set PREVIOUS on all 3 relays, queue 4 pulses (ep1 ON, ep2 ON, ep3 ON, ep2 OFF),
    # then reboot before final cooldown finishes
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        for ep in (1, 2, 3):
            device.write_zigbee_attr(
                ep,
                ZCL_CLUSTER_ON_OFF,
                ZCL_ATTR_START_UP_ONOFF,
                ZCL_START_UP_ONOFF_SET_ONOFF_TO_PREVIOUS,
            )
        device.zcl_relay_on(1)
        device.zcl_relay_on(2)
        device.zcl_relay_on(3)
        device.zcl_relay_off(2)
        _advance_time(device, 1200)

    # Session 2: none of the deferred states should have been persisted yet
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        for ep in (1, 2, 3):
            assert device.zcl_relay_get(ep) == "0"
        _advance_time(device, 1600)

        device.zcl_relay_on(1)
        device.zcl_relay_on(2)
        device.zcl_relay_on(3)
        device.zcl_relay_off(2)
        _advance_time(device, 2100)

    # Session 3: final states persisted; ep2 ON->OFF coalesced cleanly to OFF
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(1) == "1"
        assert device.zcl_relay_get(2) == "0"
        assert device.zcl_relay_get(3) == "1"


def test_latching_pd0_simultaneous_nvm_waits_for_all_pulses() -> None:
    cfg = "X;Y;LP100;PD0;RB0C0;RB1C1;"

    # Session 1: stagger two simultaneous pulses; reboot when ep1 ends but ep2 is still pulsing
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        for ep in (1, 2):
            device.write_zigbee_attr(
                ep,
                ZCL_CLUSTER_ON_OFF,
                ZCL_ATTR_START_UP_ONOFF,
                ZCL_START_UP_ONOFF_SET_ONOFF_TO_PREVIOUS,
            )
        device.zcl_relay_on(1)
        device.step_time(50)
        device.zcl_relay_on(2)
        device.step_time(60)
        assert device.get_gpio("B0", refresh=True) is False
        assert device.get_gpio("B1", refresh=True) is True

    # Session 2: neither relay persisted while ep2 pulse was still active; now wait for both
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(1) == "0"
        assert device.zcl_relay_get(2) == "0"
        _advance_time(device, 150)

        device.zcl_relay_on(1)
        device.step_time(50)
        device.zcl_relay_on(2)
        _advance_time(device, 120)
        assert device.get_gpio("B0", refresh=True) is False
        assert device.get_gpio("B1", refresh=True) is False

    # Session 3: both persisted once all simultaneous pulses ended
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(1) == "1"
        assert device.zcl_relay_get(2) == "1"


def test_latching_startup_mode_toggle_persists_after_boot_cooldown() -> None:
    cfg = "X;Y;LP20;PD500;RB0C0;"
    endpoint = 1

    # Session 1: store TOGGLE mode with initial OFF state
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        device.write_zigbee_attr(
            endpoint,
            ZCL_CLUSTER_ON_OFF,
            ZCL_ATTR_START_UP_ONOFF,
            ZCL_START_UP_ONOFF_SET_ONOFF_TOGGLE,
        )

    # Session 2: toggles OFF -> ON on boot; wait past boot pulse + cooldown to persist ON
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "1"
        _advance_time(device, 600)

    # Session 3: toggles ON -> OFF on boot; wait past boot pulse + cooldown to persist OFF
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "0"
        _advance_time(device, 600)

    # Session 4: toggles OFF -> ON again
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "1"


def test_latching_pd_less_than_lp_and_pulse_cancel(
    capsys: pytest.CaptureFixture[str],
) -> None:
    cfg = "X;Y;LP100;PD20;RB0C0;"
    endpoint = 1
    relay_nv_write_marker = "[NVM] Wrote 4 bytes to item 09"

    def drain_stderr(proc: StubProc) -> str:
        if proc._stderr_forward_thread is not None:
            proc._stderr_forward_thread.join(timeout=1.0)
        return capsys.readouterr().err

    # Session 1: configure PREVIOUS mode (1 write), turn ON, reboot after PD20 expires (t=40 ms)
    # while LP100 pulse is still active -> must NOT persist ON yet
    capsys.readouterr()
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        device.write_zigbee_attr(
            endpoint,
            ZCL_CLUSTER_ON_OFF,
            ZCL_ATTR_START_UP_ONOFF,
            ZCL_START_UP_ONOFF_SET_ONOFF_TO_PREVIOUS,
        )
        device.zcl_relay_on(endpoint)
        _advance_time(device, 40, step_ms=20)
        assert device.get_gpio("B0", refresh=True) is True
    err = drain_stderr(proc)
    assert err.count(relay_nv_write_marker) == 1

    # Session 2: must still boot OFF; cancel an in-flight ON pulse with OFF at t=30 ms
    # (after PD20 allows a new pulse) -> must NOT spuriously flush ON during cancel,
    # and once OFF ends, final state matches persisted OFF (0 writes total)
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "0"
        _advance_time(device, 150, step_ms=50)

        device.zcl_relay_on(endpoint)
        _advance_time(device, 30, step_ms=10)
        assert device.get_gpio("B0", refresh=True) is True

        # Cancels in-flight ON pulse via relay_clear_latching_pulse_pins()
        device.zcl_relay_off(endpoint)
        _advance_time(device, 40, step_ms=20)
        assert device.get_gpio("B0", refresh=True) is False
        assert device.get_gpio("C0", refresh=True) is True

        # Wait for OFF pulse to complete
        _advance_time(device, 100, step_ms=50)
        assert device.get_gpio("C0", refresh=True) is False
    err = drain_stderr(proc)
    assert err.count(relay_nv_write_marker) == 0

    # Session 3: verify active_pulse_count stays balanced in the same process after cancel:
    # cancel an in-flight OFF pulse with ON, then confirm ON flushes once (1 write) when done
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "0"
        _advance_time(device, 150, step_ms=50)

        device.zcl_relay_off(endpoint)
        _advance_time(device, 30, step_ms=10)
        assert device.get_gpio("C0", refresh=True) is True

        # Cancels in-flight OFF pulse with ON in the same process
        device.zcl_relay_on(endpoint)
        _advance_time(device, 40, step_ms=20)
        assert device.get_gpio("C0", refresh=True) is False
        assert device.get_gpio("B0", refresh=True) is True

        # Wait for ON pulse to complete and flush deferred NV write
        _advance_time(device, 100, step_ms=50)
        assert device.get_gpio("B0", refresh=True) is False
    err = drain_stderr(proc)
    assert err.count(relay_nv_write_marker) == 1

    # Session 4: ON state persisted across reboot
    with StubProc(device_config=cfg) as proc:
        device = Device(proc)
        assert device.zcl_relay_get(endpoint) == "1"
