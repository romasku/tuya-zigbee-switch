"""Tests for the single-button cover switch ("X<pin><pull>").

One button controls one or more covers:
  - a cover moving                 -> STOP
  - stopped, any cover closed      -> OPEN
  - stopped, every cover open      -> CLOSE
  - stopped part-way               -> reverse the last movement
State comes from the switch's own commands and from attribute reports of bound covers:
their moving state when they report one (OperationalStatus, or SONOFF's motor status in
cluster 0xFC11), and CurrentPositionLiftPercentage (0 = open, 100 = closed). Covers report their position only
when they stop, or while moving too (the SONOFF MINI-ZBRBS every 5 s, plus its final
position twice); all are covered.
Without any report the button cycles open/stop/close/stop.
"""
import pytest

from client import StubProc
from conftest import Device, ZCLCommandEvent, MINIMUM_SWITCH_TIME_MS
from zcl_consts import (
    ZCL_ONOFF_CONFIGURATION_RELAY_MODE_DETACHED,
    ZCL_CLUSTER_WINDOW_COVERING,
    ZCL_CLUSTER_COVER_SWITCH_CONFIG,
    ZCL_CMD_WINDOW_COVERING_UP_OPEN,
    ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE,
    ZCL_CMD_WINDOW_COVERING_STOP,
)

OPEN = ZCL_CMD_WINDOW_COVERING_UP_OPEN
CLOSE = ZCL_CMD_WINDOW_COVERING_DOWN_CLOSE
STOP = ZCL_CMD_WINDOW_COVERING_STOP

ATTR_LIFT_PERCENT = 0x0008
ATTR_OPERATIONAL_STATUS = 0x000A
ATTR_COVER_SWITCH_REVERSAL = 0x0002
TYPE_UINT8 = 0x20
TYPE_BITMAP8 = 0x18

BLIND_A = 0x1A1A
BLIND_B = 0x2B2B


def report(d: Device, ep: int, value: int, src: int = BLIND_A,
           attr: int = ATTR_LIFT_PERCENT, dtype: int = TYPE_UINT8) -> None:
    res = d.p.exec(f"zcl_report {ep} 0x{ZCL_CLUSTER_WINDOW_COVERING:04X} 0x{attr:04X} "
                   f"0x{dtype:02X} {value} 0x{src:04X} 1")
    assert res.ok, res


MOTOR_STOPPED, MOTOR_OPENING, MOTOR_CLOSING = 0, 1, 2


def motor(d: Device, ep: int, value: int, src: int = BLIND_A) -> None:
    """Moving state report: OperationalStatus, lift bits 2-3 (0 stopped, 1 opening, 2 closing)."""
    report(d, ep, value << 2, src=src, attr=ATTR_OPERATIONAL_STATUS, dtype=TYPE_BITMAP8)


ZCL_CLUSTER_SONOFF = 0xFC11
ATTR_SONOFF_MOTOR = 0x5013


def sonoff_motor(d: Device, ep: int, value: int, src: int = BLIND_A, attr: int = ATTR_SONOFF_MOTOR) -> None:
    """SONOFF MINI-ZBRBS motor status report (cluster 0xFC11, attribute 0x5013)."""
    res = d.p.exec(f"zcl_report {ep} 0x{ZCL_CLUSTER_SONOFF:04X} 0x{attr:04X} "
                   f"0x{TYPE_UINT8:02X} {value} 0x{src:04X} 1")
    assert res.ok, res


def has_cluster(d: Device, ep: int, cluster: int) -> dict:
    res = d.p.exec(f"zcl_has_cluster {ep} 0x{cluster:04X}")
    assert res.ok, res
    return {k: res.payload[k] == "1" for k in ("server", "client")}


