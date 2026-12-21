/* SPDX-License-Identifier: AGPL-3.0-or-later */

static int64_t scan_time_deadline_us;
static bool clock_ready;
static struct scan_time_reading clock_reading;
static int selected_si = -1;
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

int scan_si_finish(int32_t *frequency_khz, uint16_t *pci)
{
	scan_time_deadline_us = 0;
	selected_si = -1;
	raw_si_buffer = NULL;
	if (raw_si_result > 0) {
		*frequency_khz = raw_si_frequency_khz;
		*pci = raw_si_pci;
	}
	return raw_si_result;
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
	/* BCCH-DL-SCH, c1, SystemInformation-r8. */
	if (length >= 2 && (bytes[0] & 0xe0U) == 0) scan_store_bcch(c, bytes, length);
}
