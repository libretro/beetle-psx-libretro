/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2020-2021 Paul Cercueil <paul@crapouillou.net>
 */

/* libretro: the reaper is now private to the emulation thread. Workers
 * no longer touch the code LUT, the block cache or the reap list (their
 * results are installed by the emulation thread, see recompiler.c), so
 * there is nothing to lock and nothing to pause. A reap job that cannot
 * run yet - a block still held by a worker - re-adds itself and runs on
 * the next pass instead of waiting. */
#include "blockcache.h"
#include "debug.h"
#include "lightrec-private.h"
#include "memmanager.h"
#include "recompiler.h"
#include "slist.h"
#include "reaper.h"

#include <errno.h>
#include <stdbool.h>

/* Jobs come from a pool made with the reaper; the heap is only used
 * past REAPER_POOL jobs in one pass. */
#ifndef REAPER_POOL
#define REAPER_POOL 512
#endif

struct reaper_elm {
	reap_func_t func;
	void *data;
	struct block *block;	/* job on a block, see reap_queued */
	struct slist_elm slist;
};

struct reaper {
	struct lightrec_state *state;
	struct slist_elm reap_list;
	struct slist_elm free_list;
	struct reaper_elm pool[REAPER_POOL];
};

struct reaper *lightrec_reaper_init(struct lightrec_state *state)
{
	struct reaper *reaper;
	unsigned int i;

	reaper = lightrec_malloc(state, MEM_FOR_LIGHTREC, sizeof(*reaper));
	if (!reaper) {
		pr_err("Cannot create reaper: Out of memory\n");
		return NULL;
	}

	reaper->state = state;
	slist_init(&reaper->reap_list);
	slist_init(&reaper->free_list);
	for (i = 0; i < REAPER_POOL; i++)
		slist_append(&reaper->free_list, &reaper->pool[i].slist);

	return reaper;
}

void lightrec_reaper_destroy(struct reaper *reaper)
{
	/* Deferred frees re-add themselves while a worker holds the block;
	 * the workers are joined by now, so a pass drains everything. */
	while (!slist_empty(&reaper->reap_list))
		lightrec_reaper_reap(reaper);

	lightrec_free(reaper->state, MEM_FOR_LIGHTREC, sizeof(*reaper), reaper);
}

static bool reaper_elm_pooled(const struct reaper *reaper,
			      const struct reaper_elm *elm)
{
	return elm >= reaper->pool && elm < reaper->pool + REAPER_POOL;
}

static int reaper_push(struct reaper *reaper, reap_func_t f, void *data,
		       struct block *block)
{
	struct reaper_elm *reaper_elm;
	struct slist_elm *elm = slist_first(&reaper->free_list);

	if (elm) {
		slist_remove_next(&reaper->free_list);
		reaper_elm = container_of(elm, struct reaper_elm, slist);
	} else {
		reaper_elm = lightrec_malloc(reaper->state, MEM_FOR_LIGHTREC,
					     sizeof(*reaper_elm));
		if (!reaper_elm) {
			pr_err("Cannot add reaper entry: Out of memory\n");
			return -ENOMEM;
		}
	}

	reaper_elm->func = f;
	reaper_elm->data = data;
	reaper_elm->block = block;
	slist_append(&reaper->reap_list, &reaper_elm->slist);

	return 0;
}

/* Each job's data is unique by construction (an old jit state or
 * function, an opcode list, the one LUT reset or flush): no lookup */
int lightrec_reaper_add(struct reaper *reaper, reap_func_t f, void *data)
{
	return reaper_push(reaper, f, data, NULL);
}

int lightrec_reaper_add_block(struct reaper *reaper, reap_func_t f,
			      struct block *block)
{
	if (block->reap_queued)
		return 0;

	if (reaper_push(reaper, f, block, block))
		return -ENOMEM;

	block->reap_queued = 1;
	return 0;
}

void lightrec_reaper_reap(struct reaper *reaper)
{
	struct reaper_elm *reaper_elm;
	struct slist_elm *elm, pending;
	reap_func_t func;
	void *data;

	/* This function runs on every exit from the execution loop, and
	 * the list is empty the vast majority of the time. */
	if (slist_empty(&reaper->reap_list))
		return;

	/* Take the current list: a job that defers itself lands on the
	 * fresh one and waits for the next pass rather than spinning here. */
	pending.next = reaper->reap_list.next;
	slist_init(&reaper->reap_list);

	while (!!(elm = slist_first(&pending))) {
		slist_remove_next(&pending);

		reaper_elm = container_of(elm, struct reaper_elm, slist);
		func = reaper_elm->func;
		data = reaper_elm->data;

		/* Free the entry first: the job may queue its block again */
		if (reaper_elm->block)
			reaper_elm->block->reap_queued = 0;
		if (reaper_elm_pooled(reaper, reaper_elm))
			slist_append(&reaper->free_list, &reaper_elm->slist);
		else
			lightrec_free(reaper->state, MEM_FOR_LIGHTREC,
				      sizeof(*reaper_elm), reaper_elm);

		(*func)(reaper->state, data);
	}

	/* Hand the code freed above to its owners without waiting for a
	 * batch to fill. */
	if (ENABLE_THREADED_COMPILER && reaper->state->rec)
		lightrec_rec_code_free_flush(reaper->state->rec);
}
