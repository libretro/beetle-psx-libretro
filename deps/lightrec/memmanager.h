/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2019-2021 Paul Cercueil <paul@crapouillou.net>
 */

#ifndef __MEMMANAGER_H__
#define __MEMMANAGER_H__

#include "lightrec.h"

enum mem_type {
	MEM_FOR_CODE,
	MEM_FOR_MIPS_CODE,
	MEM_FOR_IR,
	MEM_FOR_LIGHTREC,
	MEM_TYPE_END,
};

void * lightrec_malloc(struct lightrec_state *state,
		       enum mem_type type, unsigned int len);
void * lightrec_calloc(struct lightrec_state *state,
		       enum mem_type type, unsigned int len);
void lightrec_free(struct lightrec_state *state,
		   enum mem_type type, unsigned int len, void *ptr);

/* Lightrec's and GNU lightning's allocations come from heaps made here at
 * init, one for the emulation thread and one per compiler thread (bound
 * with lightrec_heap_bind), so compiling in play allocates nothing. */
int lightrec_heap_init(void);
/* Have the system give the first pages of it, a game's share, now */
void lightrec_touch_pages(void *mem, size_t size);
/* Compiler threads one heap each can serve */
#define LIGHTREC_HEAP_THREADS 15
void lightrec_heap_add_threads(unsigned int threads);
void lightrec_heap_bind(unsigned int thread);
void lightrec_heap_deinit(void);
/* Allocations the heaps could not serve and libc did */
unsigned long lightrec_heap_fallbacks(void);

void lightrec_register(enum mem_type type, unsigned int len);
void lightrec_unregister(enum mem_type type, unsigned int len);

unsigned int lightrec_get_mem_usage(enum mem_type type);
unsigned int lightrec_get_total_mem_usage(void);
float lightrec_get_average_ipi(void);

#endif /* __MEMMANAGER_H__ */
