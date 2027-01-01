# Undocumented GPU sensors on Windows

Notes from building NWR GPU Tester: how to read the hot spot, memory temperature, core voltage and connector power that the official libraries leave out or do not explain.

Each finding says how far you can trust it:

- **Confirmed:** read on a real card and compared with GPU-Z on the same PC.
- **Seen:** read on a real card, with nothing to compare it against.
- **Inferred:** it fits the data, but nobody has proven it.
- **Published:** worked out by someone else. The source is named.

Cards used: RTX 5080 (driver 576.80), RTX 4090, RTX 4090 Laptop, RX 7900 XTX. Nothing here was tried on an RTX 5090, an Intel card or a server card.

NVIDIA does not document the calls marked as private and can change them in any driver.

## Quick answers

| You want | Where it is | Trust |
| --- | --- | --- |
| RTX 50 hot spot | Highest valid word in registers `0xAD0A80` to `0xAD0AFC`, read through NVIDIA's own driver as administrator | Confirmed on a 5080 |
| RTX 50 memory temperature | NVAPI thermal sensor 2 | Confirmed on a 5080 |
| RTX 50 GPU temperature | NVAPI thermal sensor **1**, which is the hot spot on older cards | Confirmed on a 5080 |
| RTX 40 hot spot and memory | NVAPI thermal sensors 1 and 7 | Confirmed on a 4090 and a 4090 Laptop |
| RTX 5080 16-pin connector | NVAPI power monitor, rail 218 | Confirmed |
| AMD PCIe link in the slot | ADL sensors 40 and 41, where speed 3 means Gen 4 | Confirmed on a 7900 XTX, one value |

## 1. RTX 50 hot spot without an extra driver

NVAPI and NVML do not return the hot spot on RTX 50 cards. The sensors are still in the chip, and NVIDIA's installed driver will read them for an administrator. No other kernel driver is needed.

