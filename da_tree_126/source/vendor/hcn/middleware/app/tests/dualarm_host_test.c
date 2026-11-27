/*
 * dualarm_host_test.c -- host 侧逻辑单测(不依赖板子/OS)
 *
 * 把 product 源码里 dualarm 模块的纯逻辑原样内联(注释标注来源文件+行号),
 * 去除对 osal/mw_pthread/mw_modules 的依赖, 用 host 断言验证:
 *   T1  16B 消息 header 编码/解码宏   (dualarm_core.h)
 *   T2  静态消息池 alloc/free 语义     (dualarm_core.c:48-70)
 *   T3  parse 方向过滤(只放 ARM2TOARM1)(dualarm_parse.c:58-78)
 *
 * 编译运行: gcc dualarm_host_test.c -o dht && ./dht   (退出码=断言失败数)
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>

/* ================= T1: header 宏(与 dualarm_core.h 一字不差) ================= */
#define DUALARM_MOD_AEC            0x0u
#define DUALARM_MOD_BCAR           0x1u
#define DUALARM_MOD_BOOTANIMATION  0x2u
#define DUALARM_MOD_ARM2SYSTEMSERVICE 0x3u
#define DUALARM_DIR_ARM1TOARM2 1u
#define DUALARM_DIR_ARM2TOARM1 2u
#define DUALARM_MSG_COMBINE(module, msg_id) (((uint32_t)(module) << 24) | (uint32_t)(msg_id))
#define DUALARM_GET_MODULE(h)  (((uint32_t)(h) >> 24) & 0xFFu)
#define DUALARM_GET_DIR(h)     (((uint32_t)(h) >> 16) & 0xFFu)
#define DUALARM_GET_MSGID(h)   ((uint32_t)(h) & 0xFFFFu)
#define DUALARM_MSG_HB_START       2u
#define DUALARM_MSG_REBOOT         3u
#define DUALARM_MSG_AWTK_START     4u

/* 16B 消息(与 hal_dualarm_msg_t 同布局) */
typedef struct { uint32_t header, p2, p3, p4; } msg_t;

/* ================= T2: 静态消息池(与 dualarm_core.c:48-70 一致, 去 mutex) ========= */
#define POOLSZ 8
typedef struct { msg_t m; } slot_t;
static slot_t    g_pool[POOLSZ];
static uint16_t  g_free[POOLSZ];
static uint16_t  g_free_top = 0;
static int       g_inited = 0;
static int       g_ov_badptr = 0; /* 越界 free 被拒计数(host 观测点) */

static void pool_init(void) {
    g_free_top = 0;
    for (int i = POOLSZ - 1; i >= 0; i--) g_free[g_free_top++] = (uint16_t)i;
    g_inited = 1;
}
static void* pool_alloc(void) {
    void* msg = NULL;
    if (!g_inited) pool_init();
    if (g_free_top > 0) msg = &g_pool[g_free[--g_free_top]];
    return msg;
}
static void pool_free(void* msg) {
    if (!msg) return;
    if (msg < (void*)&g_pool[0] || msg >= (void*)&g_pool[POOLSZ]) { g_ov_badptr++; return; }
    if (g_free_top < POOLSZ) g_free[g_free_top++] = (uint16_t)((slot_t*)msg - g_pool);
}

/* ================= T3: parse 方向过滤(与 dualarm_parse.c:58-78 一致) ============== */
static int s_cb_n;            /* 回调触发次数 */
static uint32_t s_cb_mod, s_cb_id, s_cb_p2;
static void host_cb(uint32_t module, uint32_t msg_id,
                    uint32_t p2, uint32_t p3, uint32_t p4) {
    (void)p3; (void)p4;
    s_cb_n++; s_cb_mod = module; s_cb_id = msg_id; s_cb_p2 = p2;
}
static void dispatch_probe(const msg_t* m) {
    if (!m) return;
    uint32_t dir    = DUALARM_GET_DIR(m->header);
    uint32_t module = DUALARM_GET_MODULE(m->header);
    uint32_t msg_id = DUALARM_GET_MSGID(m->header);
    if (dir != DUALARM_DIR_ARM2TOARM1) return; /* 只处理 ARM2->ARM1 */
    host_cb(module, msg_id, m->p2, m->p3, m->p4);
}

/* ================= harness ================= */
static int g_fail = 0;
#define CHECK(cond, ...) do { \
    if (cond) { printf("  [PASS] "); printf(__VA_ARGS__); printf("\n"); } \
    else      { printf("  [FAIL] "); printf(__VA_ARGS__); printf("\n"); g_fail++; } \
} while (0)

