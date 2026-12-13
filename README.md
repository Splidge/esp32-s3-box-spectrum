# ESP32-S3-BOX-3 spectrum analyzer

Turns an Espressif ESP32-S3-BOX-3 into a standalone 2.4 GHz spectrum analyzer,
with a live trace and scrolling waterfall on its own touchscreen. No PC needed.

![Live view of the 2.4 GHz band](docs/live.png)

| Menu | Adjusting a setting |
| --- | --- |
| ![Menu](docs/menu.png) | ![Adjusting the channel](docs/adjust.png) |

Uses the Wi-Fi radio as a receiver, with an 80, 40 or 16 MHz span.

## Controls

- **Drag** left or right anywhere: scroll the frequency.
- **Tap** anywhere: menu. Tap a tile, then the left or right end of the bar for
  minus / plus (hold to repeat). Tap the middle or the picture when done.
- **Red circle**: pause, or leave a menu.

Settings are saved two seconds after the last change. Gain and floor go to
automatic below their lowest value (gain 10, floor -20 dB).

## How it works

- Core 0 captures 15 x 1024-point FFTs per 205 us snapshot; core 1 draws.
- Trace: cyan = mean, orange = peak since the last frame. The waterfall shows peaks.
- Levels are relative dB, not dBm. The receive filter is about 69 MHz wide, so
  the outer edges of channels 1 and 13 read low. In the 40 and 16 MHz spans strong
  signals just outside the edges can fold back in. The five centre bins are filled in. Snapshots have gaps between them.
- Nothing is transmitted on purpose, but Espressif's PHY calibration can emit
  brief tones at startup and in the background.

## Build and flash

You need Docker and [esptool](https://github.com/espressif/esptool). Flashing
replaces whatever is on the box, so back that up first if you want it.

```sh
git clone https://github.com/Splidge/esp32-s3-box-spectrum
cd esp32-s3-box-spectrum
git submodule update --init third_party/esp-sdr
git -C third_party/esp-sdr submodule update --init components/esp-dsp
docker build -t esp-sdr-idf:25fe69f docker
docker run --rm -v "${PWD}:/project" esp-sdr-idf:25fe69f idf.py build
cd build
esptool --chip esp32s3 -p PORT write-flash "@flash_args"
```

The first Docker build downloads several GB. On Windows, `./build.ps1` does both
Docker steps. `python tools/box.py PORT --shot screen.png` saves a screenshot over
USB (needs pyserial and Pillow).

Only the BOX-3 is supported. The original BOX and BOX-Lite use different pins.

`tests/run.ps1` checks the touch logic and drawing on the PC.

The ESP-IDF commit in `docker/Dockerfile` must match ESP-SDR's pin.

## Licence and credits

GPL-3.0-or-later. The receiver derives from
[ESP-SDR](https://github.com/ESPARGOS/esp-sdr) by the ESPARGOS project, which worked
out how to get raw samples from Espressif's Wi-Fi radios. Display setup follows
Espressif's esp-box-3 board support package (Apache-2.0).
