// SPDX-License-Identifier: LGPL-2.1-or-later
/*
 * Copyright (C) 2019-2021 Paul Cercueil <paul@crapouillou.net>
 */

#include "lightrec-config.h"
#include "lightrec-private.h"
#include "memmanager.h"
#include "tlsf/tlsf.h"

#include <lightning.h>
#include <retro_atomic.h>
#include <stdlib.h>
#include <string.h>
#if ENABLE_THREADED_COMPILER
#include <rthreads/rthreads.h>
#endif

/* Heaps: one TLSF pool per thread that allocates, made at init. A thread
 * allocates and frees in its own; a block freed on another thread goes on
 * its heap's inbox, lock-free, and the owner returns it on its next
 * allocation. Each block carries its size ahead of it, so a reallocation
 * never reads another thread's heap. */
#define HEAP_MAIN_SIZE   ((size_t)32 << 20)
#define HEAP_WORKER_SIZE ((size_t)16 << 20)
#define HEAP_MAX         (LIGHTREC_HEAP_THREADS + 1)
#define HEAP_PREFIX      16
#define TOUCH_SIZE       ((size_t)4 << 20)
#define TOUCH_PAGE       4096

/* Like malloc(), the heaps give addresses that are multiples of 8, which the
 * compiler goes by, and TLSF's are multiples of 4 where pointers have 32 bits.
 * It has 4 bytes between two blocks there: with sizes that are 4 more than a
 * multiple of 8 the blocks are all at the same distance from one, which the
 * start of the pool is chosen for (heap_add), and what blocks are split and
 * merged to has such a size again. */
#define HEAP_ODD_BLOCKS  (sizeof(void *) == 4)

static size_t heap_block_size(size_t size)
{
	size += HEAP_PREFIX;
	return HEAP_ODD_BLOCKS ? ((size + 3) & ~(size_t)7) + 4 : size;
}

struct lightrec_heap {
	char *base;
	size_t size;
	tlsf_t tlsf;
	retro_atomic_ptr_t inbox;
};

static struct lightrec_heap heaps[HEAP_MAX];
static unsigned int nb_heaps;
static retro_atomic_int_t heap_fallbacks;
#if ENABLE_THREADED_COMPILER
/* The thread of each compiler thread, published when it binds; any other
 * thread is the emulation thread and uses heap 0. */
static retro_atomic_ptr_t heap_thread[HEAP_MAX];
#endif

static struct lightrec_heap *heap_current(void)
{
#if ENABLE_THREADED_COMPILER
	unsigned int i;
	void *self;

	self = (void *)sthread_get_current_thread_id();
	for (i = 1; i < HEAP_MAX; i++)
		if (retro_atomic_load_acquire_ptr(&heap_thread[i]) == self)
			return i < nb_heaps ? &heaps[i] : NULL;
#endif
	return nb_heaps ? &heaps[0] : NULL;
}

static struct lightrec_heap *heap_owner(const void *p)
{
	unsigned int i;
	for (i = 0; i < nb_heaps; i++)
		if ((const char *)p >= heaps[i].base &&
		    (const char *)p < heaps[i].base + heaps[i].size)
			return &heaps[i];
	return NULL;
}

static void heap_drain(struct lightrec_heap *h)
{
	void *p;

	if (!retro_atomic_load_acquire_ptr(&h->inbox))
		return;
	p = retro_atomic_exchange_ptr(&h->inbox, NULL);
	while (p) {
		void *next = *(void **)p;
		tlsf_free(h->tlsf, p);
		p = next;
	}
}

static void *heap_alloc(size_t size)
{
	struct lightrec_heap *h = heap_current();
	char *p = NULL;

	if (h) {
		heap_drain(h);
		p = tlsf_malloc(h->tlsf, heap_block_size(size));
	}
	if (!p) {
		if (h)
			retro_atomic_fetch_add_int(&heap_fallbacks, 1);
		p = malloc(size + HEAP_PREFIX);
		if (!p)
			return NULL;
	}
	*(size_t *)p = size;
	return p + HEAP_PREFIX;
}

static void heap_free(void *ptr)
{
	char *p;
	struct lightrec_heap *owner;
	void *head;

	if (!ptr)
		return;
	p = (char *)ptr - HEAP_PREFIX;
	owner = heap_owner(p);
	if (!owner)
		free(p);
	else if (owner == heap_current())
		tlsf_free(owner->tlsf, p);
	else {
		do {
			head = retro_atomic_load_acquire_ptr(&owner->inbox);
			*(void **)p = head;
		} while (!retro_atomic_cas_ptr(&owner->inbox, head, p));
	}
}

static void *heap_realloc(void *ptr, size_t size)
{
	struct lightrec_heap *h = heap_current();
	char *p, *q;
	size_t old;

	if (!ptr)
		return heap_alloc(size);
	p = (char *)ptr - HEAP_PREFIX;
	if (h && heap_owner(p) == h) {
		q = tlsf_realloc(h->tlsf, p, heap_block_size(size));
		if (q) {
			*(size_t *)q = size;
			return q + HEAP_PREFIX;
		}
	}
	old = *(size_t *)p;
	q = heap_alloc(size);
	if (!q)
		return NULL;
	memcpy(q, ptr, old < size ? old : size);
	heap_free(ptr);
	return q;
}

/* The system gives a page of memory when it is first written to. Both the
 * heap and the code buffer are used from their start on: what a game comes to
 * use of them is written to here, when they are made, and not in the frames
 * that bring new code. */
