/* eng_queue.c - the play queue. Plain data structure, no locks, no threads.
 * Items are kept in play order. Each one remembers its place in the unshuffled order, so
 * turning shuffle off is exact and needs no second list. */
#include "eng_int.h"

#include <stdlib.h>
#include <string.h>

static uint32_t rnd(eng_queue *q, uint32_t below)
{
    uint32_t x = q->rng ? q->rng : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    q->rng = x;
    return (uint32_t)(((uint64_t)x * below) >> 32);
}

void eng_q_free(eng_queue *q)
{
    free(q->it);
    q->it = NULL;
    q->n = q->cap = 0;
}

static int reserve(eng_queue *q, int n)
{
    eng_item *p;
    int cap = q->cap ? q->cap : 64;
    if (n > ENG_QUEUE_MAX) return CORE_ERR_NOSPC;
    if (n <= q->cap) return CORE_OK;
    while (cap < n) cap *= 2;
    if (cap > ENG_QUEUE_MAX) cap = ENG_QUEUE_MAX;
    p = realloc(q->it, (size_t)cap * sizeof *p);
    if (!p) return CORE_ERR_NOMEM;
    q->it = p;
    q->cap = cap;
    return CORE_OK;
}

int eng_q_set(eng_queue *q, const core_id *ids, int n)
{
    int i, r;
    if (n < 0 || (n > 0 && !ids)) return CORE_ERR_ARG;
    if ((r = reserve(q, n)) < 0) return r;
    for (i = 0; i < n; i++) {
        q->it[i].id = ids[i];
        q->it[i].orig = (uint32_t)i;
    }
    q->n = n;
    q->shuffled = 0;
    return CORE_OK;
}

int eng_q_insert(eng_queue *q, const core_id *ids, int n, int at, const eng_refs *r)
{
    int i, e;
    uint32_t o;
    if (n < 0 || (n > 0 && !ids) || at < 0 || at > q->n) return CORE_ERR_ARG;
    if (n == 0) return CORE_OK;
    if (n > ENG_QUEUE_MAX - q->n) return CORE_ERR_NOSPC;
    if ((e = reserve(q, q->n + n)) < 0) return e;
    /* Unshuffled they belong behind the item they follow now. At the end: at the end. */
    o = at == q->n ? (uint32_t)q->n : at > 0 ? q->it[at - 1].orig + 1u : 0u;
    for (i = 0; i < q->n; i++)
        if (q->it[i].orig >= o) q->it[i].orig += (uint32_t)n;
    memmove(q->it + at + n, q->it + at, (size_t)(q->n - at) * sizeof *q->it);
    for (i = 0; i < n; i++) {
        q->it[at + i].id = ids[i];
        q->it[at + i].orig = o + (uint32_t)i;
    }
    q->n += n;
    for (i = 0; i < r->n; i++)
        if (*r->ix[i] >= at) *r->ix[i] += n;
    return CORE_OK;
}

int eng_q_remove(eng_queue *q, int index, const eng_refs *r)
{
    int i;
    uint32_t o;
    if (index < 0 || index >= q->n) return CORE_ERR_ARG;
    o = q->it[index].orig;
    memmove(q->it + index, q->it + index + 1, (size_t)(q->n - index - 1) * sizeof *q->it);
    q->n--;
    for (i = 0; i < q->n; i++)
        if (q->it[i].orig > o) q->it[i].orig--;
    for (i = 0; i < r->n; i++) {
        if (*r->ix[i] == index) *r->ix[i] = -1;
        else if (*r->ix[i] > index) --*r->ix[i];
    }
    return CORE_OK;
}

int eng_q_move(eng_queue *q, int from, int to, const eng_refs *r)
{
    eng_item t;
    int i;
    if (from < 0 || from >= q->n || to < 0 || to >= q->n) return CORE_ERR_ARG;
    if (from == to) return CORE_OK;
    t = q->it[from];
    if (from < to) memmove(q->it + from, q->it + from + 1, (size_t)(to - from) * sizeof t);
    else           memmove(q->it + to + 1, q->it + to, (size_t)(from - to) * sizeof t);
    q->it[to] = t;
    if (!q->shuffled)
        for (i = from < to ? from : to; i <= (from < to ? to : from); i++) q->it[i].orig = (uint32_t)i;
    for (i = 0; i < r->n; i++) {
        int32_t *x = r->ix[i];
        if (*x == from) *x = to;
        else if (from < to && *x > from && *x <= to) --*x;
        else if (from > to && *x >= to && *x < from) ++*x;
    }
    return CORE_OK;
}

/* Swaps two items and follows the references. */
static void swap(eng_queue *q, int a, int b, const eng_refs *r)
{
    eng_item t;
    int i;
    if (a == b) return;
    t = q->it[a]; q->it[a] = q->it[b]; q->it[b] = t;
    for (i = 0; i < r->n; i++) {
        if (*r->ix[i] == a) *r->ix[i] = b;
        else if (*r->ix[i] == b) *r->ix[i] = a;
    }
}

void eng_q_shuffle(eng_queue *q, const int32_t *pin, int n_pin, const eng_refs *r)
{
    int32_t p[3];
    eng_refs all = *r;
    int i, done = 0;
    if (n_pin > 3) n_pin = 3;
    for (i = 0; i < n_pin; i++) {  /* the pins move too while others are put in place */
        p[i] = pin[i];
        if (all.n < (int)(sizeof all.ix / sizeof all.ix[0])) all.ix[all.n++] = &p[i];
    }
    for (i = 0; i < n_pin; i++)
        if (p[i] >= done && p[i] < q->n) swap(q, done++, p[i], &all);
    for (i = q->n - 1; i > done; i--) swap(q, i, done + (int)rnd(q, (uint32_t)(i - done + 1)), r);
    q->shuffled = 1;
}

void eng_q_unshuffle(eng_queue *q, const eng_refs *r)
{
    int i;
    for (i = 0; i < r->n; i++)
        if (*r->ix[i] >= 0 && *r->ix[i] < q->n) *r->ix[i] = (int32_t)q->it[*r->ix[i]].orig;
    for (i = 0; i < q->n; i++)
        while (q->it[i].orig != (uint32_t)i) {
            uint32_t o = q->it[i].orig;
            eng_item t = q->it[o];
            q->it[o] = q->it[i];
            q->it[i] = t;
        }
    q->shuffled = 0;
}

int eng_q_next(const eng_queue *q, int i, eng_repeat rep, int user)
{
    if (q->n <= 0) return -1;
    if (rep == ENG_REPEAT_ONE && !user) return i >= 0 && i < q->n ? i : -1;
    if (i + 1 < q->n) return i + 1;
    return rep != ENG_REPEAT_OFF ? 0 : -1;
}

int eng_q_prev(const eng_queue *q, int i, eng_repeat rep)
{
    if (q->n <= 0) return -1;
    if (i > 0) return i - 1;
    return rep != ENG_REPEAT_OFF ? q->n - 1 : 0;
}
