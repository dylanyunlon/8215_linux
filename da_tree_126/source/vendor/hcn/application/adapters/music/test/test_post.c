#include "music_post.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PRODUCERS 8
#define PER_PRODUCER 20000

typedef struct {
    int producer;
    int seq;
} item_t;

static int g_next[PRODUCERS];
static int g_total;
static int g_fail;
static int g_order_violations;

static void run_item(void *ctx)
{
    item_t *it = (item_t *)ctx;
    if (it->seq != g_next[it->producer])
        g_order_violations++;
    g_next[it->producer] = it->seq + 1;
    g_total++;
    free(it);
}

static void *producer(void *arg)
{
    int p = (int)(intptr_t)arg, i;
    for (i = 0; i < PER_PRODUCER; i++) {
        item_t *it = (item_t *)malloc(sizeof(*it));
        it->producer = p;
        it->seq = i;
        if (!music_post(run_item, it)) {
            g_fail++;
            free(it);
        }
    }
    return NULL;
}

#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void)
{
    pthread_t th[PRODUCERS];
    int i, checks = 0, drained = 0;

    CHECK(music_post_drain() == 0);
    CHECK(!music_post(NULL, NULL));

    for (i = 0; i < PRODUCERS; i++)
        pthread_create(&th[i], NULL, producer, (void *)(intptr_t)i);
    while (g_total < PRODUCERS * PER_PRODUCER)
        drained += music_post_drain();
    for (i = 0; i < PRODUCERS; i++)
        pthread_join(th[i], NULL);
    drained += music_post_drain();

    CHECK(g_fail == 0);
    CHECK(g_total == PRODUCERS * PER_PRODUCER);
    CHECK(drained == PRODUCERS * PER_PRODUCER);
    CHECK(g_order_violations == 0);
    for (i = 0; i < PRODUCERS; i++)
        CHECK(g_next[i] == PER_PRODUCER);
    CHECK(music_post_drain() == 0);

    printf("POST TESTS PASS (%d checks, %d items)\n", checks, g_total);
    return 0;
}
