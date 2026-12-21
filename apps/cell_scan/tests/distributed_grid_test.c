/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>

#include "lte20_dist.h"

/* Run the specified matrix interleaver directly as an independent oracle. */
static void compare_grid(int width, bool gap2, int gap, int rbg)
{
	const int half = gap2 || gap <= width / 2 ? gap : width - gap;
	const int unit = half * 2, units = gap2 ? width / unit : 1;
	int matrix[28][4];
	int rows = 0;
	while (4 * rows < unit) rows += rbg;
	assert(rows <= (int)(sizeof(matrix) / sizeof(matrix[0])));
	const int null_rows = (4 * rows - unit) / 2;

	struct lte20_vrb_layout actual;
	assert(lte20_vrb_layout(width, gap2, &actual));
	assert(actual.count == unit * units);
	assert(lte20_vrb_prb(&actual, -1, false) == -1);
	assert(lte20_vrb_prb(&actual, unit * units, true) == -1);

	int vrb = 0;
	for (int row = 0; row < rows; ++row) {
		for (int column = 0; column < 4; ++column) {
			matrix[row][column] = column % 2 && row >= rows - null_rows ? -1 : vrb++;
		}
	}
	assert(vrb == unit);

	int ordinal = 0;
	bool seen[2][100] = {0};
	for (int column = 0; column < 4; ++column) {
		for (int row = 0; row < rows; ++row) {
			if (matrix[row][column] < 0) continue;
			for (int slot = 0; slot < 2; ++slot) {
				int pos = (ordinal + slot * half) % unit;
				int prb = pos < half ? pos : pos - half + gap;
				for (int block = 0; block < units; ++block) {
					int expected = block * unit + prb;
					assert(expected >= 0 && expected < width);
					assert(!seen[slot][expected]);
					seen[slot][expected] = true;
					assert(lte20_vrb_prb(&actual, block * unit + matrix[row][column], slot != 0) == expected);
				}
			}
			++ordinal;
		}
	}
	assert(ordinal == unit);
}

int main(void)
{
	const int cases[][5] = {
		/* PRBs, gap 1, gap 2, RBG size, format 1C RIV bits. */
		{6, 3, 0, 1, 3}, {15, 8, 0, 2, 5}, {25, 12, 0, 2, 7},
		{50, 27, 9, 3, 7}, {75, 32, 16, 4, 8}, {100, 48, 16, 4, 9},
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		const int *c = cases[i];
		assert(lte20_dci_1c_riv_bits(c[0]) == c[4]);
		compare_grid(c[0], false, c[1], c[3]);
		if (c[2]) {
			compare_grid(c[0], true, c[2], c[3]);
		} else {
			struct lte20_vrb_layout ignored;
			assert(!lte20_vrb_layout(c[0], true, &ignored));
		}
	}
	assert(lte20_dci_1c_riv_bits(0) == -1);
	static const unsigned expected_rv[] = {0, 2, 3, 1};
	for (unsigned i = 0; i < 40; ++i) assert(lte20_si_rv(i) == expected_rv[i % 4]);
	puts("Distributed VRB maps, format 1C assignment sizes and implicit RV passed");
	return 0;
}
