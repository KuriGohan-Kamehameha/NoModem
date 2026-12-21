/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Host check: cc -std=c11 -Icomponents/lte20 scripts/test_lte20_grid.c && ./a.out */
#include <assert.h>
#include <stdio.h>

#include "lte20_grid.h"

int main(void)
{
	/* 75 PRB: the central 72 REs cover five PRBs and half of each boundary PRB. */
	assert(lte20_pdsch_re_mask(900, 33, true, 0) == 0xfffU);
	assert(lte20_pdsch_re_mask(900, 34, true, 0) == 0x03fU);
	assert(lte20_pdsch_re_mask(900, 35, true, 0) == 0);
	assert(lte20_pdsch_re_mask(900, 39, true, 0) == 0);
	assert(lte20_pdsch_re_mask(900, 40, true, 0) == 0xfc0U);
	assert(lte20_pdsch_re_mask(900, 41, true, 0) == 0xfffU);
	assert(lte20_pdsch_re_mask(900, 34, true, 0x492U) == 0x02dU);
	assert(lte20_pdsch_re_mask(900, 40, true, 0x492U) == 0xb40U);
	assert(lte20_pdsch_re_mask(900, 34, false, 0x492U) == 0xb6dU);

	/* 100 PRB: no half PRBs at the edges. */
	assert(lte20_pdsch_re_mask(1200, 46, true, 0) == 0xfffU);
	assert(lte20_pdsch_re_mask(1200, 47, true, 0) == 0);
	assert(lte20_pdsch_re_mask(1200, 52, true, 0) == 0);
	assert(lte20_pdsch_re_mask(1200, 53, true, 0) == 0xfffU);
	/* FDD common-space 1A sizes, including pads on the ambiguous widths. */
	const int prbs[] = {6, 15, 25, 50, 75, 100};
	const int dci[] = {21, 22, 25, 27, 27, 28};
	for (unsigned i = 0; i < sizeof(prbs) / sizeof(prbs[0]); ++i) {
		assert(lte20_fdd_si_width(prbs[i]));
		assert(lte20_dci_1a_bits((unsigned)prbs[i]) == dci[i]);
	}
	assert(lte20_ctrl_symbols(6, 3) == 4);
	assert(lte20_ctrl_symbols(15, 3) == 3);
	assert(lte20_pdsch_crs_mask(0, 1, 1) == 0x082U);
	assert(lte20_pdsch_crs_mask(4, 1, 1) == 0x410U);
	assert(lte20_pdsch_crs_mask(1, 2, 1) == 0);
	assert(lte20_pdsch_crs_mask(1, 4, 1) == 0x492U);
	puts("ok: PDSCH center-band resource elements");
	return 0;
}
