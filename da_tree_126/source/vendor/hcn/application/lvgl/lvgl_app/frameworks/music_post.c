#include "music_post.h"

#include <pthread.h>
#include <stdlib.h>

typedef struct post_node {
    music_post_fn fn;
    void *ctx;
    struct post_node *next;
} post_node_t;

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static post_node_t *s_head;
static post_node_t *s_tail;

bool music_post(music_post_fn fn, void *ctx)
{
    post_node_t *n;

    if (!fn)
        return false;
    n = (post_node_t *)calloc(1, sizeof(*n));
    if (!n)
        return false;
    n->fn = fn;
    n->ctx = ctx;
    pthread_mutex_lock(&s_mu);
    if (s_tail)
        s_tail->next = n;
    else
        s_head = n;
    s_tail = n;
    pthread_mutex_unlock(&s_mu);
    return true;
}

int music_post_drain(void)
{
    post_node_t *list, *n;
    int count = 0;

    pthread_mutex_lock(&s_mu);
    list = s_head;
    s_head = s_tail = NULL;
    pthread_mutex_unlock(&s_mu);
    while (list) {
        n = list;
        list = list->next;
        n->fn(n->ctx);
        free(n);
        count++;
    }
    return count;
}
