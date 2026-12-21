/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* cell_scan: receive only. Lists the LTE cells the board hears (scan.c) and measures the board's crystal against
 * them; console commands on the "scan" task (core 1). */
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "esp_idf_version.h"
#include "esp_system.h"
#include "esp_timer.h"

#include <esp_sdr/esp_sdr.h>

#include "board_xtal.h"
#include "lab_shell.h"
#include "scan.h"
#include "sdr_os.h"

#define SCAN_CORE 1
#define P sdr_console_printf

static const char build_stamp[] = LTE_BUILD_STAMP;
static struct cell g_cells[SCAN_CELLS_MAX];
static int g_n = -1;		/* cells of the last scan, -1: none yet */
static bool g_stored;		/* the crystal value came from NVS */
static int g_start_rc = -1;	/* scan_task's start: 0 once the radio and the scan buffers are up */
static bool g_time_valid;
static struct scan_time_reading g_time;

/* Every FDD band the radio reaches (1840-2780 MHz), as kHz ranges. */
static const int32_t all_ranges[][2] = {
	{1840000, 1880000}, {1930000, 2020000}, {2110000, 2200000}, {2350000, 2360000}, {2620000, 2690000},
};

static int32_t mhz_to_khz(const char *s) { return (int32_t)lroundf(strtof(s, NULL) * 10.0f) * 100; }

/* After a scan: the crystal measured again on the strongest cell; stored when new or off by more than the tolerance
 * (cells drift a little). Flash is written here, with the radio idle. */
static void calibrate(void)
{
	enum { tolerance_ppb = 1000 };
	int32_t ppb, stored;
	int which;
	if (scan_xtal_measure(g_cells, g_n, &ppb, &which) != 0) return;
	if (labs(ppb) > SCAN_XTAL_MAX_PPB) {
		P("crystal: %ld ppb is beyond +-%d ppm: not used (check the board, or scan with `ppb` set near it)\n",
		  (long)ppb, SCAN_XTAL_MAX_PPB / 1000);
		return;
	}
	const bool have = board_xtal_load(&stored) == 0;
	const bool store = !have || labs(stored - ppb) > tolerance_ppb;
	P("crystal: %ld ppb (cell at %ld.%ld MHz, PCI %d)", (long)ppb, (long)(g_cells[which].khz / 1000),
	  (long)(g_cells[which].khz % 1000 / 100), g_cells[which].pci);
	if (!store) {
		P(", stored %ld ppb is within %d ppb: kept\n", (long)stored, tolerance_ppb);
		ppb = stored;
	} else {
		g_stored = board_xtal_store(ppb) == 0;
		P("%s\n", g_stored ? ", stored" : ", NOT stored (NVS error)");
	}
	(void)esp_sdr_set_freq_corr_ppb(ppb);
}

/* scan | scan <band> | scan <from MHz> <to MHz> */
static void cmd_scan(char **w, int n)
{
	int32_t r[1][2];
	const int32_t (*ranges)[2] = all_ranges;
	int count = sizeof(all_ranges) / sizeof(all_ranges[0]);
	if (n == 3) {
		r[0][0] = mhz_to_khz(w[1]);
		r[0][1] = mhz_to_khz(w[2]);
		ranges = (const int32_t (*)[2])r, count = 1;
	} else if (n == 2) {
		const int band = atoi(w[1]);
		r[0][0] = r[0][1] = 0;
		for (int32_t k = 1840000; k <= 2780000; k += 100)
			if (scan_band(k) == band) {
				if (!r[0][0]) r[0][0] = k;
				r[0][1] = k;
			}
		if (!r[0][0]) {
			P("scan: band %d is not an FDD band this radio reaches\n", band);
			return;
		}
		ranges = (const int32_t (*)[2])r, count = 1;
	}
	g_n = scan_run(ranges, count, g_stored ? 3 : CS_SHIFTS_WIDE, g_cells, SCAN_CELLS_MAX);
	scan_print(g_cells, g_n);
	calibrate();
}

static bool time_scan_args(char **w, int n)
{
	if (n == 2) {
		char *end;
		long band = strtol(w[1], &end, 10);
		return end != w[1] && *end == '\0' && band >= 1 && band <= 88;
	}
	if (n != 3) return false;
	char *first_end, *last_end;
	float first = strtof(w[1], &first_end);
	float last = strtof(w[2], &last_end);
	return first_end != w[1] && *first_end == '\0' && last_end != w[2] && *last_end == '\0' &&
	       first >= 1840.0f && last <= 2780.0f && first <= last;
}

static void cmd_timescan(char **w, int n)
{
	if (!time_scan_args(w, n)) {
		P("usage: timescan <band | from MHz to MHz>\n");
		return;
	}
	scan_time_begin(esp_timer_get_time() + INT64_C(120000000));
	cmd_scan(w, n);
	if (scan_time_finish(&g_time)) {
		g_time_valid = true;
		P("timescan: UTC anchor at %ld.%ld MHz PCI %u\n", (long)(g_time.frequency_khz / 1000),
		  (long)(g_time.frequency_khz % 1000 / 100), (unsigned)g_time.physical_cell_id);
	} else {
		P("timescan: no consistent SIB16 UTC received\n");
	}
}

