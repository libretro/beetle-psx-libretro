/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2020-2021 Paul Cercueil <paul@crapouillou.net>
 */

#ifndef __LIGHTREC_REAPER_H__
#define __LIGHTREC_REAPER_H__

struct block;
struct lightrec_state;
struct reaper;

typedef void (*reap_func_t)(struct lightrec_state *state, void *);

struct reaper *lightrec_reaper_init(struct lightrec_state *state);
void lightrec_reaper_destroy(struct reaper *reaper);

int lightrec_reaper_add(struct reaper *reaper, reap_func_t f, void *data);
/* Same, for a job on a block: a block already queued is not queued again */
int lightrec_reaper_add_block(struct reaper *reaper, reap_func_t f,
			      struct block *block);
void lightrec_reaper_reap(struct reaper *reaper);

#endif /* __LIGHTREC_REAPER_H__ */
