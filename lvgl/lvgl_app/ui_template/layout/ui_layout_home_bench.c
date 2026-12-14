/**
 * @file ui_layout_home_bench.c
 * @brief C/JSON/UIB benchmark for the Home page.
 *
 * The C baseline calls home_page_create() for timing only; layout page
 * modules do not use home_page_t.
 */

#include "ui_layout_home.h"

#include "ui_objects.h"
#include "ui_layout_page.h"
#include "ui_layout_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef HCN_LAYOUT_SOURCE_DIR
#define HCN_LAYOUT_SOURCE_DIR "hcn_application/ui_resources/layout/src"
#endif
#ifndef HCN_LAYOUT_GENERATED_DIR
#define HCN_LAYOUT_GENERATED_DIR "hcn_application/ui_resources/layout/generated/layout"
#endif

static unsigned home_bench_rounds(void)
{
    const char *value = getenv("HCN_LAYOUT_BENCH");
    int rounds;

    if (value == NULL || value[0] == '\0' || strcmp(value, "0") == 0) {
        return 0u;
    }
    rounds = atoi(value);
    if (rounds <= 0) {
        rounds = 20;
    }
    if (rounds > 10000) {
        rounds = 10000;
    }
    return (unsigned)rounds;
}

static double home_bench_c_once(ui_manager_t *ui)
{
    uint64_t start = ui_layout_now_us();
    double elapsed_ms;

    home_page_create(ui);
    elapsed_ms = (double)(ui_layout_now_us() - start) / 1000.0;
    if (ui->home_page.obj != NULL && lv_obj_is_valid(ui->home_page.obj)) {
        lv_obj_delete(ui->home_page.obj);
    }
    memset(&ui->home_page, 0, sizeof(ui->home_page));
    return elapsed_ms;
}

static void home_bench_c(ui_manager_t *ui, unsigned rounds, ui_layout_bench_result_t *result)
{
    double total_ms = 0.0;

    for (unsigned i = 0u; i <= rounds; i++) {
        total_ms += home_bench_c_once(ui);
    }
    result->c_instantiate_ms = total_ms / (double)(rounds + 1u);
    result->c_open_ms = result->c_instantiate_ms;
}

void hcn_layout_home_benchmark(void *ui_ptr)
{
    unsigned rounds = home_bench_rounds();
    ui_manager_t *ui = (ui_manager_t *)ui_ptr;
    char json_path[1024];
    char uib_path[1024];
    char err[224];
    ui_layout_bench_result_t result;

    if (rounds == 0u || ui == NULL) {
        return;
    }
    (void)snprintf(json_path, sizeof(json_path), "%s/home.json", HCN_LAYOUT_SOURCE_DIR);
    (void)snprintf(uib_path, sizeof(uib_path), "%s/home.uib", HCN_LAYOUT_GENERATED_DIR);
    err[0] = '\0';
    (void)fprintf(stderr, "[layout] benchmark rounds=%u json=%s uib=%s\n", rounds, json_path,
                  uib_path);
    if (ui_layout_benchmark_files(json_path, uib_path, ui_layout_page_default_resolver(), rounds,
                                  &result, err, sizeof(err)) != 0) {
        (void)fprintf(stderr, "[layout] benchmark failed: %s\n", err);
        return;
    }
    home_bench_c(ui, rounds, &result);
    (void)fprintf(stderr, "[layout] C baseline instantiate=%.3f ms open=%.3f ms\n",
                  result.c_instantiate_ms, result.c_open_ms);
    ui_layout_benchmark_report(&result, stderr);
}