def covering_cmds(d: Device, ep: int) -> list[int]:
    cmds = []
    for e in d._events:
        if e.kind != "zcl_cmd_send":
            continue
        evt = ZCLCommandEvent.from_event(e)
        if evt.ep == ep and evt.cluster == ZCL_CLUSTER_WINDOW_COVERING:
            cmds.append(evt.cmd)
    return cmds


def press(d: Device, ep: int, pin: str = "A0") -> list[int]:
    d.clear_events()
    d.click_button(pin)
    return covering_cmds(d, ep)


@pytest.fixture
def single() -> Device:
    p = StubProc(device_config="Mfr;Model;XA0u;").start()
    try:
        d = Device(p)
        d.step_time(MINIMUM_SWITCH_TIME_MS)
        yield d
    finally:
        p.stop()


@pytest.fixture
def shared() -> Device:
    # Momentary button A0 drives a switch (ep1) with relay B0 (ep2), like a wall switch gang whose button
    # also controls blinds. The cover switch shares the switch's endpoint: no endpoint of its own.
    p = StubProc(device_config="Mfr;Model;SA0u;RB0;M;XA0u;").start()
    try:
        d = Device(p)
        d.step_time(MINIMUM_SWITCH_TIME_MS)
        yield d
    finally:
        p.stop()


def make(cfg: str):
    p = StubProc(device_config=cfg).start()
    d = Device(p)
    d.step_time(MINIMUM_SWITCH_TIME_MS)
    return p, d


def has_attr(d: Device, ep: int, cluster: int, attr: int) -> bool:
    return d.p.exec(f"zcl_read {ep} 0x{cluster:04X} 0x{attr:04X}").ok


# ----------------------------------------------------------------------------
# No feedback: cycle
# ----------------------------------------------------------------------------


def test_no_feedback_cycles_open_stop_close_stop(single: Device):
    assert press(single, 1) == [OPEN]
    single.step_time(5000)
    assert press(single, 1) == [STOP]
    single.step_time(5000)
    assert press(single, 1) == [CLOSE]
    single.step_time(5000)
    assert press(single, 1) == [STOP]
    single.step_time(5000)
    assert press(single, 1) == [OPEN]


def test_no_feedback_after_travel_time_reverses_without_stop(single: Device):
    assert press(single, 1) == [OPEN]
    single.step_time(61000)
    assert press(single, 1) == [CLOSE]


def test_quick_second_press_stops_before_first_report(single: Device):
    report(single, 1, 100)  # closed
    assert press(single, 1) == [OPEN]
    single.step_time(500)
    assert press(single, 1) == [STOP]


# ----------------------------------------------------------------------------
# Position at rest
# ----------------------------------------------------------------------------


def test_closed_cover_opens(single: Device):
    report(single, 1, 100)
    assert press(single, 1) == [OPEN]


def test_open_cover_closes(single: Device):
    report(single, 1, 0)
    assert press(single, 1) == [CLOSE]


def test_partly_open_cover_without_history_opens(single: Device):
    report(single, 1, 40)
    assert press(single, 1) == [OPEN]


def test_nearly_closed_counts_as_closed(single: Device):
    report(single, 1, 96)
    assert press(single, 1) == [OPEN]


def test_nearly_open_counts_as_open(single: Device):
    report(single, 1, 4)
    assert press(single, 1) == [CLOSE]


def test_invalid_lift_is_ignored(single: Device):
    report(single, 1, 0xFF)
    assert press(single, 1) == [OPEN]  # still no feedback


def test_reversal_flips_position_meaning(single: Device):
    single.write_zigbee_attr(1, ZCL_CLUSTER_COVER_SWITCH_CONFIG, ATTR_COVER_SWITCH_REVERSAL, 1)
    report(single, 1, 0)  # reports 0 = closed
    assert press(single, 1) == [OPEN]


# ----------------------------------------------------------------------------
# Covers that report only when they stop (SONOFF MINI-ZBRBS)
# ----------------------------------------------------------------------------


