/* Copyright (c) 2026. All rights reserved. */

#ifndef DARRAY_H
#define DARRAY_H

#include <stdlib.h>
#include <string.h>
#include <stdio.h>


#define DARRAY_DEFINE(TypeName, ElemType)                                      \
                                                                               \
typedef struct {                                                               \
    ElemType *items;                                                           \
    int       count;                                                           \
    int       capacity;                                                        \
} TypeName;                                                                    \
                                                                               \
                                               \
static inline int TypeName##_init(TypeName *a, int init_cap) {                 \
    if (init_cap <= 0) init_cap = 16;                                          \
    a->items = (ElemType *)calloc(init_cap, sizeof(ElemType));                 \
    if (!a->items) return -1;                                                  \
    a->count = 0;                                                              \
    a->capacity = init_cap;                                                    \
    return 0;                                                                  \
}                                                                              \
                                                                               \
                                                                   \
static inline void TypeName##_destroy(TypeName *a) {                           \
    if (a->items) { free(a->items); a->items = NULL; }                         \
    a->count = 0;                                                              \
    a->capacity = 0;                                                           \
}                                                                              \
                                                                               \
                                          \
static inline int TypeName##_ensure(TypeName *a) {                             \
    if (a->count < a->capacity) return 0;                                      \
    int new_cap = (a->capacity == 0) ? 16 : a->capacity * 2;                  \
    ElemType *p = (ElemType *)realloc(a->items,                                \
                                      (size_t)new_cap * sizeof(ElemType));     \
    if (!p) {                                                                  \
        fprintf(stderr, "[darray] realloc failed: %d->%d\n",                   \
                a->capacity, new_cap);                                         \
        return -1;                                                             \
    }                                                                          \
    memset(&p[a->capacity], 0,                                                 \
           (size_t)(new_cap - a->capacity) * sizeof(ElemType));                \
    a->items = p;                                                              \
    a->capacity = new_cap;                                                     \
    return 0;                                                                  \
}                                                                              \
                                                                               \
                                                 \
static inline int TypeName##_push(TypeName *a, const ElemType *elem) {         \
    if (TypeName##_ensure(a) != 0) return -1;                                  \
    memcpy(&a->items[a->count], (const void*)elem, sizeof(ElemType));          \
    a->count++;                                                                \
    return 0;                                                                  \
}                                                                              \
                                                                               \
                                                 \
static inline ElemType* TypeName##_get(TypeName *a, int idx) {                 \
    if (idx < 0 || idx >= a->count) return NULL;                               \
    return &a->items[idx];                                                     \
}                                                                              \
                                                                               \
                                       \
static inline int TypeName##_remove(TypeName *a, int idx) {                    \
    if (idx < 0 || idx >= a->count) return -1;                                 \
    if (idx < a->count - 1) {                                                  \
        memmove(&a->items[idx], &a->items[idx + 1],                            \
                (size_t)(a->count - idx - 1) * sizeof(ElemType));              \
    }                                                                          \
    a->count--;                                                                \
    memset(&a->items[a->count], 0, sizeof(ElemType));                          \
    return 0;                                                                  \
}                                                                              \
                                                                               \
                                                              \
static inline int TypeName##_pop(TypeName *a) {                                \
    if (a->count <= 0) return -1;                                              \
    a->count--;                                                                \
    memset(&a->items[a->count], 0, sizeof(ElemType));                          \
    return 0;                                                                  \
}                                                                              \
                                                                               \
                                     \
static inline void TypeName##_clear(TypeName *a) {                             \
    if (a->count > 0) {                                                        \
        memset(a->items, 0, (size_t)a->count * sizeof(ElemType));              \
    }                                                                          \
    a->count = 0;                                                              \
}                                                                              \
                                                                               \
                                   \
static inline int TypeName##_find(TypeName *a,                                 \
    int (*cmp)(const ElemType *elem, const void *key), const void *key) {      \
    int i;                                                                     \
    for (i = 0; i < a->count; i++) {                                           \
        if (cmp((const ElemType *)&a->items[i], key) == 0) return i;           \
    }                                                                          \
    return -1;                                                                 \
}                                                                              \
                                                                               \
                                                            \
static inline void TypeName##_sort(TypeName *a,                                \
    int (*cmp)(const void *, const void *)) {                                  \
    if (a->count > 1) {                                                        \
        qsort(a->items, (size_t)a->count, sizeof(ElemType), cmp);              \
    }                                                                          \
}

#define DARRAY_FOREACH(arr, ElemType, var)                                      \
    for (ElemType *var = (arr).items,                                           \
         *_end_##var = (arr).items + (arr).count;                              \
         var < _end_##var; var++)

#endif
