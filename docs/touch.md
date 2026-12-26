# Coral touch controller

Android's input stack identifies an `fts` device. The physical X axis runs from 0 to 1439 and the Y axis from 0 to 3039. Google's [Coral FTS module](https://android.googlesource.com/kernel/msm-modules/fts_touch/+/48d36bbf61fcdc6addb02df2f625554c66dbfa11/) selects the panel timings when available. The controller is an ST FTM5 on SPI. The smaller Pixel 4's [Flame touch port](https://github.com/NWylynko/ios-flame/blob/745c4341af86089efb0df851fa8a27fb8face624/xnu/patches/0085-flame-fts-touch.patch) and its [hardware gating correction](https://github.com/NWylynko/ios-flame/blob/745c4341af86089efb0df851fa8a27fb8face624/xnu/patches/0086-flame-cpufreq.patch) informed the register selection. The Mi 9 connects its ST controller over I²C.

## Passive survey

Start with the [Mac lab and Docker VM](direct.md), then build the survey and run it against a simulated board.

```sh
bash lab/linux.sh qemu
python3 tests/test_map.py -v
bash lab/arm64.sh touch
python3 tools/bootimg.py --kind touch
python3 tools/bootimg.py --kind touch --check
bash lab/board-vm.sh touch
```

The [survey](../loader/touch.c) contains no XNU and sends no commands to the controller. It reads GCC clocks, TLMM pin settings and RPMh metadata only after checking the matching live tree. The [database lookup](../drivers/coral_vrm.h) requires a bounded range inside the XBL/AOP reservation and distinct VRM records named ldoa14 and ldoa17. The probe writes its own RAM and the splash buffer, then requests a system reset after 30 seconds.

The screen uses hexadecimal. The clock vote masks the selected wrapper and SE4 bits. Branches are three bytes for master AHB, slave AHB and SE4. Bit 7 indicates a reported halt, bit 1 hardware clock gating, bit 0 enable. For SPI pins 51–54 and control pins 122/126/127/128 the bytes run left to right. Bits 0–3 are mux function, 4 input level, 5 output latch and 6 output enable. The control pins carry IRQ, AP/SLPI switch, reset and display rate respectively. The source word is DFS level zero when DFS is selected and the RCG configuration otherwise.

The [Linux GCC driver](https://github.com/torvalds/linux/blob/v6.12/drivers/clk/qcom/gcc-sm8150.c), [Pixel pin controller](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/pinctrl/qcom/pinctrl-sm8150.c) and [command database layout](https://github.com/torvalds/linux/blob/v6.12/drivers/soc/qcom/cmd-db.c) provide independent checks. QEMU uses [invented register values](../tests/touch.inc). Its model rejects unexpected reads, all writes and any access to SE4. A good result establishes a map and two supply addresses only. It says nothing about chip presence, power delivery or working touch.

### Physical readings · run 16

The [phone photo](photos/touch-map-16.png) shows these values, read once after ABL. The pin words are snapshots of the inherited configuration. No clock, regulator, GPIO or SE4 registers were written.

| Display | Hex | Interpretation |
| --- | --- | --- |
| CLOCK VOTE | 000003C0 | Wrapper branches requested, bit 14 for SE4 clear |
| BRANCHES | 00008280 | Slave AHB hardware gated, SE4 halted |
| DFS / SOURCE | 00000021 / 00000001 | DFS enabled, level zero selects the reference clock |
| SPI PINS | 00000010 | All four GPIOs in function zero |
| CONTROL | 10000000 | IRQ high, all four output drivers disabled |
| RSC ID / SLOTS | 00010700 / 800C8104 | v1 layout, DRV2 has eight slots with room for 16 commands each |
| IDLE | 00000001 | TCS0 idle at this sample. Enabling a supply still requires checking for existing users and requests. |
| DB BASE / BYTES | 85F20000 / 00001148 | Within XBL/AOP, much smaller than the simulated database region |
| L14 / L17 | 00042100 / 00041300 | Actual VRM addresses for digital and analog supplies, respectively |
| DB CHECK | 00000000 | Header and both lookups valid |

The addresses differ from the simulated ones. A later active probe must recheck both live resources and clock state before using them.
