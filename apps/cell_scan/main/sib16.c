/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "sib16.h"

struct per_reader {
    const uint8_t *data;
    size_t bits;
    size_t pos;
    bool invalid;
};

static uint64_t read_bits(struct per_reader *reader, unsigned count)
{
    if (count > 64 || reader->pos > reader->bits || count > reader->bits - reader->pos) {
        reader->invalid = true;
        return 0;
    }
    uint64_t value = 0;
    for (unsigned n = 0; n < count; ++n) {
        size_t bit = reader->pos++;
        value = (value << 1) | ((reader->data[bit / 8] >> (7 - bit % 8)) & 1U);
    }
    return value;
}

/* UPER length determinants. LTE downlink transport blocks cannot hold a fragment. */
static unsigned read_length(struct per_reader *reader)
{
    unsigned first = (unsigned)read_bits(reader, 8);
    if (first < 128) return first;
    if (first < 192) return ((first & 63) << 8) | (unsigned)read_bits(reader, 8);
    reader->invalid = true;
    return 0;
}

static uint64_t read_extension_index(struct per_reader *reader)
{
    if (!read_bits(reader, 1)) return read_bits(reader, 6);
    unsigned bytes = read_length(reader);
    if (bytes > 4 || bytes == 0) {
        reader->invalid = true;
        return 0;
    }
    return read_bits(reader, bytes * 8);
}

static bool read_open_type(struct per_reader *reader, struct per_reader *value)
{
    size_t length_bits = (size_t)read_length(reader) * 8;
    if (reader->invalid || reader->pos > reader->bits || length_bits > reader->bits - reader->pos)
        return false;
    *value = *reader;
    reader->pos += length_bits;
    value->bits = reader->pos;
    return true;
}

enum rrc_rule_kind {
    RRC_SCALAR,
    RRC_BITS,
    RRC_BYTES,
    RRC_VARIABLE_BITS,
    RRC_VARIABLE_BYTES,
    RRC_LIST,
    RRC_SEQUENCE,
    RRC_CHOICE,
};

struct rrc_rule {
    enum rrc_rule_kind kind;
    uint16_t minimum;
    uint16_t maximum;
    bool extensible;
    uint16_t first_child;
    uint8_t child_count;
};

struct rrc_child {
    uint8_t rule;
    bool optional;
};

#include "sib_rrc_roots.inc"

static bool skip_bits(struct per_reader *reader, size_t count)
{
    if (reader->invalid || reader->pos > reader->bits || count > reader->bits - reader->pos) {
        reader->invalid = true;
        return false;
    }
    reader->pos += count;
    return true;
}

static unsigned read_constrained(struct per_reader *reader, unsigned maximum)
{
    unsigned width = 0;
    for (unsigned bound = maximum; bound != 0; bound >>= 1) ++width;
    unsigned value = (unsigned)read_bits(reader, width);
    if (value > maximum) reader->invalid = true;
    return value;
}

static bool skip_open_type(struct per_reader *reader)
{
    struct per_reader ignored;
    return read_open_type(reader, &ignored);
}

static bool skip_extensions(struct per_reader *reader)
{
    uint64_t count_minus_one = read_extension_index(reader);
    if (reader->invalid || count_minus_one >= reader->bits - reader->pos) return false;
    size_t count = (size_t)count_minus_one + 1;
    struct per_reader bitmap = *reader;
    if (!skip_bits(reader, count)) return false;

    /* Each present addition, including an extension addition group, has its
     * own length delimiter. Unknown releases can therefore be skipped. */
    for (size_t i = 0; i < count; ++i) {
        if (read_bits(&bitmap, 1) && !skip_open_type(reader)) return false;
    }
    return true;
}