def test_stop_reporter_press_while_moving_stops(single: Device):
    report(single, 1, 0)
    assert press(single, 1) == [CLOSE]
    single.step_time(5000)  # moving, no reports
    assert press(single, 1) == [STOP]


def test_stop_reporter_reverses_after_stop(single: Device):
    report(single, 1, 0)
    assert press(single, 1) == [CLOSE]
    single.step_time(5000)
    assert press(single, 1) == [STOP]
    single.step_time(300)
    report(single, 1, 32)  # its position once stopped
    single.step_time(300)
    assert press(single, 1) == [OPEN]  # straight away, and the other way
    single.step_time(4000)
    assert press(single, 1) == [STOP]
    single.step_time(300)
    report(single, 1, 12)
    single.step_time(2000)
    assert press(single, 1) == [CLOSE]


def test_stop_reporter_reaching_the_end(single: Device):
    report(single, 1, 0)
    assert press(single, 1) == [CLOSE]
    single.step_time(20000)
    report(single, 1, 100)  # arrived
    single.step_time(500)
    assert press(single, 1) == [OPEN]


def test_stop_reporter_stopped_elsewhere(single: Device):
    report(single, 1, 0)
    assert press(single, 1) == [CLOSE]
    single.step_time(8000)
    report(single, 1, 40)  # stopped part-way by Home Assistant or its own switch
    single.step_time(500)
    assert press(single, 1) == [OPEN]


def test_direction_learnt_from_reports(single: Device):
    report(single, 1, 0)
    single.step_time(20000)
    report(single, 1, 40)  # Home Assistant closed it part-way
    single.step_time(5000)
    assert press(single, 1) == [OPEN]
    single.step_time(5000)
    assert press(single, 1) == [STOP]
    single.step_time(20000)
    report(single, 1, 70)  # Home Assistant closed it further
    single.step_time(5000)
    assert press(single, 1) == [OPEN]


def test_unchanged_report_at_start_keeps_moving(single: Device):
    report(single, 1, 30)
    assert press(single, 1) == [OPEN]
    single.step_time(200)
    report(single, 1, 30)  # some covers repeat their position when they start
    single.step_time(3000)
    assert press(single, 1) == [STOP]


# ----------------------------------------------------------------------------
# Covers that report while moving
# ----------------------------------------------------------------------------


def test_moving_cover_stops(single: Device):
    report(single, 1, 100)
    assert press(single, 1) == [OPEN]
    single.step_time(3000)
    report(single, 1, 90)
    single.step_time(1000)
    report(single, 1, 80)
    single.step_time(500)
    assert press(single, 1) == [STOP]


def test_after_stop_next_press_reverses(single: Device):
    report(single, 1, 100)
    assert press(single, 1) == [OPEN]
    for lift in (90, 80, 70):
        single.step_time(1000)
        report(single, 1, lift)
    single.step_time(500)
    assert press(single, 1) == [STOP]
    single.step_time(200)
    report(single, 1, 68)  # settling after the stop
    single.step_time(500)
    assert press(single, 1) == [CLOSE]


def test_cover_moved_by_someone_else_is_stopped(single: Device):
    report(single, 1, 0)
    single.step_time(10000)
    report(single, 1, 10)  # moved by Home Assistant or a remote
    single.step_time(1000)
    report(single, 1, 20)
    assert press(single, 1) == [STOP]
    single.step_time(500)
    assert press(single, 1) == [OPEN]  # it was closing


def test_finished_move_is_not_moving(single: Device):
    report(single, 1, 100)
    press(single, 1)
    for lift in (80, 50, 20, 0):
        single.step_time(1000)
        report(single, 1, lift)
    single.step_time(500)
    assert press(single, 1) == [CLOSE]


def test_continuous_cover_stopped_elsewhere_goes_quiet(single: Device):
    report(single, 1, 100)
    assert press(single, 1) == [OPEN]
    for lift in (90, 80, 70):
        single.step_time(1000)
        report(single, 1, lift)
    single.step_time(7500)  # stopped by someone else: no more reports
    assert press(single, 1) == [CLOSE]