static void cmd_siscan(char **w, int n)
{
	char *mhz_end, *entry_end;
	float mhz = n == 3 ? strtof(w[1], &mhz_end) : 0;
	long entry = n == 3 ? strtol(w[2], &entry_end, 10) : -1;
	if (n != 3 || !(mhz >= 1840.0f && mhz <= 2780.0f) || *mhz_end != '\0' ||
	    entry < 0 || entry > SCAN_SI_SIB1 || *entry_end != '\0') {
		P("usage: siscan <MHz> <entry 0-32>\n");
		return;
	}
	int32_t khz = mhz_to_khz(w[1]);
	const int32_t range[1][2] = {{khz, khz}};
	uint8_t payload[SCAN_SI_MAX_BYTES];
	uint16_t pci;
	scan_si_begin(esp_timer_get_time() + INT64_C(120000000), (unsigned)entry, payload, sizeof(payload));
	g_n = scan_run(range, 1, CS_SHIFTS_WIDE, g_cells, SCAN_CELLS_MAX);
	int size = scan_si_finish(&khz, &pci);
	if (size <= 0) {
		P("siscan: %s\n", size == -ENOSPC ? "decoded payload exceeds the buffer" : "no SI payload decoded");
		return;
	}
	P("siscan: khz=%ld pci=%u entry=%ld bytes=%d\n", (long)khz, (unsigned)pci, entry, size);
	for (int i = 0; i < size; i += 32) {
		char hex[65];
		int nibbles = 0;
		for (int j = i; j < size && j < i + 32; ++j) {
			static const char digits[] = "0123456789abcdef";
			hex[nibbles++] = digits[payload[j] >> 4];
			hex[nibbles++] = digits[payload[j] & 15U];
		}
		hex[nibbles] = '\0';
		P("%s\n", hex);
	}
}

static void cmd_si_window(char **w, int n, bool positioning)
{
	unsigned long value[7];
	bool valid = n == 8;
	for (int i = 1; valid && i < n; ++i) {
		char *end;
		value[i - 1] = strtoul(w[i], &end, 10);
		valid = w[i][0] >= '0' && w[i][0] <= '9' && *end == '\0';
	}
	if (!valid || value[0] < 1840000 || value[0] > 2780000 || value[0] % 100 ||
	    value[1] > 503 || value[2] >= (1UL << 28) || value[3] > 5120 ||
	    value[4] >= value[3] || value[5] == 0 || value[5] > 40 ||
	    value[5] > value[3] - value[4] || value[6] == 0 || value[6] > 120000) {
		P("usage: %s KHZ PCI ECI PERIOD_MS START_MS WINDOW_MS TIMEOUT_MS\n", w[0]);
		return;
	}
	const unsigned period = (unsigned)value[3] / 80;
	if (period == 0 || (period & (period - 1)) || value[3] % 80) {
		P("%s: invalid SI period\n", w[0]);
		return;
	}
	const struct scan_si_window_request window = {
		.period_ms = (unsigned)value[3], .start_ms = (unsigned)value[4], .window_ms = (unsigned)value[5],
		.cell_id = (uint32_t)value[2], .physical_cell_id = (uint16_t)value[1],
	};
	int32_t khz = (int32_t)value[0];
	const int32_t range[1][2] = {{khz, khz}};
	uint16_t pci;
	uint8_t payload[SCAN_SI_MAX_BYTES];
	scan_si_window_begin(esp_timer_get_time() + (int64_t)value[6] * 1000, &window,
			     positioning, payload, sizeof(payload));
	g_n = scan_run(range, 1, CS_SHIFTS_WIDE, g_cells, SCAN_CELLS_MAX);
	const int size = scan_si_finish(&khz, &pci);
	if (size <= 0) {
		P("%s: %s\n", w[0], size == -ENOSPC ? "decoded payload exceeds the buffer" :
		  positioning ? "no positioning SI payload decoded" : "no SI payload decoded");
		return;
	}
	P("%s: khz=%ld pci=%u bytes=%d hex=", w[0], (long)khz, (unsigned)pci, size);
	for (int i = 0; i < size; i += 32) {
		static const char digits[] = "0123456789abcdef";
		char hex[65];
		int nibbles = 0;
		for (int j = i; j < size && j < i + 32; ++j) {
			hex[nibbles++] = digits[payload[j] >> 4];
			hex[nibbles++] = digits[payload[j] & 15U];
		}
		hex[nibbles] = '\0';
		P("%s", hex);
	}
	P("\n");
}

static void cmd_time(void)
{
	if (!g_time_valid) {
		P("time: no SIB16 anchor; run timescan <band | from MHz to MHz>\n");
		return;
	}
	int64_t elapsed_ms = (esp_timer_get_time() - g_time.monotonic_us) / 1000;
	P("time: unix_ms=%" PRId64 " anchor_unix_ms=%" PRId64 " elapsed_ms=%" PRId64 " (SIB16)\n",
	  g_time.unix_ms + elapsed_ms, g_time.unix_ms, elapsed_ms);
}

