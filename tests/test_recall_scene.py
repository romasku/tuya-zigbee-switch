import pytest

from tests.conftest import DEBOUNCE_MS, Device, StubProc, ZCLCommandEvent, wait_for
from tests.zcl_consts import (
    ZCL_ATTR_DIMMER_KEY_CONFIG_OFF_SCENE_GROUP,
    ZCL_ATTR_DIMMER_KEY_CONFIG_OFF_SCENE_ID,
    ZCL_ATTR_DIMMER_KEY_CONFIG_ON_SCENE_GROUP,
    ZCL_ATTR_DIMMER_KEY_CONFIG_ON_SCENE_ID,
    ZCL_ATTR_ONOFF_CONFIGURATION_OFF_SCENE_GROUP,
    ZCL_ATTR_ONOFF_CONFIGURATION_OFF_SCENE_ID,
    ZCL_ATTR_ONOFF_CONFIGURATION_ON_SCENE_GROUP,
    ZCL_ATTR_ONOFF_CONFIGURATION_ON_SCENE_ID,
    ZCL_CLUSTER_DIMMER_KEY_CONFIG,
    ZCL_CLUSTER_LEVEL_CONTROL,
    ZCL_CLUSTER_ON_OFF,
    ZCL_CLUSTER_ON_OFF_SWITCH_CONFIG,
    ZCL_CLUSTER_SCENES,
    ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF,
    ZCL_CMD_LEVEL_STOP_WITH_ON_OFF,
    ZCL_CMD_ONOFF_OFF,
    ZCL_CMD_ONOFF_ON,
    ZCL_CMD_ONOFF_TOGGLE,
    ZCL_CMD_SCENES_RECALL_SCENE,
    ZCL_ONOFF_CONFIGURATION_BINDED_MODE_LONG,
    ZCL_ONOFF_CONFIGURATION_BINDED_MODE_RISE,
    ZCL_ONOFF_CONFIGURATION_BINDED_MODE_SHORT,
    ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_OFFON,
    ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_ONOFF,
    ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SIMPLE,
    ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SMART_SYNC,
    ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY,
    ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC,
    ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_TOGGLE,
    ZCL_SCENE_RECALL_DISABLED,
)


def sent_commands(device: Device) -> list[ZCLCommandEvent]:
    return [
        ZCLCommandEvent.from_event(event)
        for event in device._events
        if event.kind == "zcl_cmd_send"
    ]


def recall(group: int, scene: int) -> bytes:
    return bytes([group & 0xFF, (group >> 8) & 0xFF, scene])


def set_switch_scene(
    device: Device, endpoint: int, on_side: bool, group: int, scene: int
) -> None:
    group_attr = (
        ZCL_ATTR_ONOFF_CONFIGURATION_ON_SCENE_GROUP
        if on_side
        else ZCL_ATTR_ONOFF_CONFIGURATION_OFF_SCENE_GROUP
    )
    scene_attr = (
        ZCL_ATTR_ONOFF_CONFIGURATION_ON_SCENE_ID
        if on_side
        else ZCL_ATTR_ONOFF_CONFIGURATION_OFF_SCENE_ID
    )
    device.write_zigbee_attr(
        endpoint, ZCL_CLUSTER_ON_OFF_SWITCH_CONFIG, group_attr, group
    )
    device.write_zigbee_attr(
        endpoint, ZCL_CLUSTER_ON_OFF_SWITCH_CONFIG, scene_attr, scene
    )


def momentary_onoff(device: Device, action: int) -> None:
    device.zcl_switch_mode_set(1, ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY)
    device.zcl_switch_actions_set(1, action)


def test_switch_on_action_recalls_configured_scene() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        momentary_onoff(device, ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_ONOFF)
        set_switch_scene(device, 1, True, 1, 5)

        device.click_button("A0")
        event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )

        assert event.data == recall(1, 5)
        assert [(command.cluster, command.cmd) for command in sent_commands(device)] == [
            (ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE),
        ]


