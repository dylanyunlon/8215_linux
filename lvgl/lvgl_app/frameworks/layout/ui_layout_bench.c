#include "ui_layout_internal.h"

#include <stdlib.h>
#include <string.h>

static void bench_copy_error(char *err, size_t err_cap, const char *message)
{
    if (err != NULL && err_cap > 0u) {
        (void)snprintf(err, err_cap, "%s", message);
    }
}

static int bench_one_json(const char *path, const ui_layout_resolver_t *resolver, double *parse_ms,
                          double *instantiate_ms, uint32_t *input_bytes, uint32_t *node_count,
                          uint32_t *peak_bytes)
{
    ui_layout_t *layout;
    ui_layout_stats_t stats;
    char err[224];
    lv_obj_t *root;

    err[0] = '\0';
    layout = ui_layout_load_json_file(path, resolver, err, sizeof(err));
    if (layout == NULL) {
        return -1;
    }
    root = ui_layout_instantiate(layout);
    if (root == NULL) {
        ui_layout_destroy(layout);
        return -1;
    }
    ui_layout_get_stats(layout, &stats);
    *parse_ms += (double)stats.parse_us / 1000.0;
    *instantiate_ms += (double)stats.instantiate_us / 1000.0;
    *input_bytes = stats.input_bytes;
    *node_count = stats.node_count;
    if (stats.ram_peak_bytes > *peak_bytes) {
        *peak_bytes = stats.ram_peak_bytes;
    }
    ui_layout_reset_instantiate(layout);
    ui_layout_destroy(layout);
    return 0;
}

static int bench_one_uib(const char *path, const ui_layout_resolver_t *resolver, double *load_ms,
                         double *instantiate_ms, uint32_t *input_bytes, uint32_t *node_count,
                         uint32_t *peak_bytes)
{
    ui_layout_t *layout;
    ui_layout_stats_t stats;
    char err[224];
    lv_obj_t *root;

    err[0] = '\0';
    layout = ui_layout_load_uib_file(path, resolver, err, sizeof(err));
    if (layout == NULL) {
        return -1;
    }
    root = ui_layout_instantiate(layout);
    if (root == NULL) {
        ui_layout_destroy(layout);
        return -1;
    }
    ui_layout_get_stats(layout, &stats);
    *load_ms += (double)stats.load_us / 1000.0;
    *instantiate_ms += (double)stats.instantiate_us / 1000.0;
    *input_bytes = stats.input_bytes;
    *node_count = stats.node_count;
    if (stats.ram_peak_bytes > *peak_bytes) {
        *peak_bytes = stats.ram_peak_bytes;
    }
    ui_layout_reset_instantiate(layout);
    ui_layout_destroy(layout);
    return 0;
}

