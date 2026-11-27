/* test_notify.c -- host 逻辑单测: notify 环形队列 + 优先级 + 满丢 + TTL */
#define MW_NOTIFY_ENABLE 1
#include "notify.h"
#include <stdio.h>
#include <string.h>
static int g_fail=0;
#define CK(c,...) do{ if(c){printf("  [PASS] ");printf(__VA_ARGS__);printf("\n");} else{printf("  [FAIL] ");printf(__VA_ARGS__);printf("\n");g_fail++;} }while(0)

/* ---- 内联自 notify.c 核心(去 OS, tick 用 g_now) ---- */
#define QLEN MW_NOTIFY_QUEUE_LEN
static notify_msg_t s_q[QLEN];
static uint16_t s_head=0, s_cnt=0;
static uint32_t s_seq=1;
static uint32_t g_now=0;   /* mock tick */
static void enqueue(notify_msg_t* m){
    if(s_cnt==QLEN) return;
    int pos=s_cnt;
    for(int i=0;i<s_cnt;i++){
        uint16_t idx=(uint16_t)((s_head+i)%QLEN);
        if(s_q[idx].prio < m->prio){ pos=i; break; }
    }
    for(int i=s_cnt;i>pos;i--){
        uint16_t to=(uint16_t)((s_head+i)%QLEN);
        uint16_t fr=(uint16_t)((s_head+i-1)%QLEN);
        s_q[to]=s_q[fr];
    }
    uint16_t at=(uint16_t)((s_head+pos)%QLEN);
    s_q[at]=*m; s_cnt++;
}
static int post(notify_src_e src, notify_prio_e prio, const char* text){
    if(s_cnt==QLEN) return 1;
    notify_msg_t m; m.src=src; m.prio=prio; m.seq=s_seq++; m.ts_ms=g_now;
    m.ttl_ms=MW_NOTIFY_TTL_MS_DEFAULT;
    strncpy(m.text,text,MW_NOTIFY_TEXT_MAX-1); m.text[MW_NOTIFY_TEXT_MAX-1]='\0';
    enqueue(&m); return 0;
}
static int pull(notify_msg_t* out){
    if(s_cnt==0) return 0;
    *out=s_q[s_head]; s_head=(uint16_t)((s_head+1)%QLEN); s_cnt--; return 1;
}
static int cleanup(void){
    int n=0;
    while(s_cnt>0){
        uint16_t i=s_head;
        if((g_now - s_q[i].ts_ms) >= s_q[i].ttl_ms){ s_head=(uint16_t)((s_head+1)%QLEN); s_cnt--; n++; }
        else break;
    }
    return n;
}
int main(void){
    printf("notify host 逻辑单测\n");
    /* FIFO 基础 */
    post(NOTIFY_SRC_SYSTEM,NOTIFY_PRIO_NORMAL,"A");
    post(NOTIFY_SRC_FUNC,NOTIFY_PRIO_NORMAL,"B");
    CK(s_cnt==2,"post 2条 -> cnt=2");
    notify_msg_t m;
    CK(pull(&m)&&!strcmp(m.text,"A"),"pull 顺序 FIFO: A 首");
    CK(pull(&m)&&!strcmp(m.text,"B"),"pull: B");
    CK(pull(&m)==0,"空队列 pull=0");
    /* 优先级插队 */
    post(NOTIFY_SRC_FUNC,NOTIFY_PRIO_LOW,"LOW");
    post(NOTIFY_SRC_FUNC,NOTIFY_PRIO_HIGH,"HIGH");
    post(NOTIFY_SRC_FUNC,NOTIFY_PRIO_CRIT,"CRIT");
    post(NOTIFY_SRC_FUNC,NOTIFY_PRIO_NORMAL,"NORM");
    CK(s_cnt==4,"插队后 cnt=4");
    pull(&m); CK(!strcmp(m.text,"CRIT"),"CRIT 置队首");
    pull(&m); CK(!strcmp(m.text,"HIGH"),"其次 HIGH");
    pull(&m); CK(!strcmp(m.text,"NORM"),"NORMAL 后于 HIGH");
    pull(&m); CK(!strcmp(m.text,"LOW"),"LOW 队尾");
    /* 队列满丢弃 */
    s_head=s_cnt=0;
    int full=0, fullret=0;
    for(int i=0;i<QLEN;i++){ if(post(NOTIFY_SRC_SYSTEM,NOTIFY_PRIO_NORMAL,"f")!=0) full++; }
    fullret=post(NOTIFY_SRC_SYSTEM,NOTIFY_PRIO_NORMAL,"over");
    CK(full==0 && fullret==1 && s_cnt==QLEN,"满队列 post 丢弃(returns 1)");
    /* 文本截断 */
    char big[200]; memset(big,'Z',sizeof(big)-1); big[sizeof(big)-1]=0;
    s_head=s_cnt=0; post(NOTIFY_SRC_SYSTEM,NOTIFY_PRIO_NORMAL,big);
    pull(&m);
    CK(strlen(m.text)==MW_NOTIFY_TEXT_MAX-1,"超长文本截断到 %d",MW_NOTIFY_TEXT_MAX-1);
    /* TTL 清理 */
    s_head=s_cnt=0;
    g_now=0; post(NOTIFY_SRC_SYSTEM,NOTIFY_PRIO_NORMAL,"old");
    g_now=6000; post(NOTIFY_SRC_SYSTEM,NOTIFY_PRIO_NORMAL,"new"); /* new 未超时(6s? ttl5s) */
    CK(cleanup()==1,"6s 后 cleanup 清掉超时的 'old', 保留 'new'");
    CK(s_cnt==1,"剩余 1 条");
    pull(&m); CK(!strcmp(m.text,"new"),"保留的是 'new'");
    printf("\n结果: %s (失败 %d)\n",g_fail?"FAIL":"ALL PASS",g_fail);
    return g_fail;
}
