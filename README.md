# NWR GPU Tester

A GPU stress test for Windows with live sensor readings. It loads the graphics card, watches temperatures, power and clocks, and checks the card for errors while it runs.

It works with consumer cards and with server GPUs that have no display output.

![NWR GPU Tester](screenshot.jpeg)

## Features

- **Two buttons:** Stress GPU and Stress memory. You can run both together.
- **3D scene:** hair and grass that push the card toward its power limit. Sizes from 320 × 240 to 8K, or your own.
- **Error checks:** every 3D frame under load is drawn twice and compared, and wrong pixels are counted. The memory test fills the free GPU memory with patterns and checks them.
- **Live readings:**
  - temperatures for GPU, hot spot and memory
  - clocks, load, memory use and core voltage
  - fan speeds
  - TDP %, board power, and watts and volts for the PCIe slot and each power connector
  - PCIe link and PCIe errors
  - PerfCap reason
- **Automatic stop:** at a temperature limit for GPU, hot spot or memory, or after a set time.
- **Presets:** save your own, and pick one as the default.
- **Results:** export a test result as JPEG, and write the readings to a plain text log.
- **Portable:** one `.exe`. It installs nothing and adds no driver of its own.

The scene follows the card. The background turns from blue to orange to dark red, the grass dries out, and the GPU and memory chips change their faces as they heat up. Above 90 °C on the hot spot the picture shakes, and fire starts at 95 °C.

## Requirements

- Windows 10 or 11, 64-bit
- An NVIDIA, AMD or Intel graphics card with the normal driver from its maker

## How to use

1. Download the zip and extract it to a folder you can write to, not Program Files.
2. Open `NWR-GPU-Tester.exe`. The program is not signed, so Windows may show a warning. Choose **More info**, then **Run anyway**.
3. Pick a preset or a 3D size, and set your temperature limits.
4. Press **Stress GPU**, **Stress memory**, or both. Keep the 3D window open.

On GeForce RTX 50 cards, right-click the program and choose **Run as administrator** to see the hot spot.

Settings are saved in `nwrgputester.ini` beside the program.

> [!WARNING]
> A stress test makes the card draw a lot of power and get hot. Watch the first run, set temperature limits, and use a power supply that is strong enough. Use it at your own risk.

## Stress methods

Pick one in the **Settings** menu.

| Method | What it does |
| --- | --- |
| 3D scene only | The default. Larger sizes and more hair work the card harder. |
| Automatic | Tries every load for a few seconds and keeps the one that draws the most watts. |
| Hash | Integer math with random memory reads. |
| Floating point (FP32) | Single precision math. |
| Integer and floating point | Both kinds of math together. |
| Math and memory mix | Math combined with memory reads. |
| Double precision (FP64) | Double precision math, on cards that support it. |
| Memory bandwidth | Moves as much data as possible. |

## What each card reports

The program shows only what the card and its driver give. Anything else says "Not reported".

- **NVIDIA:** the most complete readings. PCIe errors are NVIDIA only.
- **AMD:** TDP % and the separate slot and connector readings are not available.
- **Laptops:** most do not report their fans.

Tried on an RTX 4090, an RTX 4090 laptop, an RTX 5080 and an RX 7900 XTX.

If a reading is wrong or missing, choose **Help > Save sensor report** and attach the file to an issue.

How the undocumented readings work, and what was checked on real cards, is in [SENSORS.md](SENSORS.md).

## Build from source

The program is C++17 and is built on Linux with mingw-w64. On Debian or Ubuntu:

```sh
sudo apt install g++-mingw-w64-x86-64 opencl-headers
./build.sh
```

This makes `NWR-GPU-Tester.exe`. The compiled shaders are included. To rebuild them after changing `src/scene.hlsl`, put `d3dcompiler_47.dll` in `tools/`, install Wine, and run `./build.sh shaders` first.

## Credits

Parts and research by others are listed with their licenses in [THIRD-PARTY.txt](THIRD-PARTY.txt).
