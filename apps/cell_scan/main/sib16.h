/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef NOMODEM_SIB16_H
#define NOMODEM_SIB16_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct sib16_schedule {
    unsigned period_ms;
    unsigned start_ms;
    unsigned window_ms;
    int tdd_config; /* -1 for FDD, 0 through 6 for TDD. */
};

struct sib16_time {
    uint64_t utc_10ms;
    int gps_leap_seconds;
    bool has_leap_seconds;
};

enum sib16_result {
    SIB16_INVALID = -1,
    SIB16_ABSENT,
    SIB16_FOUND,
    SIB16_NO_TIME,
};

/* Start at schedulingInfoList in an already validated SIB1. Window -1
 * selects SIB16; otherwise the index is zero-based in schedulingInfoList. */
int sib_schedule_read(const uint8_t *data, size_t size, unsigned bit_offset,
                      bool tdd, int window, struct sib16_schedule *out);
int sib16_schedule_read(const uint8_t *data, size_t size, unsigned bit_offset,
                        bool tdd, struct sib16_schedule *out);
/* PHICH multiplicity for a full downlink TDD subframe, or -1. */
int sib16_tdd_phich_mi(int config, unsigned subframe);
int sib16_time_read(const uint8_t *data, size_t size, struct sib16_time *out);
bool sib16_unix_ms(const struct sib16_time *sample, int64_t *unix_ms);

#endif