def test_switch_off_action_recalls_configured_scene() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        momentary_onoff(device, ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_OFFON)
        set_switch_scene(device, 1, True, 2, 3)

        device.click_button("A0")
        event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )

        assert event.data == recall(2, 3)


def test_switch_toggle_action_recalls_scene_on_each_side() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        device.zcl_switch_mode_set(1, ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_TOGGLE)
        device.zcl_switch_actions_set(
            1, ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SIMPLE
        )
        set_switch_scene(device, 1, True, 1, 1)
        set_switch_scene(device, 1, False, 2, 2)

        device.press_button("A0")
        on_event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )
        device.clear_events()
        device.release_button("A0")
        off_event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )

        assert on_event.data == recall(1, 1)
        assert off_event.data == recall(2, 2)


def test_switch_without_scene_keeps_onoff_command() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        momentary_onoff(device, ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_ONOFF)
        set_switch_scene(device, 1, False, 1, 4)

        device.click_button("A0")
        device.wait_for_cmd_send(1, ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_ON)

        assert [(command.cluster, command.cmd) for command in sent_commands(device)] == [
            (ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_ON),
        ]


def test_disabled_scene_group_restores_toggle_command() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        device.zcl_switch_mode_set(1, ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_TOGGLE)
        device.zcl_switch_actions_set(
            1, ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SIMPLE
        )
        set_switch_scene(device, 1, True, 1, 1)
        set_switch_scene(device, 1, True, ZCL_SCENE_RECALL_DISABLED, 1)

        device.press_button("A0")
        device.wait_for_cmd_send(1, ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_TOGGLE)

        assert [(command.cluster, command.cmd) for command in sent_commands(device)] == [
            (ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_TOGGLE),
        ]


def test_scene_attributes_survive_restart() -> None:
    config = "StubManufacturer;StubDevice;SA0u;"
    with StubProc(device_config=config) as proc:
        device = Device(proc)
        set_switch_scene(device, 1, True, 7, 9)

    with StubProc(device_config=config) as proc:
        device = Device(proc)
        momentary_onoff(device, ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_ONOFF)
        device.click_button("A0")
        event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )
        assert event.data == recall(7, 9)


def test_recall_scenes_on_all_switches_fit_with_four_relays() -> None:
    config = (
        "StubManufacturer;StubDevice;"
        "SA0u;SA1u;SA2u;SA3u;RB0;RB1;RB2;RB3;KC0C1u;"
    )
    with StubProc(device_config=config) as proc:
        device = Device(proc)

        device.zcl_relay_on(8)
        assert device.get_gpio("B3", refresh=True)

        device.write_zigbee_attr(
            9, ZCL_CLUSTER_DIMMER_KEY_CONFIG, ZCL_ATTR_DIMMER_KEY_CONFIG_OFF_SCENE_GROUP, 9
        )
        device.write_zigbee_attr(
            9, ZCL_CLUSTER_DIMMER_KEY_CONFIG, ZCL_ATTR_DIMMER_KEY_CONFIG_OFF_SCENE_ID, 1
        )
        device.click_button("C1")
        event = device.wait_for_cmd_send(
            9, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )
        assert event.data == recall(9, 1)


def test_dimmer_key_replaces_on_and_off_independently() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;KA0B1u;") as proc:
        device = Device(proc)
        device.write_zigbee_attr(
            1, ZCL_CLUSTER_DIMMER_KEY_CONFIG, ZCL_ATTR_DIMMER_KEY_CONFIG_ON_SCENE_GROUP, 256
        )
        device.write_zigbee_attr(
            1, ZCL_CLUSTER_DIMMER_KEY_CONFIG, ZCL_ATTR_DIMMER_KEY_CONFIG_ON_SCENE_ID, 7
        )
        device.write_zigbee_attr(
            1, ZCL_CLUSTER_DIMMER_KEY_CONFIG, ZCL_ATTR_DIMMER_KEY_CONFIG_OFF_SCENE_GROUP, 9
        )
        device.write_zigbee_attr(
            1, ZCL_CLUSTER_DIMMER_KEY_CONFIG, ZCL_ATTR_DIMMER_KEY_CONFIG_OFF_SCENE_ID, 1
        )

        device.click_button("A0")
        device.click_button("B1")
        wait_for(lambda: len(sent_commands(device)) >= 2)

        assert [(command.cluster, command.cmd, command.data) for command in sent_commands(device)] == [
            (ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE, recall(256, 7)),
            (ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE, recall(9, 1)),
        ]