static bool skip_rrc_rule(struct per_reader *reader, unsigned rule_id, unsigned depth)
{
    if (reader->invalid || depth > 16) return false;
    const struct rrc_rule *rule = &rrc_rules[rule_id];
    bool extended = rule->extensible && read_bits(reader, 1);
    if (reader->invalid) return false;

    switch (rule->kind) {
    case RRC_SCALAR:
        if (extended) (void)read_extension_index(reader); /* Extensible ENUMERATED. */
        else (void)read_constrained(reader, rule->maximum);
        return !reader->invalid;
    case RRC_BITS:
    case RRC_BYTES:
    case RRC_VARIABLE_BITS:
    case RRC_VARIABLE_BYTES: {
        bool variable = rule->kind == RRC_VARIABLE_BITS || rule->kind == RRC_VARIABLE_BYTES;
        unsigned length = variable ? read_length(reader) :
            rule->minimum + read_constrained(reader, rule->maximum - rule->minimum);
        unsigned unit = rule->kind == RRC_BYTES || rule->kind == RRC_VARIABLE_BYTES ? 8 : 1;
        return skip_bits(reader, (size_t)length * unit);
    }
    case RRC_LIST: {
        unsigned count = rule->minimum + read_constrained(reader, rule->maximum - rule->minimum);
        for (unsigned i = 0; i < count; ++i) {
            if (!skip_rrc_rule(reader, rrc_children[rule->first_child].rule, depth + 1)) return false;
        }
        return !reader->invalid;
    }
    case RRC_SEQUENCE: {
        struct per_reader options = *reader;
        unsigned count = 0;
        for (unsigned i = 0; i < rule->child_count; ++i)
            count += rrc_children[rule->first_child + i].optional;
        if (!skip_bits(reader, count)) return false;
        for (unsigned i = 0; i < rule->child_count; ++i) {
            const struct rrc_child *child = &rrc_children[rule->first_child + i];
            if ((!child->optional || read_bits(&options, 1)) &&
                !skip_rrc_rule(reader, child->rule, depth + 1)) return false;
        }
        return !extended || skip_extensions(reader);
    }
    case RRC_CHOICE:
        if (extended) {
            (void)read_extension_index(reader);
            return skip_open_type(reader);
        }
        unsigned choice = read_constrained(reader, rule->child_count - 1);
        return !reader->invalid &&
            skip_rrc_rule(reader, rrc_children[rule->first_child + choice].rule, depth + 1);
    }
    return false;
}

int sib_schedule_read(const uint8_t *data, size_t size, unsigned bit_offset,
                      bool tdd, int window, struct sib16_schedule *out)
{
    static const unsigned windows_ms[] = {1, 2, 5, 10, 15, 20, 40};
    if (!data || !out || size > SIZE_MAX / 8) return SIB16_INVALID;
    *out = (struct sib16_schedule){0};
    struct per_reader reader = {data, size * 8, bit_offset, false};
    if (window < -1 || window > 31) return SIB16_INVALID;
    unsigned items = (unsigned)read_bits(&reader, 5) + 1;
    unsigned index = 0;
    unsigned period_ms = 0;
    for (unsigned i = 0; i < items && !reader.invalid; ++i) {
        unsigned period = (unsigned)read_bits(&reader, 3);
        if (period == 7) return SIB16_INVALID;
        if ((int)i == window) {
            index = i;
            period_ms = 80U << period;
        }
        unsigned mapped = (unsigned)read_bits(&reader, 5);
        for (unsigned j = 0; j < mapped && !reader.invalid; ++j) {
            if (read_bits(&reader, 1)) {
                (void)read_extension_index(&reader);
            } else if (read_bits(&reader, 4) == 13 && window == -1) { /* sibType16-v1130 */
                if (period_ms) return SIB16_INVALID;
                index = i;
                period_ms = 80U << period;
            }
        }
    }
    int tdd_config = -1;
    if (tdd) {
        tdd_config = (int)read_bits(&reader, 3); /* subframeAssignment */
        (void)read_bits(&reader, 4); /* specialSubframePatterns */
        if (tdd_config > 6) return SIB16_INVALID;
    }
    unsigned window_code = (unsigned)read_bits(&reader, 3);
    (void)read_bits(&reader, 5); /* systemInfoValueTag */
    if (reader.invalid || window_code >= sizeof(windows_ms) / sizeof(windows_ms[0])) return SIB16_INVALID;
    if (!period_ms) return SIB16_ABSENT;
    unsigned width = windows_ms[window_code];
    unsigned start = index * width;
    if (start + width > period_ms) return SIB16_INVALID;
    *out = (struct sib16_schedule){
        .period_ms = period_ms,
        .start_ms = start,
        .window_ms = width,
        .tdd_config = tdd_config,
    };
    return SIB16_FOUND;
}

int sib16_schedule_read(const uint8_t *data, size_t size, unsigned bit_offset,
                        bool tdd, struct sib16_schedule *out)
{
    return sib_schedule_read(data, size, bit_offset, tdd, -1, out);
}

