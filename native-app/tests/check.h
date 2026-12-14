// Tiny shared test macros (owned by core-json-ytm; other tests may include it).
#ifndef YT_CHECK_H
#define YT_CHECK_H
#include <stdio.h>
#include <string.h>
#include "../core/ytstr.h"
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { g_n++; yt::Str _a(a), _b(b); if (_a != _b) { g_fail++; \
    printf("FAIL %s:%d: %s == %s\n  got:  %s\n  want: %s\n", __FILE__, __LINE__, #a, #b, _a.c_str(), _b.c_str()); } } while (0)
#define TEST_DONE(name) do { printf("%s: %d checks, %d failed\n", name, g_n, g_fail); return g_fail ? 1 : 0; } while (0)
#endif
