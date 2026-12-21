/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef LTE20_DIST_H_
#define LTE20_DIST_H_

#include <stdbool.h>

#include "lte20_grid.h"

struct lte20_vrb_layout {
	int gap;
	int unit;
	int count;
	int rows;
	int null_rows;
};

static inline bool lte20_vrb_layout(int nprb, bool second_gap, struct lte20_vrb_layout *layout)
{
	int gap1, gap2 = 0, group_size;

	/* TS 36.211 Table 6.2.3.2-1 and TS 36.213 Table 7.1.6.1-1. */
	switch (nprb) {
	case 6:   gap1 = 3;  group_size = 1; break;
	case 15:  gap1 = 8;  group_size = 2; break;
	case 25:  gap1 = 12; group_size = 2; break;
	case 50:  gap1 = 27; group_size = 3; gap2 = 9; break;
	case 75:  gap1 = 32; group_size = 4; gap2 = 16; break;
	case 100: gap1 = 48; group_size = 4; gap2 = 16; break;
	default: return false;
	}
	if (second_gap && gap2 == 0) return false;
	const int gap = second_gap ? gap2 : gap1;
	const int unit = second_gap ? 2 * gap : 2 * (gap < nprb - gap ? gap : nprb - gap);
	const int rows = ((unit + 4 * group_size - 1) / (4 * group_size)) * group_size;

	*layout = (struct lte20_vrb_layout){
		.gap = gap,
		.unit = unit,
		.count = second_gap ? nprb / unit * unit : unit,
		.rows = rows,
		.null_rows = (4 * rows - unit) / 2,
	};
	return true;
}

/* Source numbers fill a four-column grid by row. The last null_rows of
 * columns 1 and 3 are skipped, and the result is read by column. */
static inline int lte20_vrb_prb(const struct lte20_vrb_layout *layout, int vrb, bool odd_slot)
{
	if (vrb < 0 || vrb >= layout->count) return -1;
	const int base = vrb / layout->unit * layout->unit;
	const int index = vrb - base;
	const int full_rows = layout->rows - layout->null_rows;
	const int full_entries = 4 * full_rows;
	const int row = index < full_entries ? index / 4 : full_rows + (index - full_entries) / 2;
	const int column = index < full_entries ? index % 4 : 2 * ((index - full_entries) % 2);
	const int interleaved = row + column * layout->rows - (column / 2) * layout->null_rows;
	const int half = layout->unit / 2;
	const int in_slot = odd_slot ? (interleaved + half) % layout->unit : interleaved;
	return base + in_slot + (in_slot >= half ? layout->gap - half : 0);
}

/* The length of the format 1C assignment field uses gap 1 for either gap. */
static inline int lte20_dci_1c_riv_bits(int nprb)
{
	struct lte20_vrb_layout layout;
	if (!lte20_vrb_layout(nprb, false, &layout)) return -1;
	const int step = nprb >= 50 ? 4 : 2;
	return lte20_riv_bits((unsigned)(layout.count / step));
}

/* TS 36.321 5.3.1: ceil(3/2 k) mod 4. */
static inline unsigned lte20_si_rv(unsigned repetition_index)
{
	const unsigned k = repetition_index % 4;
	return ((3 * k + 1) / 2) % 4;
}

#endif
