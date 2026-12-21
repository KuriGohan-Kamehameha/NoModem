/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "scan.h"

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

int main(void)
{
    uint8_t bytes[64];
    struct sib1_info cell;
    size_t len = unhex("404c0ae410078000303982830808085b46", bytes);
    assert(sib1_cell(bytes, (int)len, &cell) == 0);
    assert(cell.utc_schedule_result == SIB16_FOUND);
    assert(cell.utc_schedule.period_ms == 160);
    assert(cell.utc_schedule.start_ms == 20);
    assert(cell.utc_schedule.window_ms == 20);
    assert(cell.utc_schedule.tdd_config == -1);
    len = unhex("504c0ae410078000303982830808085b0a8c", bytes);
    assert(sib1_cell(bytes, (int)len, &cell) == 0 && cell.tdd);
    assert(cell.utc_schedule_result == SIB16_FOUND);
    assert(cell.utc_schedule.period_ms == 160 && cell.utc_schedule.start_ms == 20);
    assert(cell.utc_schedule.window_ms == 20 && cell.utc_schedule.tdd_config == 4);
    assert(sib16_tdd_phich_mi(4, 0) == 0);
    assert(sib16_tdd_phich_mi(4, 2) == -1);
    assert(sib16_tdd_phich_mi(4, 8) == 1);
    assert(sib16_tdd_phich_mi(0, 5) == 2);
    assert(sib16_tdd_phich_mi(0, 6) == -1);
    assert(sib16_tdd_phich_mi(6, 9) == 1);
    assert(sib16_tdd_phich_mi(7, 0) == -1);
    assert(sib16_tdd_phich_mi(1, 10) == -1);
    assert(sib1_cell(bytes, (int)len - 1, &cell) == 0);
    assert(cell.utc_schedule_result == SIB16_INVALID);

    len = unhex("404c0ae410078000303982830808086028c0", bytes);
    assert(sib1_cell(bytes, (int)len, &cell) == 0);
    assert(cell.utc_schedule_result == SIB16_ABSENT);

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
    assert(sib16_time_read(bytes, len, &sample) == SIB16_INLINE_SIB);
    len = unhex("0042008000", bytes);
    assert(sib16_time_read(bytes, len, &sample) == SIB16_NO_TIME);
    puts("SIB16 schedule, open type, UTC conversion, and truncated input checks passed");
}