def test_operational_status_moving_stops(single: Device):
    report(single, 1, 50)
    report(single, 1, 0b0000_0100, attr=ATTR_OPERATIONAL_STATUS, dtype=TYPE_BITMAP8)  # opening
    assert press(single, 1) == [STOP]
    report(single, 1, 0, attr=ATTR_OPERATIONAL_STATUS, dtype=TYPE_BITMAP8)
    single.step_time(3000)
    assert press(single, 1) == [CLOSE]  # it was opening


# ----------------------------------------------------------------------------
# One button, many covers
# ----------------------------------------------------------------------------


def test_any_closed_cover_opens_all(single: Device):
    report(single, 1, 0, src=BLIND_A)
    report(single, 1, 100, src=BLIND_B)
    assert press(single, 1) == [OPEN]


def test_all_open_covers_close(single: Device):
    report(single, 1, 0, src=BLIND_A)
    report(single, 1, 2, src=BLIND_B)
    assert press(single, 1) == [CLOSE]


def test_part_way_covers_reverse(single: Device):
    report(single, 1, 0, src=BLIND_A)
    report(single, 1, 30, src=BLIND_B)
    assert press(single, 1) == [OPEN]  # no history yet
    single.step_time(20000)
    report(single, 1, 0, src=BLIND_B)
    single.step_time(500)
    assert press(single, 1) == [CLOSE]  # both open now


def test_many_covers_running_until_all_arrive(single: Device):
    report(single, 1, 0, src=BLIND_A)
    report(single, 1, 0, src=BLIND_B)
    assert press(single, 1) == [CLOSE]
    single.step_time(15000)
    report(single, 1, 100, src=BLIND_A)  # A is down, B still going
    single.step_time(300)
    report(single, 1, 100, src=BLIND_B)
    single.step_time(500)
    assert press(single, 1) == [OPEN]


def test_any_moving_cover_stops_all(single: Device):
    report(single, 1, 0, src=BLIND_A)
    report(single, 1, 50, src=BLIND_B)
    single.step_time(1000)
    report(single, 1, 45, src=BLIND_B)
    single.step_time(1000)
    report(single, 1, 40, src=BLIND_B)
    assert press(single, 1) == [STOP]


def test_more_covers_than_slots(single: Device):
    for i in range(6):
        single.step_time(10)
        report(single, 1, 0, src=0x3000 + i)
    single.step_time(10)
    report(single, 1, 100, src=0x4000)  # replaces the oldest entry
    assert press(single, 1) == [OPEN]


# ----------------------------------------------------------------------------
# Button shared with a switch
# ----------------------------------------------------------------------------


def test_shared_button_drives_switch_and_cover(shared: Device):
    assert shared.get_gpio("B0") is False
    cmds = press(shared, 1)
    assert cmds == [OPEN]
    assert shared.get_gpio("B0", refresh=True) is True  # switch still toggles its relay


def test_shared_button_feedback(shared: Device):
    report(shared, 1, 0)
    assert press(shared, 1) == [CLOSE]


def test_reports_to_other_endpoints_are_ignored(shared: Device):
    report(shared, 2, 100)  # relay endpoint
    report(shared, 3, 100)  # no such endpoint (the cover switch has none of its own)
    report(shared, 9, 100)  # no such endpoint
    assert press(shared, 1) == [OPEN]  # no feedback yet -> first press opens


def test_shared_button_with_detached_relay_keeps_relay_quiet(shared: Device):
    # Typical blind gang: nothing wired to its relay, so the relay is detached (no click)
    shared.zcl_switch_relay_mode_set(1, ZCL_ONOFF_CONFIGURATION_RELAY_MODE_DETACHED)
    report(shared, 1, 100)
    assert press(shared, 1) == [OPEN]
    assert shared.get_gpio("B0", refresh=True) is False