**Published:** the sensor registers and the read request come from [nvidia-gpu-sensors](https://github.com/philipl/nvidia-gpu-sensors) (Linux). The Windows packet layout comes from [nvdriver-windows](https://github.com/nvdriver/nvdriver-windows). [igor'sLAB](https://www.igorslab.de/en/blackwell-hotspot-ibhe-estimation-register-findings-download-nvidia-question/) describes the same sensor block. What we add is the two put together in a normal Windows program, and the comparison with GPU-Z on a 5080.

### Steps

1. Open `\\.\NvAdminDevice` with `CreateFileW`. Error 5 means the program is not running as administrator.
2. List the cards with `DeviceIoControl` code `0x08DE0004`. Input and output are 34 32-bit words. Input word 0 is the mode, 1 or 2. Output word 1 is the count and the card ids follow. Bits 8 to 15 of an id are the PCI bus.
3. Send everything else with code `0x08DE0008`, as packets (see below):
   - Create a client: class `0x41`.
   - Create a device under it: class `0x80`. Try device numbers from 0.
   - Create a subdevice under that: class `0x2080`.
   - Send control `0x20800142` and check that it returns the id of the card you want.
4. Read register `0x0`. Continue only if `value >> 20` is between `0x1B0` and `0x1BF` (Blackwell). The 5080 returned `1B3000A1`.
5. Read the 32 words from `0xAD0A80` to `0xAD0AFC` with control `0x20800122` (`NV2080_CTRL_CMD_GPU_EXEC_REG_OPS`), using only `READ_32` entries. The structures are in NVIDIA's [open kernel modules](https://github.com/NVIDIA/open-gpu-kernel-modules).
6. Decode each word, drop the invalid ones, and take the highest.

```cpp
// True when the word holds a temperature.
bool decode(uint32_t w, double& celsius) {
    if (w >> 16 != 0x4000) return false;        // empty is 0, blocked is 0xBADF5040
    unsigned whole = (w >> 8) & 255;
    celsius = (w & 0xFFFF) / 256.0;
    return whole && whole != 255 && celsius <= 130;
}
```

### Packet layout

All fields are 32-bit little-endian unless noted. Each packet is a 12-byte front, a 48-byte header and a body.

| Part | Fields |
| --- | --- |
| Front | card id from step 2, 0, size of header plus body |
| Header | `0x4E564441`, `0x00010002`, size of header plus body, `0x4E562A2A`, packet id, 3 × 0, context 0, 3 × 0 |
| `0x05000003` create client | root, parent, object, class, 64-bit pointer to the returned handle, status, padding |
| `0x0500002A` create object | root, parent, object, class, parameter size, status, then the parameters |
| `0x05000024` control | client, object, command, flags, 64-bit pointer to parameters, size, status |
| `0x0500000C` free | root, parent, object, status |

The last header word comes back as 1 or more when the driver accepted the packet. The body has its own status, where 0 is good. Free the client when you are done.

Working code is in [`src/hotspot.cpp`](src/hotspot.cpp).

### What the 5080 returned

| Registers | Result under load |
| --- | --- |
| `AD0A80` to `AD0A8C` | `BADF5040`, blocked |
| `AD0A90` to `AD0AA4` | 6 temperatures |
| `AD0AA8` to `AD0ABC` | 0, empty |
| `AD0AC0` to `AD0ACC` | `BADF5040`, blocked |
| `AD0AD0` to `AD0AE4` | the same 6 temperatures again |
| `AD0AE8` to `AD0AFC` | 0, empty |

So the 5080 shows 12 valid words but only 6 different readings. The second block looks like a mirror of the first at `+0x40` (**inferred** from matching values).

**Confirmed** against GPU-Z over 13 seconds of steady load: the highest word was between 1.2 °C below and 0.3 °C above GPU-Z, 0.5 °C apart on average. The peaks were 59.5 and 59.9 °C. In the seconds when the load stopped the two differed by up to 8 °C, because they were not read at the same moment.

Take the highest of all words, not one fixed word. `AD0A90` and `AD0AA0` both reached the 59.53 °C peak, but the hottest place can move.

> [!WARNING]
> Only read, and only these addresses. This request can also write registers, and a wrong access could hang the driver or the PC. Save your work before the first try. NWR GPU Tester leaves a marker file during the first three reads, so it does not try again after a crash.

## 2. Thermal sensors in NVAPI

Private call `0x65FE3AAD`, reached through `nvapi_QueryInterface`. **Published:** the layout is known from [LibreHardwareMonitor](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor) and [pynvraw](https://pypi.org/project/pynvraw/).

```cpp
struct Thermal { unsigned version, mask; int reserved[8]; int temp[32]; };   // 168 bytes
t.version = sizeof(Thermal) | (2 << 16);
// Celsius = temp[i] / 256.0
```

Asking for a sensor the card does not have makes the whole call fail. Ask for one bit at a time from bit 0, stop at the first failure, and use the bits that worked as the mask.

| Card | GPU | Hot spot | Memory | Trust |
| --- | --- | --- | --- | --- |
| RTX 50 | 1 | not here, returns 255 or nothing | 2 | Confirmed on a 5080 |
| RTX 40 | 0 | 1 | 7 | Confirmed on a 4090 and a 4090 Laptop |
| RTX 30 and older | 0 | 1 | 9, sometimes 8 | Published, not tried by us |

- **255 means "no reading".** On the 5080 sensors 0 and 3 to 18 all returned 255.00.
- **Do not show sensor 1 as the hot spot on RTX 50.** It is the normal GPU temperature there: 48.91 while NVML said 49.
- **One open difference:** in a full load screenshot of the 4090, sensor 1 gave 93 °C while GPU-Z showed 87.5 °C. In two lighter moments, one on the 4090 and one on the 4090 Laptop, the two agreed within 1 °C. We do not know whether that was timing.

### When the GPU temperature is stuck

On the 4090, NVML stayed at 45 °C while GPU-Z showed 52 to 75 °C. Thermal sensor 0 kept working. NVIDIA had a [known bug like this](https://www.neowin.net/news/nvidia-shares-hotfix-driver-for-windows-sleep-temperature-bug-modern-standby-black-screen/) in driver 576.02, fixed in 576.15. We did not record the driver version, so it may not be the same bug.

If you stop a test at a temperature limit, compare NVML with the private sensor. A stuck reading never reaches the limit.

## 3. Connector and slot power in NVAPI

Private calls `0xC12EB19E` (which channels exist) and `0xF40238EF` (their values). **Published:** layouts and most rail names are in pynvraw.

| | Info, 3240 bytes, version 3 | Status, 1436 bytes, version 1 |
| --- | --- | --- |
| Channel mask | byte 16 | byte 4, copy it from Info |
| First channel | byte 40 | byte 28 |
| Channel size | 60 bytes | 44 bytes |
| Useful fields | type at +12, rail at +16 | average mW at +0, current mA at +12, voltage µV at +16 |

Types 6 and 8 are real sensors. Type 1 is a sum of other channels.

Rails that matter for the 12 V inputs:

| Rail | Meaning | Trust |
| --- | --- | --- |
| 245 | Board total | Published, confirmed on a 5080 |
| 255 | PCIe slot 12 V | Published, confirmed on a 5080 |
| 250, 251, 228 to 231 | 8-pin connectors | Published, not tried by us |
| 252, 253 | 6-pin connectors | Published, not tried by us |
| **218** | **16-pin connector on an RTX 5080** | **Confirmed, not in the pynvraw list** |

Two saved 5080 reports show why rail 218 is the plug. Slot plus 218 gives the board total to the milliwatt:

| Slot, 255 | Plug, 218 | Sum | Board, 245 |
| --- | --- | --- | --- |
| 4,249 mW | 282,993 mW | 287,242 mW | 287,242 mW |
| 4,229 mW | 272,174 mW | 276,403 mW | 276,403 mW |

It also followed GPU-Z's "16-Pin Power" in 87 readings taken in the same seconds, with a typical difference of 0.6 W.

### Finding the plug when the rail number is new

On the RTX 4090 the plug also has a number outside the known list. We did not record which one. This rule found it. At idle it gave 35 W at 12.28 V, which fits a board total of 39 W with 5 W from the slot. We have no GPU-Z reading from the same moment.

1. Take every channel with an unknown rail, 10.5 to 13.8 V and more than 1 W.
2. Keep the one (or the pair) where slot plus plug equals the board total, within 2.5 W or 4 %.
3. Accept it after the same answer four times in a row.

### Laptops

A laptop has no plug and no 12 V input. On the 4090 Laptop, GPU-Z's "16-Pin" rows showed 18.9 W at 20.2 V. That is most likely the laptop's own supply (**inferred**), so a filter that expects 12 V hides it. We take the largest unknown rail between 8 and 30 V. It matched GPU-Z.

## 4. Other private NVAPI calls

**Published** by LibreHardwareMonitor and pynvraw, except where noted.

| Call | Gives | Notes |
| --- | --- | --- |
| `0x465F9BCF` | Core voltage | 76 bytes, version 1, µV at byte 40. Confirmed on a 4090, a 4090 Laptop and a 5080. |
| `0x3D358A0C` | PerfCap reason | 1360 bytes, version 1, bits at byte 16. 1 = power, 2 = temperature, 4 = voltage (VRel), 16 = idle. We saw 1, 4 and 16 match GPU-Z. Bit 8 is VOp by GPU-Z's naming, not seen by us. |
| `0x35AED5E8` | Fans | 1704 bytes, version 1, RPM and percent for each fan. Seen on a 5080. |
| `0x57F7CAAC` | Memory type | The 5080 (GDDR7) returns 16. Seen. |

NVML has no voltage reason. If you fall back to it for PerfCap, say so, because a voltage limit will look like "nothing".

**Memory clock:** NVML reports a multiple of the clock that GPU-Z shows. Divide by 8 on the 4090 (GDDR6X) and the 5080 (GDDR7). On the 5080, 14,801 becomes 1,850 MHz, the same as GPU-Z.

**Documented but easy to miss:** `nvmlDeviceGetFieldValues` has PCIe error counters on GeForce cards: fields 94, 95, 169 and 173 to 183. Field 183 takes the lane number as its scope. On a 5080 with a poor riser, replays rose under load. Leave field 169 (recoveries) out of an error total, because it also counts normal speed changes.

## 5. AMD, through ADL

`ADL2_New_QueryPMLogData_Get` returns a numbered list. AMD's [`adl_defines.h`](https://github.com/GPUOpen-LibrariesAndSDKs/display-library/blob/master/include/adl_defines.h) names the numbers but not what the values mean.

- **PCIe link, sensors 40 and 41.** On an RX 7900 XTX they read 3 and 4 while GPU-Z showed x4 4.0. So the speed counts from zero and the lanes are a plain number. **Confirmed** for that one value. The other speeds are **inferred**.
- **Windows reports the wrong link.** The card has its own PCIe switch, so the GPU's Windows device says Gen 4 x16 even when the slot runs at x4. The switch and the motherboard port returned error 37 (no such value) on this PC. Use sensors 40 and 41.
- **Throttle percentages, sensors 52 to 57, are not zero at rest.** Sensor 52 (GPU temperature) read 11 to 13 on a card at 37 °C. Do not treat "above 0" as throttling. We ignore anything below 25, and ignore the temperature ones unless the card is really hot. Those limits are our choice, not AMD's.
- **Board power is sensor 73.** Sensor 23 is only the chip, on cards that lack 73.
- **Not available:** slot and connector power, and PCIe error counters. AMD's list has no entries for them.

## Help fill the gaps

These are still unknown:

- the rail number of the 16-pin connector on RTX 4090 and other RTX 40 and 50 cards
- which hot spot words are valid on an RTX 5090, 5070 or 5060
- AMD speed values other than 3
- anything on Intel Arc and server cards

In NWR GPU Tester, choose **Help > Save sensor report** while a test runs, and attach the file to an issue. Add what GPU-Z shows at the same moment. The report lists card names and raw sensor values, and no serial numbers.

## Credits

- [nvidia-gpu-sensors](https://github.com/philipl/nvidia-gpu-sensors), Philip Langdale, MIT
- [nvdriver-windows](https://github.com/nvdriver/nvdriver-windows), morebrackets, with portions by QuixiAI / Eric Hartford, MIT
- [LibreHardwareMonitor](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor), MPL 2.0
- [pynvraw](https://pypi.org/project/pynvraw/), Vasily, MIT
- [igor'sLAB](https://www.igorslab.de/en/blackwell-hotspot-ibhe-estimation-register-findings-download-nvidia-question/), article on the Blackwell hot spot

License texts are in [THIRD-PARTY.txt](THIRD-PARTY.txt).
