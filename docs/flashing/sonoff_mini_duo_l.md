# How to Flash SONOFF MINI DUO-L

**Flashing custom firmware on MINI DUO-L is irreversible**

Device uses cryptographic protection and so stock firmware cannot be dumped and restored. Proceed with caution.

### What You'll Need

- A J-Link programmer (JLink v9 confirmed to work)
- A soldering iron
- Some spare jumper wires

Optional, but preffered if you plan to flash a lot of devices:
- [3d-print pogopin holder](https://www.thingiverse.com/thing:7444912)



### Step 1: Disassemble the Device


Unplug the device from the mains. **Never attempt to disassemble it while it is plugged in!**

Pop-open the device body:

Click on the areas marked with blue circles and pull in the direction indicated by the arrow  
![MINI DUO-L disassembly1](/docs/.images/sonoff_miniduol_open1.jpeg)
![MINI DUO-L disassembly2](/docs/.images/sonoff_miniduol_open2.jpeg)

You should be able to extract the device itself:


![MINI DUO-L inside](/docs/.images/sonoff_miniduol_inside.jpeg)

### Step 2: Attach pogopin holder

Attach ground to L-in terminal, and that attach pogopin holder as on photo:


![MINI DUO-L with pogo 1](/docs/.images/sonoff_miniduol_pogo1.jpeg)
![MINI DUO-L with pogo 2](/docs/.images/sonoff_miniduol_pogo2.jpeg)

Make sure that you line up it correctly, two pins should touch TCK and TMS pads.

#### Solder wires (if you do not use pogoping holder)

You'll need to solder 3 wires, to the pads as shown on photo:

![MINI DUO-L side](/docs/.images/sonoff_miniduol_side.jpeg)

![MINI DUO-L bottom](/docs/.images/sonoff_miniduol_bottom.jpeg)

#### Connect wires to J-Link programmer:

Finally, attach the wires to your J-Link programmer.
Connect:
- L-in to ground
- 3.3v device pin to 3.3v source
- TCK to SWCLK
- TMS to SWDIO 


### Step 3: Flash the Firmware

Download both the bootloader and firmware for your device from [bin/](https://github.com/romasku/tuya-zigbee-switch/raw/refs/heads/main/bin). You'll need the `efr32mg22_bootloader_sonoff_zbminil2.s37` (yes, it's same for mini duo-l) and the `.s37` file with router/end_device firmware.

#### Using Commander Software

There are different software options that you can use for flashing, but one of the easiest options is to use Simplicity Commander from Silicon Labs. Download Commander from [this page](https://www.silabs.com/software-and-tools/simplicity-studio/simplicity-commander?tab=getting-started).

Plug the J-Link into your PC, then open Commander and select your flasher. It may be named as some random set of numbers, that's ok.

![commander select device](/docs/.images/commander_select_kit.png)

**Check the connection:**

Open the device info page to verify that the connection is good:

![commander device info](/docs/.images/commander_device_info.png)

**Unlock the chip:**

For some reason, GUI commander doesn't work well for me on Linux, so I was able to unlock via CLI only:
```
commander device --device efr32mg22 unlock
```

But in general, you should be able to click "Remove protection" button on "Flash" tab.

![commander erase](/docs/.images/commander_erase.png)

**Flash the bootloader and firmware:**

Now you'll need to flash both the bootloader and firmware separately.

1. Press "Browse":

   ![commander ](/docs/.images/commander_browse.png)

2. Select the bootloader file (`efr32mg22_bootloader_sonoff_zbminil2.s37`).  
  Screenshot is just illustration, please use zbminil2 file:

   ![commander ](/docs/.images/commander_select_bootloader.png)

3. Press "Flash" and wait until the process finishes:

   ![commander ](/docs/.images/commander_flash.png)

4. Now select your device-specific firmware file (`bin/*/MODULE_SONOFF_MINI_DUO_L/*.s37`) and press "Flash" again.  
  Screenshot is just illustration, please use mini duo l file. Wait until the process finishes:

   ![commander ](/docs/.images/commander_select_firmware.png)

If done correctly, the onboard LED will start flashing automatically. You can try joining the device to a Zigbee network to verify that it connects properly. Once confirmed, disconnect everything, unsolder the wires, and reassemble the case.
