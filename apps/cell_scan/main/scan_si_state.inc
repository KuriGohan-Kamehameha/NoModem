/* SPDX-License-Identifier: AGPL-3.0-or-later */

static int64_t scan_time_deadline_us;
static bool clock_ready;
static struct scan_time_reading clock_reading;
static int selected_si = -1;
static const struct scan_si_window_request *explicit_si_window;
static bool positioning_si;
static uint8_t *raw_si_buffer;
static size_t raw_si_capacity;
static int raw_si_result;
static int32_t raw_si_frequency_khz;
static uint16_t raw_si_pci;

void scan_time_begin(int64_t deadline_us)
{
	scan_time_deadline_us = deadline_us;
	clock_ready = false;
	selected_si = -1;
	explicit_si_window = NULL;
	positioning_si = false;
	raw_si_buffer = NULL;
	raw_si_result = 0;
}

bool scan_time_finish(struct scan_time_reading *reading)
{
	scan_time_deadline_us = 0;
	if (!clock_ready) return false;
	*reading = clock_reading;
	clock_ready = false;
	return true;
}

void scan_si_begin(int64_t deadline_us, unsigned entry, uint8_t *buffer, size_t capacity)
{
	scan_time_begin(deadline_us);
	selected_si = (int)entry;
	raw_si_buffer = buffer;
	raw_si_capacity = capacity;
}

void scan_si_window_begin(int64_t deadline_us, const struct scan_si_window_request *request,
			  bool positioning, uint8_t *buffer, size_t capacity)
{
	/* Parse regular entry 0 to obtain the received SIB1's duplex and SI width. */
	scan_si_begin(deadline_us, 0, buffer, capacity);
	explicit_si_window = request;
	positioning_si = positioning;
}

int scan_si_finish(int32_t *frequency_khz, uint16_t *pci)
{
	scan_time_deadline_us = 0;
	selected_si = -1;
	explicit_si_window = NULL;
	positioning_si = false;
	raw_si_buffer = NULL;
	if (raw_si_result > 0) {
		*frequency_khz = raw_si_frequency_khz;
		*pci = raw_si_pci;
	}
	return raw_si_result;
}

static const struct sib16_schedule *scan_si_window(const struct cell *c, struct sib16_schedule *resolved)
{
	if (c->si.si_schedule_result != SIB16_FOUND) return NULL;
	if (!explicit_si_window) return &c->si.si_schedule;
	if (c->pci != explicit_si_window->physical_cell_id ||
	    c->si.cell_id != explicit_si_window->cell_id ||
	    c->si.si_schedule.window_ms != explicit_si_window->window_ms) return NULL;
	*resolved = (struct sib16_schedule){
		.period_ms = explicit_si_window->period_ms,
		.start_ms = explicit_si_window->start_ms,
		.window_ms = explicit_si_window->window_ms,
		.tdd_config = c->si.si_schedule.tdd_config,
	};
	return resolved;
}

static bool scan_time_done(void)
{
	return scan_time_deadline_us && (clock_ready || raw_si_result != 0 || esp_timer_get_time() >= scan_time_deadline_us);
}

static void scan_store_bcch(const struct cell *c, const uint8_t *bytes, size_t length)
{
	if (length > raw_si_capacity) {
		raw_si_result = -ENOSPC;
		return;
	}
	memcpy(raw_si_buffer, bytes, length);
	raw_si_frequency_khz = c->khz;
	raw_si_pci = (uint16_t)c->pci;
	raw_si_result = (int)length;
}

static void scan_store_sib1(const struct cell *c, const uint8_t *bytes, size_t length)
{
	if (selected_si == SCAN_SI_SIB1 && c->sib1) scan_store_bcch(c, bytes, length);
}

static void scan_store_si(const struct cell *c, const uint8_t *bytes, size_t length)
{
	if (length < 2) return;
	/* BCCH-DL-SCH, c1, SystemInformation. Positioning uses the r15 branch. */
	const bool expected = positioning_si ? (bytes[0] & 0xf0U) == 0x20U : (bytes[0] & 0xe0U) == 0;
	if (expected) scan_store_bcch(c, bytes, length);
}