def test_dimmer_key_off_scene_leaves_on_and_long_press() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;KA0B1u;") as proc:
        device = Device(proc)
        device.write_zigbee_attr(
            1, ZCL_CLUSTER_DIMMER_KEY_CONFIG, ZCL_ATTR_DIMMER_KEY_CONFIG_OFF_SCENE_GROUP, 1
        )
        device.write_zigbee_attr(
            1, ZCL_CLUSTER_DIMMER_KEY_CONFIG, ZCL_ATTR_DIMMER_KEY_CONFIG_OFF_SCENE_ID, 6
        )

        device.click_button("A0")
        device.wait_for_cmd_send(1, ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_ON)
        device.click_button("B1")
        down = device.wait_for_cmd_send(1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE)
        device.long_click_button("A0", duration_ms=900)
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF
        )
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF
        )

        assert down.data == recall(1, 6)
        assert [(command.cluster, command.cmd) for command in sent_commands(device)] == [
            (ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_ON),
            (ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE),
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF),
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF),
        ]


def command_pairs(device: Device) -> list[tuple[int, int]]:
    return [(command.cluster, command.cmd) for command in sent_commands(device)]


def prepare_momentary(device: Device, mode: int, binded_mode: int, action: int) -> None:
    device.zcl_switch_mode_set(1, mode)
    device.zcl_switch_binding_mode_set(1, binded_mode)
    device.zcl_switch_actions_set(1, action)
    if mode == ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC:
        device.set_gpio("A0", 0)
        device.step_time(DEBOUNCE_MS + 10)
        device.clear_events()


def press_switch(device: Device, mode: int) -> None:
    if mode == ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC:
        device.set_gpio("A0", 1)
        device.step_time(DEBOUNCE_MS + 10)
    else:
        device.press_button("A0")


def release_switch(device: Device, mode: int) -> None:
    if mode == ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC:
        device.set_gpio("A0", 0)
        device.step_time(DEBOUNCE_MS + 10)
    else:
        device.release_button("A0")


@pytest.mark.parametrize(
    "mode",
    [
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY,
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC,
    ],
)
@pytest.mark.parametrize(
    "action",
    [
        ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_ONOFF,
        ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_OFFON,
        ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SIMPLE,
        ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SMART_SYNC,
    ],
)
def test_momentary_short_press_recalls_on_scene(mode: int, action: int) -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        prepare_momentary(
            device, mode, ZCL_ONOFF_CONFIGURATION_BINDED_MODE_SHORT, action
        )
        set_switch_scene(device, 1, True, 3, 8)
        set_switch_scene(device, 1, False, 4, 9)

        press_switch(device, mode)
        device.step_time(100)
        assert command_pairs(device) == []

        release_switch(device, mode)
        event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )

        assert event.data == recall(3, 8)
        assert command_pairs(device) == [
            (ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE),
        ]


@pytest.mark.parametrize(
    "mode",
    [
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY,
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC,
    ],
)
def test_momentary_press_start_recalls_on_scene(mode: int) -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        prepare_momentary(
            device,
            mode,
            ZCL_ONOFF_CONFIGURATION_BINDED_MODE_RISE,
            ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_ONOFF,
        )
        set_switch_scene(device, 1, True, 5, 1)
        set_switch_scene(device, 1, False, 6, 2)

        press_switch(device, mode)
        event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )
        assert event.data == recall(5, 1)

        device.clear_events()
        release_switch(device, mode)
        device.step_time(100)
        assert command_pairs(device) == []