static void test_t1_header(void) {
    printf("[T1] header 编码/解码\n");
    uint32_t h = DUALARM_MSG_COMBINE(DUALARM_MOD_ARM2SYSTEMSERVICE, DUALARM_MSG_REBOOT);
    CHECK(DUALARM_GET_MODULE(h) == DUALARM_MOD_ARM2SYSTEMSERVICE, "module 还原(3)");
    CHECK(DUALARM_GET_MSGID(h)  == DUALARM_MSG_REBOOT,            "msg_id 还原(3)");
    CHECK(DUALARM_GET_DIR(h)    == 0, "本地组帧 header 默认无 dir(0)");

    /* ARM2 上报方向: dir 占 16-23 位 */
    uint32_t up = DUALARM_MSG_COMBINE(DUALARM_MOD_BOOTANIMATION, DUALARM_MSG_AWTK_START)
                  | (DUALARM_DIR_ARM2TOARM1 << 16);
    CHECK(DUALARM_GET_DIR(up)    == DUALARM_DIR_ARM2TOARM1, "上行带 dir=2");
    CHECK(DUALARM_GET_MODULE(up) == DUALARM_MOD_BOOTANIMATION, "上行 module 还原(2)");
    CHECK(DUALARM_GET_MSGID(up)  == DUALARM_MSG_AWTK_START,    "上行 msg_id 还原(4)");

    /* 三段位域不互相污染 */
    uint32_t a = DUALARM_MSG_COMBINE(0xFF, 0xFFFF) | (0xFE << 16);
    CHECK(DUALARM_GET_MODULE(a)==0xFF && DUALARM_GET_MSGID(a)==0xFFFF && DUALARM_GET_DIR(a)==0xFE,
          "module/dir/msgid 段位独立");
}

static void test_t2_pool(void) {
    printf("[T2] 静态消息池 alloc/free\n");
    g_inited = 0; g_free_top = 0; g_ov_badptr = 0;
    void* got[POOLSZ];
    int n = 0;
    for (; n < POOLSZ; n++) { void* p = pool_alloc(); if (!p) break; got[n] = p; }
    CHECK(n == POOLSZ, "取满 POOLSZ(%d) 槽", POOLSZ);
    CHECK(pool_alloc() == NULL, "耗尽后 alloc 返回 NULL");
    /* 每个指针都在池内且互不重复 */
    int uniq = 1;
    for (int i = 0; i < n && uniq; i++)
        for (int j = i + 1; j < n; j++) if (got[i] == got[j]) { uniq = 0; break; }
    CHECK(uniq, "分配指针不重复");

    /* free 全部后能再次取满(复用) */
    for (int i = 0; i < n; i++) pool_free(got[i]);
    for (int i = 0; i < POOLSZ; i++) CHECK(pool_alloc() != NULL, "free 后复用 #%d", i);

    /* 越界指针 free 被拒绝, 不破坏栈 */
    g_free_top = 0; g_inited = 0; pool_init();
    void* p = &g_pool[3];
    pool_free(p);                       /* 正常 */
    pool_free((void*)((char*)g_pool - 8)); /* 越界(池前) */
    pool_free((void*)((char*)&g_pool[POOLSZ] + 8)); /* 越界(池后) */
    CHECK(g_ov_badptr == 2, "越界 free 被拒(2)");
    uint16_t saved = g_free_top;
    CHECK(saved == POOLSZ, "越界 free 不影响栈顶(%u 应=%d)", (unsigned)saved, POOLSZ);
    pool_free(NULL);
    CHECK(g_free_top == saved, "NULL free 安全无副作用");
}

static void test_t3_parse(void) {
    printf("[T3] parse 方向过滤\n");
    msg_t m;
    s_cb_n = 0;

    /* ARM1->ARM2(1) 或 无方向(0) 的消息不应 dispatch */
    m.header = DUALARM_MSG_COMBINE(DUALARM_MOD_ARM2SYSTEMSERVICE, DUALARM_MSG_REBOOT)
               | (DUALARM_DIR_ARM1TOARM2 << 16);
    dispatch_probe(&m);
    CHECK(s_cb_n == 0, "ARM1TOARM2 被丢弃");
    m.header = DUALARM_MSG_COMBINE(DUALARM_MOD_AEC, 0); /* dir=0 */
    dispatch_probe(&m);
    CHECK(s_cb_n == 0, "无方向 header 被丢弃");

    /* ARM2->ARM1(2) 只放行, 参数透传 */
    m.header = DUALARM_MSG_COMBINE(DUALARM_MOD_BOOTANIMATION, DUALARM_MSG_AWTK_START)
               | (DUALARM_DIR_ARM2TOARM1 << 16);
    m.p2 = 0xAABB; m.p3 = 1; m.p4 = 2;
    dispatch_probe(&m);
    CHECK(s_cb_n == 1, "ARM2TOARM1 放行(1)");
    CHECK(s_cb_mod == DUALARM_MOD_BOOTANIMATION && s_cb_id == DUALARM_MSG_AWTK_START,
          "回调 module/msg_id 正确");
    CHECK(s_cb_p2 == 0xAABB, "回调 p2 透传");

    /* 回环自测帧(dir=2 且同 module) 放行 */
    m.header = DUALARM_MSG_COMBINE(DUALARM_MOD_AEC, 0) | (DUALARM_DIR_ARM2TOARM1 << 16);
    dispatch_probe(&m);
    CHECK(s_cb_n == 2, "回环自测帧放行(2)");

    /* NULL 安全 */
    dispatch_probe(NULL);
    CHECK(s_cb_n == 2, "NULL 消息安全");
}

int main(void) {
    printf("dualarm host 逻辑单测\n");
    test_t1_header();
    test_t2_pool();
    test_t3_parse();
    printf("\n结果: %s (失败 %d)\n", g_fail ? "FAIL" : "ALL PASS", g_fail);
    return g_fail;
}