# Bring-up status

## 2026-12-26

* The HakiOS base is pinned at `af2c28996adea7dabcc63fe323a8170e1e8b9dd3`. Apple XNU is `xnu-12377.121.6` at `ac9718fb1af618d5ce8678d0dc6e8a58f252216f`.
* Built the unmodified kernel with Xcode 27.3 on Apple Silicon and with LLVM 19 in local ARM64 Docker. The Mac kernel reached the open APFS root in QEMU with a 6 GiB guest. Under TCG, PID 1 spawned two children which both exited 0. Under HVF the first child received signal 10. Use TCG for now.
* Upstream `make check` fails on this revision. The Mac's system Bash lacks `mapfile`. Linux lint reports stale Metal paths and a ShellCheck warning. The generated boot-argument reference also differs from the checked-in copy. Run the individual targets to see independent results.
* The external Coral package passes upstream board validation and header generation. Its SoC file describes the interrupt controller, CPU layout and PSCI. The boot path is Google's Android boot image v2 protocol. The generic UEFI loader alone is insufficient.
* A stock Android 13 Pixel 4 XL reported SM8150 and 1440 × 3040. The live boot-time RAM map and scanout stride remain unconfirmed. No unlock, device boot, slot change or storage write has been attempted.

Next local test is `bash lab/common.sh smoke` after building the Coral kernel. Keep the first hardware test separate from kernel testing and review it with a recovery path before use.
