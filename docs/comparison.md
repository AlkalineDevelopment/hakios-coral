# What transfers to Coral

## Starting on a performance CPU

The [Mi 9 port](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/tree/3a3c33d22a643915d79405bdcf04f4825266c57d) targets the same Snapdragon 855. The following observations come from source inspection.

| Reference | Evidence | Implication for Pixel 4 XL |
| --- | --- | --- |
| [Mi 9 chip map](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/soc.dtsi#L64-L74) | Eight CPUs, physical index in Aff1, slow-core bitmask 0x0f | Physical 0–3 form the E group and 4–7 the P group |
| [Loader CPU nodes](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/arch/arm64/boot/src/run.c#L587-L643) and [kernel configuration](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/arch/arm64/include/pexpert/BCM2837.h#L10-L21) | E and P group tags based on physical identity, AMP enabled | Preserve two types in XNU even when reordering the logical CPUs |
| [RAM demo](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L155-L162) | Requests eight CPUs, omits a boot CPU override | This script alone does not show how many CPUs scheduled user work |
| [Storage launcher](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/boot-ufs.py#L35) | Requires `bootcpu=7` in its kit | Demonstrates a performance-first policy in a separate boot path |
| [Resident loader](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/arch/arm64/boot/src/othercore.c#L4-L14) | UEFI stays resident on the original CPU while a different CPU runs XNU | With eight physical CPUs, holding one back leaves at most seven for XNU |
| [Pixel 4a script](https://github.com/lopro104/hakios_device_google_sunfish/blob/6a6de55a0e0fc3019e83b21c87d38a55244b88a6/ios27/boot.sh#L31) and [chip map](https://github.com/lopro104/hakios_device_google_sunfish/blob/6a6de55a0e0fc3019e83b21c87d38a55244b88a6/sunfish/soc.dtsi#L84) | Also selects CPU 7, with six small cores | A different chip. The boot policy is relevant, the core masks differ |

The Mi 9 fork and its [original common base](https://github.com/oosexgang/hakios-xnu-kernel/tree/e72c3edd61e1fde30a1588fabdfb6c00b97b861e) share the same AMP configuration header. The Mi 9 changes to the Mach patch do not change the Edge migration table. No claim is made about the donor's measured load distribution. Our [dispatch test](smp.md#worker-dispatch) checks work placement separately from CPU registration.
