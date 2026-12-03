#include "music_search.h"
#include "music_pinyin.h"
#include "music_logic.h"

#include <string.h>

int music_search_normalize(const char *in, char *out, size_t out_size)
{
    size_t n = 0;
    if (out_size == 0) return 0;
    for (; in && *in && n + 1 < out_size; in++) {
        unsigned char c = (unsigned char)*in;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[n++] = (char)c;
    }
    out[n] = 0;
    return (int)n;
}

static bool ci_contains(const char *hay, const char *needle)
{
    size_t nl = strlen(needle), i, j;
    if (nl == 0) return false;
    for (i = 0; hay[i]; i++) {
        for (j = 0; j < nl; j++) {
            unsigned char a = (unsigned char)hay[i + j], b = (unsigned char)needle[j];
            if (a == 0) return false;
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
            if (a != b) break;
        }
        if (j == nl) return true;
    }
    return false;
}

static bool field_matches(const char *field, const char *raw, const char *query)
{
    if (field == NULL || field[0] == 0) return false;
    if (ci_contains(field, raw)) return true;
    return query[0] != 0 && music_pinyin_match(field, query);
}

bool music_search_track_matches(const hcn_music_mw_track_t *t, const char *raw, const char *query)
{
    const char *slash = strrchr(t->path, '/');
    const char *filename = slash ? slash + 1 : t->path;
    return field_matches(t->title, raw, query) || field_matches(t->artist, raw, query) ||
           field_matches(t->album, raw, query) || field_matches(filename, raw, query);
}

int music_search_run_with(int total, music_search_get_fn get, void *ctx, const char *raw_in, int *out, int max, bool *truncated)
{
    char raw[128], query[128];
    hcn_music_mw_track_t t;
    size_t a = 0, b;
    int n = 0, i;

    if (truncated) *truncated = false;
    if (raw_in == NULL || get == NULL || total <= 0 || max <= 0) return 0;

    while (raw_in[a] == ' ') a++;
    b = strlen(raw_in);
    while (b > a && raw_in[b - 1] == ' ') b--;
    if (b <= a) return 0;
    if (b - a >= sizeof raw) b = a + sizeof raw - 1;
    memcpy(raw, raw_in + a, b - a); raw[b - a] = 0;
    music_search_normalize(raw, query, sizeof query);

    for (i = 0; i < total; i++) {
        if (!get(ctx, i, &t)) continue;
        if (!music_search_track_matches(&t, raw, query)) continue;
        if (n >= max) { if (truncated) *truncated = true; break; }
        out[n++] = i;
    }
    return n;
}

static bool query_get(void *ctx, int index, hcn_music_mw_track_t *out)
{
    return hcn_music_mw_query_get((hcn_music_mw_query_t *)ctx, index, out) == HCN_MUSIC_MW_OK;
}

int music_search_run(hcn_music_mw_query_t *all, const char *raw, int *out, int max, bool *truncated)
{
    int total = all ? hcn_music_mw_query_count(all) : 0;
    return music_search_run_with(total, query_get, all, raw, out, max, truncated);
}
