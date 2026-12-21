/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "lte20_grid.h"
#include "srsran/phy/phch/pdsch.h"
#include "srsran/phy/utils/phy_logger.h"

#include <assert.h>
#include <stdio.h>

int srsran_pdsch_get(srsran_pdsch_t *q, cf_t *grid, cf_t *symbols,
                     srsran_pdsch_grant_t *grant, uint32_t first_symbol, uint32_t subframe);

void srsran_phy_log_print(phy_logger_level_t level, const char *format, ...)
{
    (void)level;
    (void)format;
}

static unsigned compare(unsigned prbs, unsigned ports, unsigned pci, unsigned sf,
                        unsigned first_symbol, unsigned allocation)
{
    static cf_t grid[14 * 1200], expected[14 * 1200];
    srsran_pdsch_t reference = {.cell = {
        .nof_prb = prbs, .nof_ports = ports, .id = pci, .cp = SRSRAN_CP_NORM,
        .frame_type = SRSRAN_TDD,
    }};
    srsran_pdsch_grant_t grant = {.nof_symb_slot = {7, 7}};

    for (unsigned slot = 0; slot < 2; ++slot) {
        for (unsigned prb = 0; prb < prbs; ++prb) {
            grant.prb_idx[slot][prb] = allocation == 0 ||
                (allocation == 1 && prb % 3 != slot) ||
                (allocation == 2 && prb >= prbs / 2 - 3 && prb <= prbs / 2 + 3);
        }
    }
    for (unsigned i = 0; i < 14 * 12 * prbs; ++i) {
        grid[i] = (float)i;
    }

    int want = srsran_pdsch_get(&reference, grid, expected, &grant, first_symbol, sf);
    unsigned seen = 0;
    for (unsigned l = first_symbol; l < 14; ++l) {
        bool centre = lte20_centre_reserved(sf, (int)l, true);
        unsigned crs = lte20_pdsch_crs_mask((int)l, (int)ports, (int)pci);
        for (unsigned prb = 0; prb < prbs; ++prb) {
            if (!grant.prb_idx[l / 7][prb]) continue;
            unsigned mask = lte20_pdsch_re_mask((int)prbs * 12, (int)prb, centre, crs);
            for (unsigned k = 0; k < 12; ++k) {
                if (!(mask & (1U << k))) continue;
                assert(seen < (unsigned)want);
                assert(expected[seen] == grid[(l * prbs + prb) * 12 + k]);
                ++seen;
            }
        }
    }
    assert(seen == (unsigned)want);
    return seen;
}

int main(void)
{
    const unsigned widths[] = {6, 15, 25, 50, 75, 100};
    unsigned cases = 0;
    unsigned long long res = 0;
    for (unsigned w = 0; w < sizeof(widths) / sizeof(widths[0]); ++w) {
        for (unsigned ports = 1; ports <= 4; ports *= 2) {
            for (unsigned pci = 0; pci < 6; ++pci) {
                for (unsigned sf = 0; sf < 10; ++sf) {
                    for (unsigned cfi = 1; cfi <= 3; ++cfi) {
                        for (unsigned choice = 0; choice < 3; ++choice) {
                            res += compare(widths[w], ports, pci, sf, cfi + (widths[w] == 6), choice);
                            ++cases;
                        }
                    }
                }
            }
        }
    }
    printf("%u PDSCH grids and %llu data RE positions matched srsRAN\n", cases, res);
    return 0;
}
