/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef LTE20_GRID_H_
#define LTE20_GRID_H_

#include <stdbool.h>

static inline bool lte20_fdd_si_width(int nprb)
{
	return nprb == 6 || nprb == 15 || nprb == 25 || nprb == 50 || nprb == 75 || nprb == 100;
}

static inline int lte20_riv_bits(unsigned nprb)
{
	unsigned last = nprb * (nprb + 1) / 2 - 1;
	return 32 - __builtin_clz(last);
}

/* FDD format 1A, without carrier aggregation or a configured SRS request.
 * For the six LTE widths, only 20, 24 and 26 need the ambiguity pad.
 */
static inline int lte20_dci_1a_bits(unsigned nprb)
{
	const int bits = 15 + lte20_riv_bits(nprb);
	return bits + (bits == 20 || bits == 24 || bits == 26);
}

static inline int lte20_ctrl_symbols(int nprb, int cfi)
{
	return cfi + (nprb <= 10);
}

static inline unsigned lte20_pdsch_crs_mask(int symbol, int ports, int pci)
{
	const bool later = symbol == 4 || symbol == 11;
	if (symbol == 0 || symbol == 7 || later) {
		if (ports == 1) return 0x41U << ((pci + (later ? 3 : 0)) % 6);
		return 0x249U << (pci % 3);
	}
	return ports == 4 && (symbol == 1 || symbol == 8) ? 0x249U << (pci % 3) : 0;
}

/* Data REs in one PRB for the FDD receiver. The central
 * 72 subcarriers can occupy half a PRB at either edge on odd bandwidths.
 */
static inline unsigned lte20_pdsch_re_mask(int nsc, int prb, bool centre, unsigned crs_mask)
{
	unsigned mask = 0xfffU;
	if (centre) {
		const int low = nsc / 2 - 36 - 12 * prb;
		const int high = low + 72;

		if (low < 12 && high > 0) {
			const int start = low > 0 ? low : 0;
			const int stop = high < 12 ? high : 12;

			mask &= ~((1U << stop) - (1U << start));
		}
	}
	return mask & ~crs_mask;
}

#endif
