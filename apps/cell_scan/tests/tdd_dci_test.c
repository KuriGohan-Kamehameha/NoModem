/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "lte20_grid.h"
#include "srsran/phy/phch/dci.h"
#include "srsran/phy/utils/phy_logger.h"

#include <assert.h>
#include <stdio.h>

void srsran_phy_log_print(phy_logger_level_t level, const char *format, ...)
{
    (void)level;
    (void)format;
}

int main(void)
{
    const unsigned widths[] = {6, 15, 25, 50, 75, 100};
    for (unsigned i = 0; i < sizeof(widths) / sizeof(widths[0]); ++i) {
        for (unsigned duplex = 0; duplex < 2; ++duplex) {
            srsran_cell_t cell = {.nof_prb = widths[i], .nof_ports = 2,
                                  .frame_type = duplex ? SRSRAN_TDD : SRSRAN_FDD};
            srsran_dci_cfg_t config = {0};
            srsran_dl_sf_cfg_t sf = {0};
            unsigned expected = srsran_dci_format_sizeof(&cell, &sf, &config, SRSRAN_DCI_FORMAT1A);
            assert((unsigned)lte20_dci_1a_bits_for_duplex(widths[i], duplex) == expected);
            printf("%s %u PRB: %u DCI 1A bits\n", duplex ? "TDD" : "FDD", widths[i], expected);
        }
    }
}
