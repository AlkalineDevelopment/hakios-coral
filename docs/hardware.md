# Hardware record

## 2026-12-26 · Pixel 4 XL · display probe 01

**Passed on a handset.** A temporary boot showed the diagnostic. The phone restarted automatically and reached the stock Android welcome screen. The bootloader had been unlocked using Google's procedure, including a factory reset, before this test. No boot partition was flashed and the slot was unchanged. A private photograph was checked against the [simulator reference](display.md). The measurements below are transcribed from the handset.

| Input | Value |
| --- | --- |
| Model and SoC | Pixel 4 XL MP, coral, SM8150 |
| Android at inventory | Android 13, TP1A.221005.002.B2, slot A |
| Bootloader | c2f2-0.5-8906123, fastboot, unlocked at test |
| Source | [4ad188e](https://github.com/AlkalineDevelopment/hakios-coral/tree/4ad188ed51f0498e1e91188ff4a52a7b2ba5f166) |
| Toolchain | Apple Silicon host, LLVM 23.1.8, AOSP mkbootimg v2, 4096-byte pages |
| Image | 86,016 bytes, SHA-256 `5b8a23acb01629f003aa2e1f92c0d710ccae9fd2c1419e9d317c436ef60ded1b` |
| Boot container | 67,108,864 bytes, SHA-256 `b8a4efce5025827a8d0688499d5981bd998146c231dfbbbb18fecb386204866a` |
| Boot arguments | Android header `console=null`, no kernel payload |
| Expected | Two color bars, two vertical rails, FDT results, reset requested after 45 seconds |

| Displayed field | Observed | Interpretation |
| --- | --- | --- |
| Stage | 01 FDT CHECKED | ABL entered our code and the live FDT passed inspection |
| Splash | 9C400000 + 36 MB | Reservation size 0x02400000 bytes |
| Viewport | 1440 × 3040, test pitch 5760 B | Aligned edges and text in the photo. No direct DPU pitch read |
| CPU EL / 16K field | 1 / 1 | EL1, CPU supports 16 KiB translation granules |
| kHz / 100 | 192 | 19.2 MHz counter |
| RAM banks | 2 | Count, no claim about the exact endpoints of both banks |
| Fixed / pools / memreserve | 26 / 8 / 0 | Includes the two known names for the same splash reservation |
| Final result | RAM MAP CLEAR | One bank covers [0x100000000, 0x140000000) and no checked reservation overlaps it |

The probe checked the proposed kernel window without reading or writing its contents. The map cannot exclude undocumented firmware ownership. Recheck every boot. The real panel retained scanout during this test. It still needs validation after XNU changes the memory and interrupt maps.

Next experiment is direct XNU with a small local RAM root and no storage drivers enabled. Keep a supervised restart path. Keep personal identifiers, photographs, logs and signed images outside Git.
