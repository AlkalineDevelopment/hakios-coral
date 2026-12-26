# Coral UFS bring-up

The default XNU RAM test excludes the UFS driver. Keep the following standalone diagnostics separate. No device commands are present in the build and VM recipes.

## Controller registers

```sh
bash lab/arm64.sh registers
python3 tools/bootimg.py --kind registers
python3 tools/bootimg.py --kind registers --check
python3 tests/test_map.py -v
bash lab/linux.sh qemu
bash lab/ufs-vm.sh registers
```

Use the [direct build prerequisites](direct.md). Rebuild the local VM after updating the QEMU recipe. The probe checks the board and memory, EL1 with translation and D-cache disabled, the timer, PSCI and the active two-lane `qcom,ufshc` node at `0x01d84000`. It samples the following ten standard 32-bit registers twice, 10 ms apart. It issues no controller writes, DMA requests, or SCSI commands. Its only output is the existing splash area and a copy inside its own BSS. It requests a restart 30 seconds after rendering. An exception after the board checks also requests a reset. A hung bus can still require manual intervention.

| Register | Offset | Meaning |
| --- | --- | --- |
| CAP / VER | 00 / 08 | Capabilities and UFSHCI version |
| HCE / HCS | 34 / 30 | Host enable and device / list status |
| UTRLBA / UTRLBAU | 50 / 54 | Transfer list address, low and high words |
| UTRLRSR / UTRLDBR | 60 / 58 | Transfer list run state and pending slots |
| UTMRLRSR / UTMRLDBR | 80 / 78 | Task management list run state and pending slots |

The address and sampling set follow the Google tree and the [Coral register probe](https://github.com/tutpyhoon/ios-coral/blob/eec0042fb8710f97a2c8f0ba0f5abd82494e0986/coral/ufs_reg12.py). See the [UFSHCI register definitions](https://github.com/torvalds/linux/blob/master/include/ufs/ufshci.h). An idle result requires matching samples, a present device, an enabled host, transfer readiness, an aligned nonzero list address and empty doorbells. It does not prove that DMA works.

### What the VM checks

The local emulator aliases one PCI window over the virtual flash region at the SM8150 controller address. Only this test attaches QEMU's UFS model, with an ephemeral, read-only raw fixture as LUN 0. A separate [VM-only entry stub](../tests/ufs_entry.S) enables the PCI device, starts its link and supplies an idle queue, then gives control to the audited Image. No PCI configuration code is included in the phone build. The trace must show exactly the four expected fixture writes followed by two ordered sets of ten reads and zero requests. The disabled-controller and wrong-phone tests must show zero accesses from the probe. Memory guards around the viewport and kernel window are checked in every case. The VM cannot reproduce Qualcomm power, PHY, address translation or firmware state.

### Pixel register observation · run 06

Temporary boot of [bb30673](https://github.com/AlkalineDevelopment/hakios-coral/tree/bb306738fc41e6eb83e6f6606557d9795316fb87) on the same MP phone and Android build as the [XNU runs](hardware.md), LLVM 23.1.8, Android v2 packaging, `console=null`, no kernel or RAM filesystem. The live display read IDLE / READY, UFSHCI 3.0, enable 1, status 0x10f, transfer run 1, task run 0, both doorbells 0. The two samples agreed. The queue base was nonzero and aligned. Do not hardcode firmware buffer addresses.

* ARM64 Image SHA-256 `72b90e419783635743719a078213ba7fcd19c854f04f4e1130f38753ed567339`
* Boot container SHA-256 `0603aae841f30d6dca2ae0f85f5da8dd7eb94a67fcd23aa9253fdc520cdd0302`

As expected the phone restarted itself and ADB verified stock Android on A after 85 seconds. A separate media test is needed for GPT evidence.

[Run 09](gallery.md) repeated the run 06 container. The photo confirms CAP 0x1587031f, VER 0x300, HCE 1, HCS 0x10f, an aligned list below 4 GiB, transfer run 1, task run 0 and both doorbells clear. Boot completed at 20:19:31 UTC on December 26. Android returned on A at 20:20:57 UTC (86 seconds, 29.1 °C). The matching emulator trace recorded 20 reads and zero probe writes, then a reset after 30.1 seconds.