def test_shared_cover_switch_lives_on_the_switch_endpoint(shared: Device):
    assert has_attr(shared, 1, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)   # cover switch config on ep1
    assert has_attr(shared, 2, 0x0006, 0x0000)                             # relay on ep2
    assert not has_attr(shared, 3, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)  # no third endpoint


def test_four_gang_switch_fits_a_blind_button():
    # 4 switches + 4 relays = the 8 endpoints the Telink stack has; the blind button adds none
    cfg = "Mfr;Model;SA0u;RB0;SA1u;RB1;SA2u;RB2;SA3u;RB3;M;XA0u;"
    p, d = make(cfg)
    try:
        assert has_attr(d, 1, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
        assert has_attr(d, 8, 0x0006, 0x0000)        # last relay still on ep8
        assert not has_attr(d, 9, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
        d.zcl_switch_relay_mode_set(1, ZCL_ONOFF_CONFIGURATION_RELAY_MODE_DETACHED)
        assert press(d, 1, "A0") == [OPEN]
        report(d, 1, 0)
        assert press(d, 1, "A0") == [CLOSE]
    finally:
        p.stop()


def test_four_gang_switch_blind_button_on_another_gang():
    cfg = "Mfr;Model;SA0u;RB0;SA1u;RB1;SA2u;RB2;SA3u;RB3;M;XA2u;"
    p, d = make(cfg)
    try:
        assert has_attr(d, 3, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
        assert not has_attr(d, 1, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
        assert press(d, 3, "A2") == [OPEN]
    finally:
        p.stop()


def test_duplicate_blind_entry_is_ignored():
    p, d = make("Mfr;Model;SA0u;RB0;M;XA0u;XA0u;")
    try:
        assert press(d, 1, "A0") == [OPEN]          # one command per press, not two
        assert not has_attr(d, 3, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
    finally:
        p.stop()


def test_dedicated_blind_button_keeps_its_own_endpoint():
    # A button with no switch on its pin: the cover switch gets its own endpoint after the relays
    p, d = make("Mfr;Model;SA0u;RB0;M;XA1u;")
    try:
        assert has_attr(d, 3, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
        assert not has_attr(d, 1, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
        assert press(d, 3, "A1") == [OPEN]
    finally:
        p.stop()


# ----------------------------------------------------------------------------
# Covers that report every few seconds while moving (SONOFF MINI-ZBRBS)
# ----------------------------------------------------------------------------
#
# Seen in a real log: position every 5 s while moving, the final position twice when it
# stops, and the end position when it gets there.


def periodic_close_learnt(d: Device) -> None:
    """One movement from open, long enough for the switch to see reports while moving; ends stopped at 40."""
    report(d, 1, 0)
    assert press(d, 1) == [CLOSE]
    d.step_time(5000)
    report(d, 1, 20)
    d.step_time(5000)
    report(d, 1, 40)
    d.step_time(1000)
    assert press(d, 1) == [STOP]
    d.step_time(300)
    report(d, 1, 44)        # settling after our stop
    report(d, 1, 44)
    d.step_time(2000)


def test_periodic_reporter_press_between_reports_stops(single: Device):
    report(single, 1, 0)
    assert press(single, 1) == [CLOSE]
    single.step_time(5000)
    report(single, 1, 20)
    single.step_time(5000)
    report(single, 1, 40)
    single.step_time(4000)  # 4 s after its last report, 1 s before the next: still moving
    assert press(single, 1) == [STOP]


def test_periodic_reporter_learnt_first_report_means_moving(single: Device):
    periodic_close_learnt(single)
    assert press(single, 1) == [OPEN]    # part-way after closing: reverse
    single.step_time(5000)
    report(single, 1, 24)
    single.step_time(1000)
    assert press(single, 1) == [STOP]    # not "stopped at 24": it reports while moving


def test_repeated_final_position_means_stopped(single: Device):
    periodic_close_learnt(single)
    assert press(single, 1) == [OPEN]
    single.step_time(5000)
    report(single, 1, 24)
    single.step_time(2000)
    report(single, 1, 18)    # stopped by someone else: its final position, twice
    report(single, 1, 18)
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]   # stopped part-way while opening: reverse


def test_reaching_the_end_after_a_gap_in_reports(single: Device):
    # Opening from 30: one report on the way, then the end 4 s later. A press 2 s after it
    # used to send STOP to blinds that had already stopped.
    periodic_close_learnt(single)
    assert press(single, 1) == [OPEN]
    single.step_time(5000)
    report(single, 1, 10)
    single.step_time(4000)
    report(single, 1, 0)
    report(single, 1, 0)
    single.step_time(2000)
    assert press(single, 1) == [CLOSE]


def test_open_when_already_open_is_done_at_once(single: Device):
    # First press with nothing known opens; the blind was at the top already, runs for a
    # moment and reports the top. The next press closes (it used to send STOP).
    assert press(single, 1) == [OPEN]
    single.step_time(1200)
    report(single, 1, 0)
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]


def test_two_periodic_blinds_both_reach_the_end(single: Device):
    report(single, 1, 0, src=BLIND_A)
    report(single, 1, 0, src=BLIND_B)
    assert press(single, 1) == [CLOSE]
    for lift in (20, 40, 61, 82):
        single.step_time(5000)
        report(single, 1, lift, src=BLIND_A)
        report(single, 1, lift, src=BLIND_B)
    single.step_time(4000)
    report(single, 1, 100, src=BLIND_A)
    report(single, 1, 100, src=BLIND_A)
    single.step_time(1000)
    assert press(single, 1) == [STOP]    # B is still on its way
    single.step_time(300)
    report(single, 1, 98, src=BLIND_B)
    single.step_time(2000)
    assert press(single, 1) == [OPEN]    # both closed


# ----------------------------------------------------------------------------
# Moving state reports (OperationalStatus lift bits: 0 stopped, 1 opening, 2 closing)
# ----------------------------------------------------------------------------


def test_motor_status_moving_stops(single: Device):
    report(single, 1, 50)
    motor(single, 1, MOTOR_OPENING)
    assert press(single, 1) == [STOP]
    motor(single, 1, MOTOR_STOPPED)
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]   # it was opening


def test_motor_status_beats_position_guesswork(single: Device):
    report(single, 1, 100)
    assert press(single, 1) == [OPEN]
    single.step_time(600)
    motor(single, 1, MOTOR_OPENING)
    single.step_time(5000)
    report(single, 1, 80)
    single.step_time(10000)              # no reports for 10 s, but it hasn't said it stopped
    assert press(single, 1) == [STOP]
    single.step_time(500)
    motor(single, 1, MOTOR_STOPPED)
    report(single, 1, 31)
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]


def test_motor_status_reaching_the_end(single: Device):
    report(single, 1, 30)
    assert press(single, 1) == [OPEN]
    single.step_time(600)
    motor(single, 1, MOTOR_OPENING)
    single.step_time(5000)
    report(single, 1, 10)
    single.step_time(3000)
    report(single, 1, 0)
    report(single, 1, 0)
    single.step_time(500)
    motor(single, 1, MOTOR_STOPPED)
    single.step_time(1500)
    assert press(single, 1) == [CLOSE]


def test_motor_stopped_right_after_our_command_predates_it(single: Device):
    report(single, 1, 50)
    motor(single, 1, MOTOR_STOPPED)
    single.step_time(1000)
    assert press(single, 1) == [OPEN]
    single.step_time(100)
    motor(single, 1, MOTOR_STOPPED)      # sent before it got our open
    single.step_time(1000)
    assert press(single, 1) == [STOP]


def test_motor_status_of_cover_moved_elsewhere(single: Device):
    report(single, 1, 0)
    motor(single, 1, MOTOR_CLOSING)      # Home Assistant closes it
    single.step_time(3000)
    assert press(single, 1) == [STOP]
    motor(single, 1, MOTOR_STOPPED)
    report(single, 1, 30)
    single.step_time(1000)
    assert press(single, 1) == [OPEN]    # it was closing: reverse


@pytest.mark.parametrize("starting_lift,first,reverse", [(100, OPEN, CLOSE), (0, CLOSE, OPEN)])
@pytest.mark.parametrize("end_feedback", ["motor_only", "stop_button", "timeout"])
def test_missing_lift_report_does_not_trap_button(shared: Device, starting_lift, first, reverse, end_feedback):
    # At the start the switch learns one end. The movement reaches the other end,
    # but none of the position reports make it back to this wall switch.
    report(shared, 1, starting_lift)
    assert press(shared, 1) == [first]
    shared.step_time(600)
    if end_feedback == "motor_only":
        motor(shared, 1, MOTOR_OPENING if first == OPEN else MOTOR_CLOSING)
        shared.step_time(20000)
        motor(shared, 1, MOTOR_STOPPED)
    elif end_feedback == "stop_button":
        shared.step_time(5000)
        assert press(shared, 1) == [STOP]
    else:
        shared.step_time(61000)
    shared.step_time(1000)
    assert press(shared, 1) == [reverse]


def test_repeated_old_end_report_does_not_rearm_end_hint(shared: Device):
    report(shared, 1, 100)
    assert press(shared, 1) == [OPEN]
    shared.step_time(100)
    report(shared, 1, 100)  # a delayed repeat of the position before the command
    shared.step_time(4000)
    assert press(shared, 1) == [STOP]
    shared.step_time(1000)
    assert press(shared, 1) == [CLOSE]


def test_second_blinds_stale_end_does_not_override_reversal(single: Device):
    report(single, 1, 0, src=BLIND_A)
    report(single, 1, 100, src=BLIND_B)
    assert press(single, 1) == [OPEN]
    single.step_time(600)
    motor(single, 1, MOTOR_OPENING, src=BLIND_B)
    single.step_time(20000)
    motor(single, 1, MOTOR_STOPPED, src=BLIND_B)  # no final lift from B
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]


def test_external_motion_invalidates_old_end_position(single: Device):
    report(single, 1, 100)
    motor(single, 1, MOTOR_OPENING)  # the other bedroom switch started the blind
    single.step_time(20000)
    motor(single, 1, MOTOR_STOPPED)  # the lift reports didn't reach this switch
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]


def test_blind_that_missed_our_stop_is_stopped_again(single: Device):
    report(single, 1, 50, src=BLIND_A)
    report(single, 1, 50, src=BLIND_B)
    motor(single, 1, MOTOR_STOPPED, src=BLIND_A)
    motor(single, 1, MOTOR_STOPPED, src=BLIND_B)
    single.step_time(1000)
    assert press(single, 1) == [OPEN]
    single.step_time(600)
    motor(single, 1, MOTOR_OPENING, src=BLIND_A)
    motor(single, 1, MOTOR_OPENING, src=BLIND_B)
    single.step_time(2000)
    assert press(single, 1) == [STOP]
    single.step_time(400)
    motor(single, 1, MOTOR_STOPPED, src=BLIND_A)   # A stopped; B never got the stop
    report(single, 1, 41, src=BLIND_A)
    single.step_time(3000)
    report(single, 1, 30, src=BLIND_B)             # B still on its way
    single.step_time(500)
    assert press(single, 1) == [STOP]              # not a reversal
    single.step_time(400)
    motor(single, 1, MOTOR_STOPPED, src=BLIND_B)
    report(single, 1, 29, src=BLIND_B)
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]