int sib16_tdd_phich_mi(int config, unsigned subframe)
{
    /* 36.211 Tables 4.2-2 and 6.9-1. -1 excludes uplink and special subframes. */
    static const int8_t mi[7][10] = {
        {2, -1, -1, -1, -1, 2, -1, -1, -1, -1},
        {0, -1, -1, -1,  1, 0, -1, -1, -1,  1},
        {0, -1, -1,  1,  0, 0, -1, -1,  1,  0},
        {1, -1, -1, -1, -1, 0,  0,  0,  1,  1},
        {0, -1, -1, -1,  0, 0,  0,  0,  1,  1},
        {0, -1, -1,  0,  0, 0,  0,  0,  1,  0},
        {1, -1, -1, -1, -1, 1, -1, -1, -1,  1},
    };
    if (config < 0 || config > 6 || subframe > 9) return -1;
    return mi[config][subframe];
}

static int read_time_info(struct per_reader *reader, struct sib16_time *out)
{
    (void)read_bits(reader, 1); /* SIB16 extension presence */
    bool has_time = read_bits(reader, 1) != 0;
    bool has_late_extension = read_bits(reader, 1) != 0;
    if (reader->invalid) return SIB16_INVALID;
    if (!has_time) return SIB16_NO_TIME;
    unsigned optional = (unsigned)read_bits(reader, 3);
    out->utc_10ms = read_bits(reader, 39);
    if (optional & 4) (void)read_bits(reader, 2); /* Daylight saving time */
    out->has_leap_seconds = (optional & 2) != 0;
    if (out->has_leap_seconds) out->gps_leap_seconds = (int)read_bits(reader, 8) - 127;
    if (optional & 1) (void)read_bits(reader, 7); /* Local time offset */
    struct per_reader late_extension;
    if (has_late_extension && !read_open_type(reader, &late_extension)) return SIB16_INVALID;
    return reader->invalid ? SIB16_INVALID : SIB16_FOUND;
}

int sib16_time_read(const uint8_t *data, size_t size, struct sib16_time *out)
{
    if (!data || !out || size > SIZE_MAX / 8) return SIB16_INVALID;
    *out = (struct sib16_time){0};
    struct per_reader reader = {data, size * 8, 0, false};
    if (read_bits(&reader, 3) != 0) return SIB16_ABSENT; /* BCCH, c1, legacy SystemInformation */
    (void)read_bits(&reader, 1); /* nonCriticalExtension presence */
    unsigned count = (unsigned)read_bits(&reader, 5) + 1;
    for (unsigned i = 0; i < count && !reader.invalid; ++i) {
        if (!read_bits(&reader, 1)) {
            unsigned type = (unsigned)read_bits(&reader, 4);
            if (type >= sizeof(rrc_inline_sibs) ||
                !skip_rrc_rule(&reader, rrc_inline_sibs[type], 0)) return SIB16_INVALID;
            continue;
        }
        uint64_t index = read_extension_index(&reader);
        struct per_reader value;
        if (!read_open_type(&reader, &value)) return SIB16_INVALID;
        if (index == 4) return read_time_info(&value, out); /* sib16-v1130 open type */
    }
    return reader.invalid ? SIB16_INVALID : SIB16_ABSENT;
}

bool sib16_unix_ms(const struct sib16_time *sample, int64_t *unix_ms)
{
    /* TS 36.331 counts elapsed UTC including inserted seconds. Compare the raw
     * count with each effective UTC boundary, shifted by the preceding leaps. */
    static const uint32_t leap_effective_unix[] = {
        78796800, 94694400, 126230400, 157766400, 189302400, 220924800, 252460800,
        283996800, 315532800, 362793600, 394329600, 425865600, 489024000, 567993600,
        631152000, 662688000, 709948800, 741484800, 773020800, 820454400, 867715200,
        915148800, 1136073600, 1230768000, 1341100800, 1435708800, 1483228800,
    };
    if (!sample || !unix_ms || sample->utc_10ms >= (UINT64_C(1) << 39)) return false;
    int64_t nominal_ms = (int64_t)sample->utc_10ms * 10 - INT64_C(2208988800000);
    int leaps = 0;
    if (sample->has_leap_seconds && nominal_ms >= INT64_C(315964809000)) {
        if (sample->gps_leap_seconds < 0 || sample->gps_leap_seconds > 100) return false;
        leaps = sample->gps_leap_seconds + 9;
    } else {
        for (size_t i = 0; i < sizeof(leap_effective_unix) / sizeof(leap_effective_unix[0]); ++i) {
            int64_t boundary = ((int64_t)leap_effective_unix[i] + leaps) * 1000;
            if (nominal_ms < boundary) break;
            if (nominal_ms < boundary + 1000) return false; /* POSIX has no distinct 23:59:60. */
            ++leaps;
        }
    }
    *unix_ms = nominal_ms - (int64_t)leaps * 1000;
    return true;
}