@pytest.mark.parametrize(
    "mode",
    [
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY,
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC,
    ],
)
def test_momentary_short_mode_long_press_keeps_level_without_scene(mode: int) -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        prepare_momentary(
            device,
            mode,
            ZCL_ONOFF_CONFIGURATION_BINDED_MODE_SHORT,
            ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SIMPLE,
        )
        set_switch_scene(device, 1, True, 1, 1)

        press_switch(device, mode)
        device.step_time(900)
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF
        )
        release_switch(device, mode)
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF
        )

        assert command_pairs(device) == [
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF),
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF),
        ]


@pytest.mark.parametrize(
    "mode",
    [
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY,
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC,
    ],
)
def test_momentary_long_mode_without_scene_sends_action_then_level(mode: int) -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        prepare_momentary(
            device,
            mode,
            ZCL_ONOFF_CONFIGURATION_BINDED_MODE_LONG,
            ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_OFFON,
        )

        press_switch(device, mode)
        release_switch(device, mode)
        device.step_time(100)
        assert command_pairs(device) == []

        press_switch(device, mode)
        device.step_time(900)
        device.wait_for_cmd_send(1, ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_OFF)
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF
        )
        release_switch(device, mode)
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF
        )

        assert command_pairs(device) == [
            (ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_OFF),
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF),
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF),
        ]


@pytest.mark.parametrize(
    "mode",
    [
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY,
        ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY_NC,
    ],
)
def test_momentary_long_mode_with_scene_sends_scene_then_level(mode: int) -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        prepare_momentary(
            device,
            mode,
            ZCL_ONOFF_CONFIGURATION_BINDED_MODE_LONG,
            ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_ONOFF,
        )
        set_switch_scene(device, 1, True, 11, 4)
        set_switch_scene(device, 1, False, 12, 5)

        press_switch(device, mode)
        release_switch(device, mode)
        device.step_time(100)
        assert command_pairs(device) == []

        press_switch(device, mode)
        device.step_time(900)
        event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF
        )
        release_switch(device, mode)
        device.wait_for_cmd_send(
            1, ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF
        )

        assert event.data == recall(11, 4)
        assert command_pairs(device) == [
            (ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE),
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_MOVE_WITH_ON_OFF),
            (ZCL_CLUSTER_LEVEL_CONTROL, ZCL_CMD_LEVEL_STOP_WITH_ON_OFF),
        ]


def test_toggle_off_scene_replaces_release_only() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;") as proc:
        device = Device(proc)
        device.zcl_switch_mode_set(1, ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_TOGGLE)
        device.zcl_switch_actions_set(
            1, ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_ONOFF
        )
        device.zcl_switch_binding_mode_set(
            1, ZCL_ONOFF_CONFIGURATION_BINDED_MODE_LONG
        )
        set_switch_scene(device, 1, False, 8, 3)

        device.press_button("A0")
        device.wait_for_cmd_send(1, ZCL_CLUSTER_ON_OFF, ZCL_CMD_ONOFF_ON)
        device.clear_events()
        device.release_button("A0")
        event = device.wait_for_cmd_send(
            1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE
        )

        assert event.data == recall(8, 3)
        assert command_pairs(device) == [
            (ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE),
        ]


def test_scene_does_not_block_local_relay() -> None:
    with StubProc(device_config="StubManufacturer;StubDevice;SA0u;RB1;") as proc:
        device = Device(proc)
        device.zcl_switch_mode_set(1, ZCL_ONOFF_CONFIGURATION_SWITCH_TYPE_MOMENTARY)
        device.zcl_switch_actions_set(
            1, ZCL_ONOFF_CONFIGURATION_SWITCH_ACTION_TOGGLE_SIMPLE
        )
        set_switch_scene(device, 1, True, 2, 2)

        device.click_button("A0")
        device.wait_for_cmd_send(1, ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE)

        assert device.zcl_relay_get(2) == "1"
        assert command_pairs(device) == [
            (ZCL_CLUSTER_SCENES, ZCL_CMD_SCENES_RECALL_SCENE),
        ]