/* xtal: the stored crystal value; xtal clear: forget it (the next scan measures again). */
static void cmd_xtal(char **w, int n)
{
	int32_t ppb;
	if (n == 2 && !strcmp(w[1], "clear")) {
		g_stored = false;
		P("xtal: %s\n", board_xtal_clear() == 0 ? "cleared; the next scan measures it again" : "clear failed");
	} else if (board_xtal_load(&ppb) == 0) {
		P("xtal: %ld ppb (stored)\n", (long)ppb);
	} else {
		P("xtal: nothing stored yet; a scan that finds a cell measures it\n");
	}
}

/* The commands that need the radio or the scan buffers (scan_init). */
static bool needs_radio(const char *c)
{
	return !strcmp(c, "scan") || !strcmp(c, "timescan") || !strcmp(c, "siscan") || !strcmp(c, "pos") ||
	       !strcmp(c, "siwindow") || !strcmp(c, "lock") ||
	       !strcmp(c, "selftest") || !strcmp(c, "diag") || !strcmp(c, "gain");
}

static bool run(char **w, int n)
{
	if (g_start_rc != 0 && needs_radio(w[0])) { /* a failed start leaves the buffers NULL: say so, don't crash */
		P("%s: not available, the start failed (%d); see the lines printed after reset\n", w[0], g_start_rc);
		return true;
	}
	if (!strcmp(w[0], "scan") && n <= 3) cmd_scan(w, n);
	else if (!strcmp(w[0], "timescan")) cmd_timescan(w, n);
	else if (!strcmp(w[0], "siscan")) cmd_siscan(w, n);
	else if (!strcmp(w[0], "pos")) cmd_si_window(w, n, true);
	else if (!strcmp(w[0], "siwindow")) cmd_si_window(w, n, false);
	else if (!strcmp(w[0], "time") && n == 1) cmd_time();
	else if (!strcmp(w[0], "lock") && (n == 2 || n == 3))
		scan_lock(mhz_to_khz(w[1]), n == 3 ? atoi(w[2]) : -1, g_stored ? 3 : CS_SHIFTS_WIDE);
	else if (!strcmp(w[0], "xtal")) cmd_xtal(w, n);
	else if (!strcmp(w[0], "selftest")) scan_selftest();
	else if (!strcmp(w[0], "diag") && n == 2) { /* one raster point, every step printed; the crystal is not stored */
		const int32_t k = mhz_to_khz(w[1]), r[1][2] = {{k, k}};
		scan_diag = 1;
		P("diag: ppb %ld\n", (long)esp_sdr_get_freq_corr_ppb());
		g_n = scan_run(r, 1, CS_SHIFTS_WIDE, g_cells, SCAN_CELLS_MAX);
		scan_diag = 0;
		scan_print(g_cells, g_n);
	}
	else if (!strcmp(w[0], "gain") && n == 2) P("gain %s: %d\n", w[1], esp_sdr_rx_set_gain(atoi(w[1])));
	else if (!strcmp(w[0], "ppb") && n == 2) P("ppb %s: %d\n", w[1], esp_sdr_set_freq_corr_ppb(atoi(w[1])));
	else if (!strcmp(w[0], "heap"))
		P("heap int_free=%u int_min=%u stack_unused=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
		  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)uxTaskGetStackHighWaterMark(NULL));
	else return false;
	return true;
}

static int no_sim(const char *hex, size_t len) { (void)hex; (void)len; return -1; }
static bool sim_none(void) { return false; }
static const char *sim_clear(void) { return "no SIM in this firmware"; }

static void scan_task(void *arg)
{
	(void)arg;
	P("cell_scan %s idf %s reset=%d (receive only)\n", build_stamp, IDF_VER, (int)esp_reset_reason());
	int32_t ppb = 0;
	g_stored = board_xtal_load(&ppb) == 0;
	int rc = esp_sdr_set_freq_corr_ppb(ppb);
	if (rc == 0) rc = esp_sdr_init();
	if (rc == 0) rc = esp_sdr_rx_set_lpf(0);
	if (rc == 0) rc = esp_sdr_rx_set_gain(40);
	if (rc == 0) rc = scan_init();
	g_start_rc = rc;
	if (rc != 0) P("cell_scan: start failed (%d)\n", rc);
	else P("cell_scan: ready; crystal %ld ppb (%s). Commands: scan [band | from to], lock <MHz> [PCI], xtal [clear], "
	       "selftest, diag <MHz>, timescan <band | from to>, time, siscan <MHz> <entry>, pos, siwindow\n", (long)ppb,
	       g_stored ? "stored" : "not measured yet");
	static const struct lab_shell shell = {build_stamp, no_sim, sim_none, sim_clear, run};
	lab_shell_run(&shell);
}

void app_main(void)
{
	sdr_os_init();
	esp_log_set_vprintf(sdr_console_vprintf);
	if (xTaskCreatePinnedToCore(scan_task, "scan", 16384, NULL, 5, NULL, SCAN_CORE) != pdPASS)
		P("cell_scan: no memory for the task\n");
}
