/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "scan.h"
#include "sib16_packed_vectors.inc"

/* BCCH-DL-SCH UPER fixtures encoded by pycrate's LTE RRC schema. */
static size_t unhex(const char *hex, uint8_t *bytes)
{
    size_t count = strlen(hex) / 2;
    for (size_t i = 0; i < count; ++i) {
        unsigned byte;
        assert(sscanf(hex + 2 * i, "%2x", &byte) == 1);
        bytes[i] = (uint8_t)byte;
    }
    return count;
}

static void check_packed(void)
{
    static const struct {
        const uint8_t *data;
        size_t size;
    } cases[] = {
        {packed_sib_2, sizeof(packed_sib_2)}, {packed_sib_3, sizeof(packed_sib_3)},
        {packed_sib_4, sizeof(packed_sib_4)}, {packed_sib_5, sizeof(packed_sib_5)},
        {packed_sib_6, sizeof(packed_sib_6)}, {packed_sib_7, sizeof(packed_sib_7)},
        {packed_sib_8, sizeof(packed_sib_8)}, {packed_sib_9, sizeof(packed_sib_9)},
        {packed_sib_10, sizeof(packed_sib_10)}, {packed_sib_11, sizeof(packed_sib_11)},
        {packed_all_roots, sizeof(packed_all_roots)},
    };
    struct sib16_time sample;
    int64_t unix_ms;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        assert(sib16_time_read(cases[i].data, cases[i].size, &sample) == SIB16_FOUND);
        assert(sib16_unix_ms(&sample, &unix_ms) && unix_ms == INT64_C(1797825897290));
        for (size_t prefix = 0; prefix < cases[i].size; ++prefix)
            assert(sib16_time_read(cases[i].data, prefix, &sample) == SIB16_INVALID);
    }
    assert(sib16_time_read(packed_without_time, sizeof(packed_without_time), &sample) == SIB16_ABSENT);
}

int main(void)
{
    check_packed();
    uint8_t bytes[64];
    struct sib1_info cell;
    size_t len = unhex("404c0ae410078000303982830808085b46", bytes);
    assert(sib1_cell(bytes, (int)len, &cell) == 0);
    assert(cell.si_schedule_result == SIB16_FOUND);
    assert(cell.si_schedule.period_ms == 160);
    assert(cell.si_schedule.start_ms == 20);
    assert(cell.si_schedule.window_ms == 20);
    assert(cell.si_schedule.tdd_config == -1);
    assert(sib1_cell_for_window(bytes, (int)len, &cell, 0) == 0);
    assert(cell.si_schedule_result == SIB16_FOUND && cell.si_schedule.period_ms == 80);
    assert(cell.si_schedule.start_ms == 0 && cell.si_schedule.window_ms == 20);
    assert(sib1_cell_for_window(bytes, (int)len, &cell, 1) == 0);
    assert(cell.si_schedule_result == SIB16_FOUND && cell.si_schedule.period_ms == 160);
    assert(cell.si_schedule.start_ms == 20 && cell.si_schedule.window_ms == 20);
    assert(sib1_cell_for_window(bytes, (int)len, &cell, 2) == 0);
    assert(cell.si_schedule_result == SIB16_ABSENT);

    len = unhex("504c0ae410078000303982830808085b0a8c", bytes);
    assert(sib1_cell(bytes, (int)len, &cell) == 0 && cell.tdd);
    assert(cell.si_schedule_result == SIB16_FOUND);
    assert(cell.si_schedule.period_ms == 160 && cell.si_schedule.start_ms == 20);
    assert(cell.si_schedule.window_ms == 20 && cell.si_schedule.tdd_config == 4);
    assert(sib16_tdd_phich_mi(4, 0) == 0);
    assert(sib16_tdd_phich_mi(4, 2) == -1);
    assert(sib16_tdd_phich_mi(4, 8) == 1);
    assert(sib16_tdd_phich_mi(0, 5) == 2);
    assert(sib16_tdd_phich_mi(0, 6) == -1);
    assert(sib16_tdd_phich_mi(6, 9) == 1);
    assert(sib16_tdd_phich_mi(7, 0) == -1);
    assert(sib16_tdd_phich_mi(1, 10) == -1);
    assert(sib1_cell(bytes, (int)len - 1, &cell) == 0);
    assert(cell.si_schedule_result == SIB16_INVALID);

    len = unhex("404c0ae410078000303982830808086028c0", bytes);
    assert(sib1_cell(bytes, (int)len, &cell) == 0);
    assert(cell.si_schedule_result == SIB16_ABSENT);

    struct sib16_time sample;
    int64_t unix_ms;
    len = unhex("0042042f7529e846b4915600", bytes);
    assert(sib16_time_read(bytes, len, &sample) == SIB16_FOUND);
    assert(sample.has_leap_seconds && sample.gps_leap_seconds == 18);
    assert(sib16_unix_ms(&sample, &unix_ms) && unix_ms == INT64_C(1797825897290));
    for (size_t prefix = 0; prefix < len; ++prefix)
        assert(sib16_time_read(bytes, prefix, &sample) == SIB16_INVALID);

    len = unhex("004203217529e846b400", bytes);
    assert(sib16_time_read(bytes, len, &sample) == SIB16_FOUND);
    assert(!sample.has_leap_seconds);
    assert(sib16_unix_ms(&sample, &unix_ms) && unix_ms == INT64_C(1797825897290));

    len = unhex("00c1008042042f7529e846b4915600", bytes);
    assert(sib16_time_read(bytes, len, &sample) == SIB16_FOUND);
    len = unhex("009d0d51154d5210217ba94f4235a48ab0", bytes);
    assert(sib16_time_read(bytes, len, &sample) == SIB16_FOUND);
    assert(sib16_unix_ms(&sample, &unix_ms) && unix_ms == INT64_C(1797825897290));
    len = unhex("0042008000", bytes);
    assert(sib16_time_read(bytes, len, &sample) == SIB16_NO_TIME);
    puts("SIB16 schedule, open type, UTC conversion, and truncated input checks passed");
}
