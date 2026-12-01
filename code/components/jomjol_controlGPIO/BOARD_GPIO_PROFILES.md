# Board GPIO profiles

The GPIO manager must not expose every pin supported by an ESP SoC. A pin is
available to a user only when the selected complete board profile lists it
and declares the capabilities that the requested mode needs.

## Policy

- At most four user-configurable GPIO channels may be active at one time.
- The board profile is the source of truth for the pins that may be exposed.
- Camera, SD-card, flash/PSRAM, UART, boot-strapping, status-LED and other
  board-owned pins are reserved.
- Board-owned functions (for example the AI-Thinker flash LED) are not user
  channels and are not exposed through the generic GPIO endpoint.
- Unknown or unaudited boards fail closed: no user GPIO pin is enabled.
- A SoC-valid pin is not automatically a board-safe pin.
- PWM and other peripheral modes must not be enabled until both the board
  profile and the GPIO driver backend implement and validate them.

## Current profiles

### AI-Thinker ESP32-CAM

The current build selects BOARD_ESP32CAM_AITHINKER and defines
__SD_USE_ONE_LINE_MODE__.

The user GPIO whitelist is deliberately empty. GPIO13 (SD DAT3) is not part
of the active 1-bit data bus, but main.cpp explicitly configures a pull-up on
GPIO_SDCARD_D3. It therefore remains part of the SD-card electrical
configuration and is not exposed as a safe general-purpose pin until that
interaction is validated on hardware.

GPIO0, GPIO1, GPIO3, GPIO4, GPIO12 and all camera/SD/flash/memory pins are not
general-purpose user pins. In particular:
- GPIO0 is the camera XCLK and a boot-strapping pin.
- GPIO1/GPIO3 are UART0 TX/RX.
- GPIO4 is the board flash LED.
- GPIO12 is a boot-strapping pin.
- GPIO2, GPIO14 and GPIO15 belong to the active 1-bit SDMMC interface.
- Camera, flash/PSRAM and board status LED pins remain reserved.

## Adding another board (including ESP32-S3)

A new board must have its own profile. Before adding any user pin, audit the
complete module and carrier-board schematics, including camera wiring,
SD-card wiring, flash/PSRAM package and module variant, USB/JTAG, UART,
strapping pins, status LEDs, and any external peripherals.

ESP32-S3 SoC GPIO availability alone is not sufficient. For example, GPIO0,
GPIO3, GPIO45 and GPIO46 are strapping pins; GPIO19/GPIO20 may be used by
USB Serial/JTAG; GPIO26-GPIO32 are commonly used by flash/PSRAM, and GPIO33-
GPIO37 may be used by octal flash/PSRAM depending on the module. The exact
reserved set depends on the selected ESP32-S3 module and board.

Until a specific ESP32-S3 board has been audited, its profile must expose no
user GPIOs. Do not copy the AI-Thinker pin list or create a generic ESP32-S3
allow-list.

## GPIO capability endpoint

The authenticated existing `GET /GPIO` endpoint also supports
`GET /GPIO?capabilities=1`. This read-only request returns JSON with the
active profile name, the maximum channel count, and each whitelisted pin with
its capability bitmask:

```json
{
  "profile": "board profile name",
  "maxChannels": 4,
  "pins": [
    { "gpio": 25, "capabilities": 19 }
  ]
}
```

Capability bits are defined in `board_gpio_profile.h`: input=1, output=2,
pull-up=4, pull-down=8, interrupt=16, PWM=32. The firmware remains the
authoritative validator; hiding or disabling a browser control is not a
security boundary.

The configuration page now creates its GPIO channel controls from the profile
response, and the parameter parser registers GPIO0-GPIO48. Only pins returned
by the active profile are serialized from the browser. The firmware parser
still independently validates every configured pin and accepts no more than
four user channels.

The supplied test configuration contains mappings for AI-Thinker ESP32-CAM,
WROVER-KIT, Freenove ESP32-S3-CAM, and ESP32-S3-ETH V1/V2. These mappings are
useful evidence of existing board resource assignments, but do not by
themselves prove that any unused pin is safe for general-purpose use. The
Freenove mapping assigns GPIO2 to the generic handler and also to the status
LED, and GPIO48 to the generic handler and flash LED; both are therefore
reserved. The ETH V1/V2 mappings assign GPIO33-GPIO36 to the generic handler,
but the exact module flash/PSRAM variant and full carrier wiring still need
verification. Consequently these supplied S3 profiles currently fail closed
with an empty user-pin whitelist.

**Build integration still needs verification:** the checked-in
`code/include/defines.h` currently contains board branches for
`BOARD_WROVER_KIT`, `BOARD_M5STACK_PSRAM`, and
`BOARD_ESP32CAM_AITHINKER`, but not the supplied Freenove or S3-ETH board
branches. The S3 profile additions must not be considered build-ready until
the selected S3 board definitions and build environments are integrated and
compiled. The supplied WROVER config uses the name
`BOARD_WROVER_KIT_ESP32`, whereas the current checked-in definitions use
`BOARD_WROVER_KIT`; this naming difference also needs reconciliation.