def test_one_blind_still_moving_by_its_status(single: Device):
    report(single, 1, 50, src=BLIND_A)
    report(single, 1, 50, src=BLIND_B)
    motor(single, 1, MOTOR_STOPPED, src=BLIND_A)
    motor(single, 1, MOTOR_CLOSING, src=BLIND_B)
    single.step_time(1000)
    assert press(single, 1) == [STOP]


def test_four_gang_switch_fits_three_blind_buttons():
    # 4 switches + 4 relays, and a blind button on three of the gangs: 39 clusters
    cfg = "Mfr;Model;SA0u;RB0;SA1u;RB1;SA2u;RB2;SA3u;RB3;M;XA0u;XA1u;XA2u;"
    p, d = make(cfg)
    try:
        for ep in (1, 2, 3):
            assert has_attr(d, ep, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
            assert has_cluster(d, ep, ZCL_CLUSTER_SONOFF)["client"]
        assert not has_attr(d, 4, ZCL_CLUSTER_COVER_SWITCH_CONFIG, 0x0000)
        for ep in (5, 6, 7, 8):
            assert has_attr(d, ep, 0x0006, 0x0000)      # relays intact
        for ep, pin in ((1, "A0"), (2, "A1"), (3, "A2")):
            d.zcl_switch_relay_mode_set(ep, ZCL_ONOFF_CONFIGURATION_RELAY_MODE_DETACHED)
            assert press(d, ep, pin) == [OPEN]
    finally:
        p.stop()


# ----------------------------------------------------------------------------
# SONOFF MINI-ZBRBS motor status (cluster 0xFC11, attribute 0x5013: 0 stopped, 1 opening, 2 closing)
# ----------------------------------------------------------------------------


def test_single_button_endpoint_offers_sonoff_cluster_for_binding(single: Device, shared: Device):
    assert has_cluster(single, 1, ZCL_CLUSTER_SONOFF) == {"server": False, "client": True}
    assert has_cluster(shared, 1, ZCL_CLUSTER_SONOFF) == {"server": False, "client": True}


def test_two_button_cover_switch_has_no_sonoff_cluster():
    p, d = make("Mfr;Model;XA0A1u;")
    try:
        assert has_cluster(d, 1, ZCL_CLUSTER_SONOFF) == {"server": False, "client": False}
    finally:
        p.stop()


def test_sonoff_motor_status_moving_stops(single: Device):
    report(single, 1, 50)
    sonoff_motor(single, 1, MOTOR_OPENING)
    assert press(single, 1) == [STOP]
    sonoff_motor(single, 1, MOTOR_STOPPED)
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]   # it was opening


