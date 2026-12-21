/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Shared acquisition for the full-subframe receiver revisions. */
/* Capture the announced SI window. The receiver decodes one subframe at a time,
 * so later subframes of a window can be retried on subsequent periods. */
static void read_sib16(const struct cell *c, uint64_t frame_start, struct esp_sdr_rx_burst *b,
		       struct lte20_cell *wide)
{
	const struct sib16_schedule *si = &c->si.utc_schedule;
	if (c->si.utc_schedule_result != SIB16_FOUND) {
		P("SIB16 %ld kHz PCI %d: %s\n", (long)c->khz, c->pci,
		  c->si.utc_schedule_result == SIB16_ABSENT ? "not scheduled" : "could not decode SI schedule");
		return;
	}
	P("SIB16 %ld kHz PCI %d: SI period %u ms, start %u ms, width %u ms\n",
	  (long)c->khz, c->pci, si->period_ms, si->start_ms, si->window_ms);

	const unsigned end_ms = ((si->start_ms + si->window_ms + 9) / 10) * 10;
	const unsigned origin_ms = (unsigned)c->sfn * 10 % si->period_ms;
	const int64_t remaining_us = scan_time_deadline_us - esp_timer_get_time();
	if (remaining_us <= 0) return;
	const uint64_t budget_us = remaining_us < INT64_C(26000000) ?
		(uint64_t)remaining_us : UINT64_C(26000000);
	const uint64_t deadline = sdr_cycles64() + budget_us * 240;
	uint64_t previous_boundary = 0;
	int64_t previous_ms = 0;
#ifdef LTE20_TDD_BROADCAST_SI
	int active_mi = -1;
#endif
	unsigned captures = 0, blocks = 0;
	bool packed = false;
	bool unstamped = false;
	uint8_t payload[512];

	/* Start the next sweep at the first offset that yielded time. */
	unsigned first_offset = 0;
	for (unsigned attempts = 0; attempts < 3 * si->window_ms + 2; ++attempts) {
		const unsigned offset = (first_offset + attempts) % si->window_ms;
		const unsigned scheduled_ms = si->start_ms + offset;
		const unsigned sf = scheduled_ms % 10;
		if (sf == 5 && (scheduled_ms / 10) % 2 == 0) continue;
#ifdef LTE20_TDD_BROADCAST_SI
		if (si->tdd_config >= 0) {
			const int mi = sib16_tdd_phich_mi(si->tdd_config, sf);
			if (mi < 0) continue;
			if (mi != active_mi) {
				if (lte20_cell_set_tdd_si(c->pci, c->ports, c->phich_res, c->phich_ext, c->nprb, mi) != 0)
					return;
				active_mi = mi;
			}
		}
#endif
		const unsigned phase = (scheduled_ms + si->period_ms - origin_ms) % si->period_ms;
		int len;
		uint64_t boundary;
		if (wide) {
			uint32_t absolute_sf = lte20_rx_next(wide, si->period_ms, phase, 2000);
			if (lte20_rx_cycle(wide, absolute_sf) > deadline) break;
			struct lte20_control control = {0};
			len = lte20_rx_block(wide, absolute_sf, 0xffff, payload, sizeof(payload), &control);
			boundary = lte20_rx_cycle(wide, absolute_sf + end_ms - scheduled_ms);
		} else {
			const uint64_t at = next_sf(frame_start, si->period_ms, phase);
			if (at > deadline) break;
			int start;
			if (capture_sf(at, b, &start, NULL) != 0) continue;
			len = esp_sdr_si_from_capture(b->words, (int)b->count, start, (int)sf, payload, sizeof(payload));
			boundary = at + (uint64_t)(end_ms - scheduled_ms) * cyc_ms;
		}
		++captures;
		if (len <= 0) continue;
		++blocks;
		struct sib16_time time;
		const int result = sib16_time_read(payload, (size_t)len, &time);
		if (result == SIB16_INLINE_SIB) packed = true;
		if (result == SIB16_NO_TIME) unstamped = true;
		int64_t utc_ms;
		if (result != SIB16_FOUND || !sib16_unix_ms(&time, &utc_ms)
		    || utc_ms < INT64_C(1577836800000)) continue;

		if (boundary <= previous_boundary) continue;
		P("SIB16 sample: unix_ms=%" PRId64 " raw_10ms=%" PRIu64 "\n", utc_ms, time.utc_10ms);
		if (previous_boundary) {
			const int64_t elapsed_ms = (int64_t)((boundary - previous_boundary) / cyc_ms);
			const int64_t error_ms = utc_ms - previous_ms - elapsed_ms;
			if (utc_ms > previous_ms && error_ms >= -30 && error_ms <= 30) {
				const int64_t delta_cycles = (int64_t)boundary - (int64_t)sdr_cycles64();
				clock_reading = (struct scan_time_reading){
					.unix_ms = utc_ms,
					.monotonic_us = esp_timer_get_time() + delta_cycles / 240,
					.frequency_khz = c->khz,
					.physical_cell_id = c->pci,
				};
				clock_ready = true;
				P("SIB16 sync: PCI %d, two windows, delta error %" PRId64 " ms\n", c->pci, error_ms);
				return;
			}
			P("SIB16: sample progression disagrees by %" PRId64 " ms\n", error_ms);
		}
		previous_boundary = boundary;
		previous_ms = utc_ms;
		first_offset = (offset + si->window_ms - (attempts + 1) % si->window_ms) % si->window_ms;
	}
	P("SIB16: %u captures, %u CRC-checked SI blocks; %s\n", captures, blocks,
	  previous_boundary ? "only one consistent sample" : unstamped ? "time field absent" :
	  packed ? "needs full SI decoding" : "no usable UTC sample");
}