int ui_layout_benchmark_files(const char *json_path, const char *uib_path,
                              const ui_layout_resolver_t *resolver, uint32_t rounds,
                              ui_layout_bench_result_t *out, char *err, size_t err_cap)
{
    double json_parse_ms = 0.0;
    double uib_load_ms = 0.0;
    double json_instantiate_ms = 0.0;
    double uib_instantiate_ms = 0.0;
    ui_layout_t *layout;
    ui_layout_stats_t stats;
    uint64_t start;
    volatile uint32_t sink = 0u;
    char local_error[224];

    if (json_path == NULL || uib_path == NULL || out == NULL || rounds == 0u) {
        bench_copy_error(err, err_cap, "invalid benchmark arguments");
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->rounds = rounds;

    if (bench_one_json(json_path, resolver, &json_parse_ms, &json_instantiate_ms, &out->json_bytes,
                       &out->node_count, &out->json_peak_bytes) != 0 ||
        bench_one_uib(uib_path, resolver, &uib_load_ms, &uib_instantiate_ms, &out->uib_bytes,
                      &out->node_count, &out->uib_peak_bytes) != 0) {
        bench_copy_error(err, err_cap, "benchmark warmup failed");
        return -1;
    }

    for (uint32_t i = 0u; i < rounds; i++) {
        if (bench_one_json(json_path, resolver, &json_parse_ms, &json_instantiate_ms,
                           &out->json_bytes, &out->node_count, &out->json_peak_bytes) != 0) {
            bench_copy_error(err, err_cap, "JSON benchmark failed");
            return -1;
        }
        if (bench_one_uib(uib_path, resolver, &uib_load_ms, &uib_instantiate_ms, &out->uib_bytes,
                          &out->node_count, &out->uib_peak_bytes) != 0) {
            bench_copy_error(err, err_cap, "UIB benchmark failed");
            return -1;
        }
    }

    out->json_parse_ms = json_parse_ms / (double)(rounds + 1u);
    out->json_instantiate_ms = json_instantiate_ms / (double)(rounds + 1u);
    out->uib_load_ms = uib_load_ms / (double)(rounds + 1u);
    out->uib_instantiate_ms = uib_instantiate_ms / (double)(rounds + 1u);
    out->json_open_ms = out->json_parse_ms + out->json_instantiate_ms;
    out->uib_open_ms = out->uib_load_ms + out->uib_instantiate_ms;

    layout = ui_layout_load_json_file(json_path, resolver, local_error, sizeof(local_error));
    if (layout == NULL) {
        bench_copy_error(err, err_cap, local_error);
        return -1;
    }
    if (ui_layout_instantiate(layout) == NULL) {
        (void)snprintf(local_error, sizeof(local_error), "%s", ui_layout_error(layout));
        ui_layout_destroy(layout);
        bench_copy_error(err, err_cap, local_error);
        return -1;
    }
    ui_layout_get_stats(layout, &stats);
    out->ram_retained_bytes = stats.ram_retained_bytes;
    if (layout->node_count > 1u) {
        uint32_t lookup_index = layout->node_count - 1u;
        const char *id = layout->nodes[lookup_index].id;
        uint32_t iterations = 200000u;

        start = ui_layout_now_us();
        for (uint32_t i = 0u; i < iterations; i++) {
            sink += (uint32_t)(uintptr_t)ui_layout_node_at(layout, lookup_index);
        }
        out->numeric_lookup_ns =
            ((double)(ui_layout_now_us() - start) * 1000.0) / (double)iterations;

        start = ui_layout_now_us();
        for (uint32_t i = 0u; i < iterations; i++) {
            sink += (uint32_t)(uintptr_t)ui_layout_find(layout, id);
        }
        out->string_lookup_ns =
            ((double)(ui_layout_now_us() - start) * 1000.0) / (double)iterations;
    }
    ui_layout_reset_instantiate(layout);
    ui_layout_destroy(layout);
    (void)sink;

    return 0;
}

void ui_layout_benchmark_report(const ui_layout_bench_result_t *result, FILE *report)
{
    if (result == NULL || report == NULL) {
        return;
    }
    (void)fprintf(report,
                  "backend,rounds,node_count,json_bytes,uib_bytes,c_instantiate_ms,c_open_ms,"
                  "json_parse_ms,uib_load_ms,json_instantiate_ms,uib_instantiate_ms,"
                  "json_open_ms,uib_open_ms,numeric_lookup_ns,string_lookup_ns,"
                  "json_peak_bytes,uib_peak_bytes,ram_retained_bytes\n");
    (void)fprintf(report,
                  "c+json+uib,%u,%u,%u,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
                  "%.1f,%.1f,%u,%u,%u\n",
                  (unsigned)result->rounds, (unsigned)result->node_count,
                  (unsigned)result->json_bytes, (unsigned)result->uib_bytes,
                  result->c_instantiate_ms, result->c_open_ms, result->json_parse_ms,
                  result->uib_load_ms, result->json_instantiate_ms, result->uib_instantiate_ms,
                  result->json_open_ms, result->uib_open_ms, result->numeric_lookup_ns,
                  result->string_lookup_ns, (unsigned)result->json_peak_bytes,
                  (unsigned)result->uib_peak_bytes, (unsigned)result->ram_retained_bytes);
    (void)fflush(report);
}
