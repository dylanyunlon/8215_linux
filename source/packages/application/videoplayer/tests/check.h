#ifndef CHECK_H
#define CHECK_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failed++; \
    fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); g_checks++; \
    if (_a != _b) { g_failed++; fprintf(stderr, "FAIL %s:%d %s=%lld %s=%lld\n", __FILE__, __LINE__, #a, _a, #b, _b); } } while (0)
#define CHECK_NEAR(a, b, tol) do { long long _a = (long long)(a), _b = (long long)(b); g_checks++; \
    if (_a < _b - (tol) || _a > _b + (tol)) { g_failed++; \
        fprintf(stderr, "FAIL %s:%d %s=%lld expected %lld +-%d\n", __FILE__, __LINE__, #a, _a, _b, (int)(tol)); } } while (0)
#define SLEEP_MS(n) usleep((n) * 1000)
#define REPORT() do { printf("%d checks, %d failed\n", g_checks, g_failed); return g_failed ? 1 : 0; } while (0)

#endif
