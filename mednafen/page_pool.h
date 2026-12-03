#ifndef __MDFN_PAGE_POOL_H
#define __MDFN_PAGE_POOL_H

/* Fixed-size pages handed out from one block made at load or on a
 * resolution change, never during play. Pages come from a bump pointer
 * first, so the untouched rest of the block is never made resident, and
 * freed pages go on a list threaded through their first bytes. */

#include <stddef.h>
#include <stdlib.h>
#include <stdint.h>
#include <retro_inline.h>

struct page_pool
{
   uint8_t *base;
   void    *free_list;
   size_t   page_size;
   size_t   capacity;
   size_t   bumped;
   size_t   in_use;
};

static INLINE int page_pool_init(struct page_pool *pool,
      size_t page_size, size_t capacity)
{
   pool->page_size = (page_size + sizeof(void*) - 1)
         & ~(sizeof(void*) - 1);
   pool->capacity  = capacity;
   pool->bumped    = 0;
   pool->in_use    = 0;
   pool->free_list = NULL;
   pool->base      = capacity
         ? (uint8_t*)malloc(pool->page_size * capacity) : NULL;
   return pool->base != NULL;
}

static INLINE void page_pool_deinit(struct page_pool *pool)
{
   free(pool->base);
   pool->base      = NULL;
   pool->free_list = NULL;
   pool->capacity  = 0;
   pool->bumped    = 0;
   pool->in_use    = 0;
}

static INLINE void *page_pool_get(struct page_pool *pool)
{
   void *page = pool->free_list;
   if (page)
      pool->free_list = *(void**)page;
   else if (pool->bumped < pool->capacity)
      page = pool->base + pool->page_size * pool->bumped++;
   else
      return NULL;
   pool->in_use++;
   return page;
}

static INLINE void page_pool_put(struct page_pool *pool, void *page)
{
   *(void**)page   = pool->free_list;
   pool->free_list = page;
   pool->in_use--;
}

#endif
