# Host checks for LTE cell search and TDD subframe 5

Run the timing and band checks from the repository root.

```sh
out=$(mktemp -d)
cc -std=c11 -Iapps/cell_scan/main apps/cell_scan/tests/timing_test.c -o "$out/timing"
cc -std=c11 -Iapps/cell_scan/main apps/cell_scan/main/bands.c \
    apps/cell_scan/tests/bands_test.c -o "$out/bands"
"$out/timing"
"$out/bands"
cc -std=c11 -Icomponents/lte20 apps/cell_scan/tests/distributed_grid_test.c -o "$out/distributed"
"$out/distributed"
```

Use a [srsRAN 4G checkout](https://github.com/srsran/srsRAN_4G/tree/9d2aac7dcbc65f3bce8b9f1dd77a6fe631fd477a)
at `9d2aac7dcbc65f3bce8b9f1dd77a6fe631fd477a` for the subframe checks.
The following Clang commands use the macOS linker. On Linux replace
`-Wl,-dead_strip` with `-Wl,--gc-sections`.

```bash
srsran=/path/to/srsRAN_4G
src="$srsran/lib/src/phy"
out=$(mktemp -d)
mkdir "$out/srsran"
printf '%s\n' '#define CONFIG_LTE_PHY_ANY_CELL 1' > "$out/sdkconfig.h"
printf '%s\n' '#pragma once' > "$out/srsran/version.h"
flags=(-std=gnu11 -O2 -ffunction-sections -fdata-sections -fsanitize=address,undefined -Wl,-dead_strip)
includes=(-I"$out" -Icomponents/lte20 -Icomponents/lte_phy -Icomponents/lte_phy/include -I"$srsran/lib/include")
tests=apps/cell_scan/tests

clang "${flags[@]}" "${includes[@]}" "$tests/tdd_dci_test.c" \
    "$src/phch/dci.c" "$src/phch/ra.c" "$src/utils/debug.c" -lm -o "$out/dci"
clang "${flags[@]}" "${includes[@]}" -Wno-deprecated-declarations "$tests/tdd_pdsch_test.c" \
    "$src/phch/pdsch.c" "$src/phch/prb_dl.c" "$src/utils/debug.c" -lm -o "$out/pdsch"
clang "${flags[@]}" "${includes[@]}" "$tests/tdd_control_test.c" \
    components/lte_phy/cell_regs.c "$tests/reference_log.c" "$src/phch/regs.c" \
    "$src/common/phy_common.c" "$src/utils/debug.c" -lm -o "$out/control"
"$out/dci"
"$out/pdsch"
"$out/control"
```

These check DCI 1A and 1C sizes, normal-CP PDSCH resource-element order, and control
maps for all three PHICH multiplicities. They do not exercise the RF path,
the subframe 5 capture, or the decoded SIB1 payload.
