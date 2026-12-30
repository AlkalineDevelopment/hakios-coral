# Pixel 4 XL CPU cooling

Target hardware is `coral`, Android build TP1A.221005.002.B2, kernel `4.14.276-g6ef255005cea`. The port targets iOS 27.2.1 (24B156). [Run 100](hardware.md#2026-12-28--run-100--lmh-on-the-pixel) confirmed firmware setup and interrupts for the CPU 4–7 controller on the Pixel. CPU isolation and emergency shutdown remain host-tested.

## What happens at each temperature

These rules use different sensors. The hottest of all 28 TSENS channels is a display statistic. It does not select a global clock level. The former local 80 °C reset and 65/72/76 °C clock steps have been removed.

| Measurement | Pixel policy | XNU action |
| --- | --- | --- |
| CPU controller, 60 °C | Arm the hardware thermal loop | Configure both LMH domains through firmware |
| CPU controller, 85 °C high and 84.5 °C low | Firmware manages the limit | Handle limit interrupts and follow the available frequency reported by the controller |
| CPU HAL input, 95 °C | Report severe status | Record the physical CPU mask. This severity alone sets no fixed MHz limit |
| PoP memory B3, 95 °C | Step down on rising temperature, step back on a falling trend below the trip | Send the tightest CPU 4–7 ceiling to LMH. The final frequency state stops short of CPU isolation |
| Individual CPU sensor, 110 °C | Maximum cooling state, clear at or below 100 °C | Remove the physical CPU from XNU's recommended set until all its tripped sensors clear |
| HAL CPU or GPU input, 125 °C | Shutdown | Request PSCI power off |
| Skin, 56 °C or cell, 60 °C | HAL shutdown | Request PSCI power off |

Google's [SM8150 thermal zones](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-thermal.dtsi#825) specify 85 °C with 25 °C hysteresis. The [LMH driver](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/qcom/msm_lmh_dcvs.c#296) supplies a synthetic 75 °C to the [trip calculation](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/of-thermal.c#553). The resulting arm point is 60 °C. The lower control threshold is 500 millidegrees below the high point. Firmware chooses the intervening frequencies.

The [CPU cooling maps](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-thermal.dtsi#921) select [scheduler isolation](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/cpu_cooling.c#689) with independent [step-wise hysteresis](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/step_wise.c#163). XNU's recommendation mask still allows bound threads, interrupts and scheduler overrides. If every core trips, the last available CPU stays recommended under [Google's isolation rule](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/kernel/sched/core.c#6068). If firmware returns from SYSTEM_OFF, the [PSCI fallback](../patches/0038-coral-thermal-off.patch) requests a restart.

The [Coral HAL](https://android.googlesource.com/device/google/coral/+/refs/tags/android-13.0.0_r12/thermal_info_config_coral.json) covers the first sensor of each CPU plus GPU inputs A15 and B11. [Android's framework](https://android.googlesource.com/platform/frameworks/base/+/refs/tags/android-13.0.0_r12/services/core/java/com/android/server/power/ThermalManagerService.java#267) requests shutdown at the shutdown severity. For skin, this comes before the separate 58 °C thermal-engine shutdown and the [60 °C kernel trip](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-coral-thermal.dtsi#14).

## CPU mapping and requests

| Physical CPUs | XNU logical IDs | TSENS0 | LMH | Android policy and observed range |
| --- | --- | --- | --- | --- |
| 0, 1, 2, 3 | 7, 6, 5, 4 | A1–A4 | 0 | policy0, 576–1,785.6 MHz |
| 4, 5, 6 | 3, 2, 1 | A7–A9 and A11–A13 | 1 | policy4, 710.4–2,419.2 MHz |
| 7 | 0 | A10 and A14 | 1 | policy7, 825.6–2,841.6 MHz |

The first policy has hardware rows down to 300 MHz. The 576 MHz floor was observed on this Android installation and can be overridden by cooling. [Google's initialization](https://android.googlesource.com/device/google/coral/+/refs/tags/android-13.0.0_r12/init.hardware.rc#97) sets a 500 µs upward and 20 ms downward rate limit for all three policies. The [frequency selector](../drivers/coral_clock_control.h) takes 1.25 times the busiest core's utilization times the policy maximum, rounds up to a supported row and honors the tightest cooling ceiling immediately. The [stock formula](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/kernel/sched/cpufreq_schedutil.c#282) uses Linux scheduler data. The [XNU worker](../drivers/coral_governor.h) uses measured idle-time deltas over up to 40 samples. Its timing, task boosts and utilization estimates differ from Android's. This is a request policy, not a guarantee of delivered MHz.

The [skin and charging thresholds](boot-performance.md#cpu-skin-and-charging) come from the normal-mode engine. The port implements the published set points, clear points, sampling periods and CPU ceilings. The proprietary controller's dynamics are unverified. The wired path applies the [battery temperature table](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-floral-battery.dtsi#154), the [initial voltage-tier calculation](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/power/supply/google/google_bms.c#423) and this handset's 3,712 mAh design capacity. At a stop vote the driver clears and verifies only [charging enable](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/power/supply/google/sm8150_bms.c#887). It never increases charge current or resumes charging in XNU. Android's aging, taper, charge-voltage and wireless controllers and GPU clock policy are outside this port.

Besides the clocks:

- **An app that opens** gets Google's launch boost: processors, GPU and RAM go up before the load shows.
- **The cache that all eight cores share** has a [clock of its own](../drivers/coral_l3.h), set by the device tree's table for each core speed.
- **Which core gets a thread** follows what the thread is for. What someone waits for is at home on the fast cores, background work on the small ones. The [limits for the skin](boot-performance.md#cpu-skin-and-charging) slow only the largest core, so it is the first choice only while it is worth it. Both are on the page about [smoothness](smoothness.md#what-helped).

## LMH bring-up

1. The [loader](../loader/layout.c) checks both controller addresses, the PDC and GIC route, physical CPU links, trips, cooling maps, ISENS supplies and the existing sensor paths. The kernel checks all eight CPU joins and 55 clock rows. The unguarded storage-only diagnostic does not opt in.
2. The [firmware transport](../drivers/coral_lmh_smc.h) verifies the 64-bit calling convention and service availability. It sends the [thermal parameters](../drivers/coral_lmh.h) in ARM, HIGH, LOW order per cluster with a physically contiguous mailbox, following [Qualcomm's SCM interface](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/soc/qcom/scm.c#617). Coral omits the legacy profile switch.
3. The [active RPMh path](../drivers/coral_power.h) resolves the two ISENS reference supplies from the boot command database. [Google's reference setup](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/qcom/msm_lmh_dcvs.c#559) requests L12 at 1.8 V and L5 at 0.88 V, both at a 20 mA load. The fixed requests target measurement references only. CPU voltage control remains in firmware.
4. The [interrupt handler](../drivers/coral_lmh_irq.h) masks the asserted line. SPI 32 and 33 route to GIC IDs 64 and 65 through [the PDC](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/irqchip/qcom/pdc.c#255). The worker reads the low ten bits at OSM offset 0x704 in 19.2 MHz units. It [polls for recovery](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/qcom/msm_lmh_dcvs.c#208) every 10 ms, then acknowledges the controller and unmasks the line. The second controller must cover CPU 7's maximum.
5. The first stage requires a healthy supervisor before handing off to iOS. The [stock memory-temperature vote](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/qcom/msm_lmh_dcvs.c#378) is sent only on a change. The port releases only a vote it previously installed. A failed request prevents further boosts. The separate stale-input guard and service watchdog remain enabled. Full startup has no elapsed-time restart.

## Failed readings

[Run 109](photos/gpu-109.jpg) showed 28 of 28 sensors and `LMH OK`. Only host tests have exercised the failure paths. One failed reading neither slows nor restarts the phone. The driver waits, looks again and acts only if that also fails. The last valid ceilings stay in force during the wait. LMH, CPU isolation and the shutdown temperatures never wait.

| Input | Second look | After two failures |
| --- | --- | --- |
| CPU, GPU and memory TSENS in the [governor](../drivers/coral_governor.h) | The next 10 ms poll. An LMH interrupt in between does not count | Lowest clocks until a complete poll |
| All 28 TSENS in the [sampler](../drivers/coral_sensor_poll.h) | 20 ms after the three quick reads | Lowest clocks until the next second |
| [Skin ADC](../drivers/coral_skin.h), including a busy converter | 20 ms. A borrowed selector goes back first. No request starts over a running conversion | Same |
| Battery gauge | 20 ms, with the shared bus lock released | Same, for up to two seconds. The battery service is withdrawn |
| [Charger](../drivers/coral_skin_adc.h) limit | 10 ms, starting with a new read | Restart, as before |

These remain final on the first occurrence: an implausible skin or battery temperature, a changed ADC owner, a gauge pin or clock vote that could not be put back, and missing mappings. A TSENS input that reports a valid but implausible value gets no second look.

The limit of six seconds without a healthy sample is unchanged. With a battery reading every two seconds, about two later samples can still save the boot. Before a guard restart the terminal report shows the first failed input for two seconds, for example `GUARD BAT E12 D6`, `GUARD SKIN E4`, `GUARD FCC E2`, `GUARD TSENS 27/28`, `GUARD NO GOVERNOR` or `GUARD NO SAMPLES`. The codes match the live rows. A separate timer performs the restart even if drawing never returns. If the panel is not available, the restart follows at once.

## Verification

Run `python3 -B tests/test_map.py -v` with the Coral lab inputs. The tests use the factory overlay with the two memory banks previously observed on the Pixel. They cover [SCM message layout and failure injection](../tests/lmh.c), [clock and charging boundaries](../tests/osm.c), [RPMh completion and quarantine](../tests/lmh_power.c) and [the worker with simulated hardware](../tests/governor.c). `python3 -B tests/test_sensors.py -v` needs no lab inputs. It drops every single skin and charger transfer in turn, and covers [passing, repeated and permanent failures](../tests/sensors.c) of each input and the restart path. [Package verification](dsu.md#performance-profile) checks the host-built stage, kernel, loader and boot image.

Run 100 showed [all 28 inputs and LMH OK](photos/ufs-lmh-100.png), continued past the earlier 80 °C cutoff, and showed [204 interrupts on controller 1](photos/ufs-lmh-irq-100.png) by 297 seconds. The highest displayed temperature was 84.9 °C on A8. The observer samples more slowly than the governor. The interrupt count alone cannot establish the cause of each event or the clock speed the cores reached under a constraint.

The subsequent [sensor and limit counters](dsu.md#native-trace-on-the-bar) retain short restrictions between screen updates. The remaining tests are to compare those readings with IRQ delivery under ordinary load and to check whether missing sensor inputs explain any of the observed clock reductions.

| LMH status | Interpretation |
| --- | --- |
| 0 / 1 | Pending / configured. The guard separately checks worker liveness |
| 2–5 | Board gate, physical buffer, SCM convention, service availability |
| 6–8 / 9–11 | ARM, HIGH or LOW failed on controller 0 / controller 1 |
| 12–14 | CPU identity, frequency table or thread startup |
| 16–18 | Register mapping, interrupt 0 or interrupt 1 |
| 19 / 20 | ISENS supply setup / firmware frequency ceiling |