def test_sonoff_motor_status_beats_position_guesswork(single: Device):
    report(single, 1, 100)
    assert press(single, 1) == [OPEN]
    single.step_time(600)
    sonoff_motor(single, 1, MOTOR_OPENING)
    single.step_time(5000)
    report(single, 1, 80)
    single.step_time(10000)              # no reports for 10 s, but it hasn't said it stopped
    assert press(single, 1) == [STOP]
    single.step_time(500)
    sonoff_motor(single, 1, MOTOR_STOPPED)
    report(single, 1, 31)
    single.step_time(1000)
    assert press(single, 1) == [CLOSE]


def test_sonoff_motor_status_of_cover_moved_elsewhere(single: Device):
    report(single, 1, 0)
    sonoff_motor(single, 1, MOTOR_CLOSING)   # Home Assistant closes it
    single.step_time(3000)
    assert press(single, 1) == [STOP]
    sonoff_motor(single, 1, MOTOR_STOPPED)
    report(single, 1, 30)
    single.step_time(1000)
    assert press(single, 1) == [OPEN]    # it was closing: reverse


def test_other_sonoff_attributes_are_ignored(single: Device):
    report(single, 1, 100)
    sonoff_motor(single, 1, MOTOR_OPENING, attr=0x5012)
    single.step_time(1000)
    assert press(single, 1) == [OPEN]    # not taken as moving