void lightrec_touch_pages(void *mem, size_t size)
{
	volatile char *p = mem;
	size_t i;

	if (size > TOUCH_SIZE)
		size = TOUCH_SIZE;
	for (i = 0; i < size; i += TOUCH_PAGE)
		p[i] = 0;
}

static int heap_add(size_t size)
{
	struct lightrec_heap *h = &heaps[nb_heaps];
	h->base = malloc(size);
	if (!h->base)
		return -1;
	if (!nb_heaps)
		lightrec_touch_pages(h->base, size);
	if (HEAP_ODD_BLOCKS) {
		/* A block is 4 bytes after the start of the pool */
		char *pool = h->base + tlsf_size();
		size_t bytes;

		pool += (4 - (uintptr_t)pool) & 7;
		bytes = h->base + size - pool - tlsf_pool_overhead();
		h->tlsf = tlsf_create(h->base);
		if (h->tlsf && !tlsf_add_pool(h->tlsf, pool,
					      ((bytes - 4) & ~(size_t)7) + 4
					      + tlsf_pool_overhead()))
			h->tlsf = NULL;
	} else {
		h->tlsf = tlsf_create_with_pool(h->base, size);
	}
	if (!h->tlsf) {
		free(h->base);
		h->base = NULL;
		return -1;
	}
	h->size = size;
	retro_atomic_store_release_ptr(&h->inbox, NULL);
	nb_heaps++;
	return 0;
}

int lightrec_heap_init(void)
{
	if (nb_heaps)
		return 0;
	if (heap_add(HEAP_MAIN_SIZE))
		return -1;
	jit_set_memory_functions(heap_alloc, heap_realloc, heap_free);
	return 0;
}

/* A compiler thread without its heap shares none: it allocates from libc. */
void lightrec_heap_add_threads(unsigned int threads)
{
	while (threads-- && nb_heaps < HEAP_MAX)
		if (heap_add(HEAP_WORKER_SIZE))
			break;
}

void lightrec_heap_bind(unsigned int thread)
{
#if ENABLE_THREADED_COMPILER
	if (thread && thread < HEAP_MAX)
		retro_atomic_store_release_ptr(&heap_thread[thread],
				(void *)sthread_get_current_thread_id());
#endif
}

void lightrec_heap_deinit(void)
{
	unsigned int i;

	jit_set_memory_functions(NULL, NULL, NULL);
	for (i = 0; i < nb_heaps; i++) {
		tlsf_destroy(heaps[i].tlsf);
		free(heaps[i].base);
		heaps[i].base = NULL;
		heaps[i].size = 0;
	}
	nb_heaps = 0;
#if ENABLE_THREADED_COMPILER
	for (i = 0; i < HEAP_MAX; i++)
		retro_atomic_store_release_ptr(&heap_thread[i], NULL);
#endif
}

unsigned long lightrec_heap_fallbacks(void)
{
	return (unsigned long)retro_atomic_load_acquire_int(&heap_fallbacks);
}

#if ENABLE_THREADED_COMPILER
#include <stdatomic.h>

static atomic_uint lightrec_bytes[MEM_TYPE_END];

void lightrec_register(enum mem_type type, unsigned int len)
{
	atomic_fetch_add(&lightrec_bytes[type], len);
}

void lightrec_unregister(enum mem_type type, unsigned int len)
{
	atomic_fetch_sub(&lightrec_bytes[type], len);
}

unsigned int lightrec_get_mem_usage(enum mem_type type)
{
	return atomic_load(&lightrec_bytes[type]);
}

#else /* ENABLE_THREADED_COMPILER */

static unsigned int lightrec_bytes[MEM_TYPE_END];

void lightrec_register(enum mem_type type, unsigned int len)
{
	lightrec_bytes[type] += len;
}

void lightrec_unregister(enum mem_type type, unsigned int len)
{
	lightrec_bytes[type] -= len;
}

unsigned int lightrec_get_mem_usage(enum mem_type type)
{
	return lightrec_bytes[type];
}
#endif /* ENABLE_THREADED_COMPILER */

unsigned int lightrec_get_total_mem_usage(void)
{
	unsigned int i, count;

	for (i = 0, count = 0; i < MEM_TYPE_END; i++)
		count += lightrec_get_mem_usage((enum mem_type)i);

	return count;
}

void * lightrec_malloc(struct lightrec_state *state,
		       enum mem_type type, unsigned int len)
{
	void *ptr;

	ptr = heap_alloc(len);
	if (!ptr)
		return NULL;

	lightrec_register(type, len);

	return ptr;
}

void * lightrec_calloc(struct lightrec_state *state,
		       enum mem_type type, unsigned int len)
{
	void *ptr;

	ptr = heap_alloc(len);
	if (!ptr)
		return NULL;
	memset(ptr, 0, len);

	lightrec_register(type, len);

	return ptr;
}

void lightrec_free(struct lightrec_state *state,
		   enum mem_type type, unsigned int len, void *ptr)
{
	lightrec_unregister(type, len);
	heap_free(ptr);
}

float lightrec_get_average_ipi(void)
{
	unsigned int code_mem = lightrec_get_mem_usage(MEM_FOR_CODE);
	unsigned int native_mem = lightrec_get_mem_usage(MEM_FOR_MIPS_CODE);

	return native_mem ? (float)code_mem / (float)native_mem : 0.0f;
}
