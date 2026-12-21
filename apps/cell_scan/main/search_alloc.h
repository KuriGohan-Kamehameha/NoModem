/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SEARCH_ALLOC_H_
#define SEARCH_ALLOC_H_

#include <stdlib.h>

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#if CONFIG_SPIRAM
#include "esp_heap_caps.h"
#endif
#endif

/* The synchronization FFT's CPU buffers need alignment and can use PSRAM. */
static inline void *search_alloc(size_t bytes)
{
#if defined(ESP_PLATFORM) && CONFIG_SPIRAM
	void *memory = heap_caps_aligned_alloc(16, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	return memory ? memory : heap_caps_aligned_alloc(16, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
	return aligned_alloc(16, bytes);
#endif
}

#endif
