from tests.conftest import Device, StubProc, ZCLCommandEvent
from tests.zcl_consts import (
    ZCL_CLUSTER_LEVEL_CONTROL,
    ZCL_CLUSTER_ON_OFF,
    ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF,
    ZCL_CMD_LEVEL_STOP_WITH_ON_OFF,
    ZCL_CMD_ONOFF_OFF,
    ZCL_CMD_ONOFF_ON,
)


DEVICE_CONFIG = "StubManufacturer;StubDevice;KA0B1u;"


def sent_commands(device: Device) -> list[ZCLCommandEvent]:
    return [
        ZCLCommandEvent.from_event(event)
        for event in device._events
        if event.kind == "zcl_cmd_send"
    ]


def test_dimmer_key_short_presses_send_onoff_commands() -> None:
    with StubProc(device_config=DEVICE_CONFIG) as proc:
        device = Device(proc)

        device.click_button("A0")
        device.wait_for_cmd_send(1, ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_ON)
        device.click_button("B1")
        device.wait_for_cmd_send(1, ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_OFF)

        commands = sent_commands(device)
        assert [(command.cluster, command.cmd) for command in commands] == [
            (ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_ON),
            (ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_OFF),
        ]


def test_dimmer_key_long_press_stops_level_move_without_onoff() -> None:
    with StubProc(device_config=DEVICE_CONFIG) as proc:
        device = Device(proc)

        device.long_click_button("A0", duration_ms=900)
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF
        )
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF
        )

        commands = sent_commands(device)
        assert [(command.cluster, command.cmd) for command in commands] == [
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF),
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF),
        ]
