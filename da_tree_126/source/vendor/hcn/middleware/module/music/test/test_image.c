#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hcn_music_mw.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_GIF
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS
#pragma GCC diagnostic ignored "-Wunused-function"
#define stbi_load_from_memory ref_load
#define stbi_info_from_memory ref_info
#define stbi_image_free ref_free
#define stbi__err ref__err
#include "stb_image.h"

void hcn_music_mw_free(void *p)
{
    free(p);
}

static int g_checks;
#define CHECK(c) do { g_checks++; if (!(c)) { printf("CHECK FAILED line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint8_t *slurp(const char *p, int *n)
{
    FILE *f = fopen(p, "rb");
    uint8_t *b;
    if (!f) { *n = 0; return NULL; }
    fseek(f, 0, SEEK_END);
    *n = (int)ftell(f);
    fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc((size_t)*n);
    if (fread(b, 1, (size_t)*n, f) != (size_t)*n) *n = 0;
    fclose(f);
    return b;
}

static void same_as_reference(const uint8_t *d, int n)
{
    int w = 0, h = 0, rw = 0, rh = 0, comp = 0;
    uint8_t *mine = NULL;
    uint8_t *ref;

    CHECK(hcn_music_mw_image_info(d, (size_t)n, &w, &h) == HCN_MUSIC_MW_OK);
    CHECK(hcn_music_mw_image_decode(d, (size_t)n, &mine, &rw, &rh) == HCN_MUSIC_MW_OK);
    CHECK(mine != NULL && rw == w && rh == h && w > 0 && h > 0);
    ref = ref_load(d, n, &rw, &rh, &comp, 4);
    CHECK(ref != NULL && rw == w && rh == h);
    CHECK(memcmp(mine, ref, (size_t)w * (size_t)h * 4) == 0);
    ref_free(ref);
    hcn_music_mw_free(mine);
}

static const uint8_t *g_shared;
static int g_shared_n, g_thread_bad;

static void *worker(void *arg)
{
    int i;
    (void)arg;
    for (i = 0; i < 40; i++) {
        int w = 0, h = 0;
        uint8_t *p = NULL;
        if (hcn_music_mw_image_decode(g_shared, (size_t)g_shared_n, &p, &w, &h) != HCN_MUSIC_MW_OK || !p || w <= 0 || h <= 0)
            __sync_fetch_and_add(&g_thread_bad, 1);
        hcn_music_mw_free(p);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    int i, n, w = 0, h = 0;
    uint8_t *p = (uint8_t *)0x1;
    uint8_t junk[64];
    pthread_t th[8];

    CHECK(argc >= 2);
    for (i = 1; i < argc; i++) {
        size_t l = strlen(argv[i]);
        uint8_t *d;
        if (l > 4 && (strcmp(argv[i] + l - 4, ".gif") == 0 || strcmp(argv[i] + l - 4, ".bmp") == 0)) continue;
        d = slurp(argv[i], &n);
        CHECK(d != NULL && n > 0);
        same_as_reference(d, n);
        free(d);
    }

    {
        const char *jpath = argv[1];
        uint8_t *jpg;
        for (i = 1; i < argc; i++) {
            size_t l = strlen(argv[i]);
            if (l > 4 && strcmp(argv[i] + l - 4, ".jpg") == 0 && strstr(argv[i], "a.jpg")) jpath = argv[i];
        }
        jpg = slurp(jpath, &n);
        uint8_t *dec = NULL;
        size_t k;

        CHECK(hcn_music_mw_image_decode(jpg, (size_t)n, &dec, &w, &h) == HCN_MUSIC_MW_OK);
        for (k = 0; k < (size_t)w * (size_t)h; k++) CHECK(dec[k * 4 + 3] == 255);
        hcn_music_mw_free(dec);

        CHECK(hcn_music_mw_image_info(NULL, (size_t)n, &w, &h) == HCN_MUSIC_MW_EINVAL);
        CHECK(hcn_music_mw_image_info(jpg, 0, &w, &h) == HCN_MUSIC_MW_EINVAL);
        CHECK(hcn_music_mw_image_info(jpg, (size_t)n, NULL, &h) == HCN_MUSIC_MW_EINVAL);
        CHECK(hcn_music_mw_image_info(jpg, (size_t)n, &w, NULL) == HCN_MUSIC_MW_EINVAL);
        CHECK(hcn_music_mw_image_info(jpg, (size_t)INT32_MAX + 1u, &w, &h) == HCN_MUSIC_MW_EINVAL);

        p = (uint8_t *)0x1;
        CHECK(hcn_music_mw_image_decode(NULL, (size_t)n, &p, &w, &h) == HCN_MUSIC_MW_EINVAL && p == NULL);
        p = (uint8_t *)0x1;
        CHECK(hcn_music_mw_image_decode(jpg, 0, &p, &w, &h) == HCN_MUSIC_MW_EINVAL && p == NULL);
        p = (uint8_t *)0x1;
        CHECK(hcn_music_mw_image_decode(jpg, (size_t)INT32_MAX + 1u, &p, &w, &h) == HCN_MUSIC_MW_EINVAL && p == NULL);
        p = (uint8_t *)0x1;
        CHECK(hcn_music_mw_image_decode(jpg, (size_t)n, &p, NULL, &h) == HCN_MUSIC_MW_EINVAL && p == NULL);
        CHECK(hcn_music_mw_image_decode(jpg, (size_t)n, NULL, &w, &h) == HCN_MUSIC_MW_EINVAL);

        memset(junk, 0x5a, sizeof junk);
        p = (uint8_t *)0x1;
        CHECK(hcn_music_mw_image_info(junk, sizeof junk, &w, &h) == HCN_MUSIC_MW_EDECODE);
        CHECK(hcn_music_mw_image_decode(junk, sizeof junk, &p, &w, &h) == HCN_MUSIC_MW_EDECODE && p == NULL);

        p = (uint8_t *)0x1;
        CHECK(hcn_music_mw_image_decode(jpg, 400, &p, &w, &h) == HCN_MUSIC_MW_EDECODE || (p != NULL && w > 0));
        hcn_music_mw_free(p == (uint8_t *)0x1 ? NULL : p);

        for (i = 1; i < argc; i++) {
            size_t l = strlen(argv[i]);
            if (l > 4 && (strcmp(argv[i] + l - 4, ".gif") == 0 || strcmp(argv[i] + l - 4, ".bmp") == 0)) {
                int fn;
                uint8_t *fd = slurp(argv[i], &fn);
                CHECK(fd != NULL && fn > 0);
                p = (uint8_t *)0x1;
                CHECK(hcn_music_mw_image_info(fd, (size_t)fn, &w, &h) == HCN_MUSIC_MW_EDECODE);
                CHECK(hcn_music_mw_image_decode(fd, (size_t)fn, &p, &w, &h) == HCN_MUSIC_MW_EDECODE && p == NULL);
                free(fd);
            }
        }

        g_shared = jpg;
        g_shared_n = n;
        for (i = 0; i < 8; i++) pthread_create(&th[i], NULL, worker, NULL);
        for (i = 0; i < 8; i++) pthread_join(th[i], NULL);
        CHECK(g_thread_bad == 0);
        free(jpg);
    }

    printf("IMAGE TESTS PASS (%d checks)\n", g_checks);
    return 0;
}
