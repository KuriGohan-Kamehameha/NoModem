/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "cell_regs.h"
#include "srsran/phy/phch/regs.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>

static unsigned compare(unsigned pci, unsigned prbs, unsigned ports,
                        unsigned resource, bool extended, unsigned multiplicity)
{
    const srsran_cell_t cell = {
        .id = pci, .nof_prb = prbs, .nof_ports = ports, .cp = SRSRAN_CP_NORM,
        .phich_length = extended ? SRSRAN_PHICH_EXT : SRSRAN_PHICH_NORM,
        .phich_resources = resource, .frame_type = SRSRAN_TDD,
    };
    srsran_regs_t expected = {0};
    uint16_t maps[3][800], counts[3];
    assert(srsran_regs_init_opts(&expected, cell, multiplicity, false) == 0);
    assert(cell_regs_make_with_phich((int)pci, (int)resource, extended, (int)ports,
                                     (int)prbs, (int)multiplicity, maps[0], 800, counts) == 0);
    unsigned compared = 0;
    for (unsigned cfi = 0; cfi < 3; ++cfi) {
        assert(counts[cfi] == expected.pdcch[cfi].nof_regs);
        for (unsigned i = 0; i < counts[cfi]; ++i) {
            const srsran_regs_reg_t *reg = expected.pdcch[cfi].regs[i];
            assert(maps[cfi][i] == reg->l * 12 * prbs + reg->k0);
        }
        compared += counts[cfi];
    }
    srsran_regs_free(&expected);
    return compared;
}

int main(void)
{
    const unsigned widths[] = {6, 15, 25, 50, 75, 100};
    const unsigned ports[] = {1, 2, 4};
    unsigned long long entries = 0;
    unsigned grids = 0;
    for (unsigned pci = 0; pci < 504; ++pci) {
        for (unsigned w = 0; w < sizeof(widths) / sizeof(widths[0]); ++w) {
            for (unsigned p = 0; p < sizeof(ports) / sizeof(ports[0]); ++p) {
                for (unsigned phich = 0; phich < 8; ++phich) {
                    for (unsigned mi = 0; mi <= 2; ++mi) {
                        entries += compare(pci, widths[w], ports[p], phich / 2, phich % 2, mi);
                        ++grids;
                    }
                }
            }
        }
    }
    printf("%u TDD control grids and %llu REG entries matched srsRAN\n", grids, entries);
    return 0;
}
