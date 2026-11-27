/* test_voice_exec.c -- host 逻辑单测: 语音执行路由按域分派 */
#define MW_VOICE_ENABLE 1
#include "voice_exec.h"
#include "voice_cmd.h"
#include <stdio.h>
#include <string.h>
static int g_fail=0;
#define CK(c,...) do{ if(c){printf("  [PASS] ");printf(__VA_ARGS__);printf("\n");} else{printf("  [FAIL] ");printf(__VA_ARGS__);printf("\n");g_fail++;} }while(0)

/* ---- 内联自 voice_exec.c (去 mw_log) ---- */
#define INLINE
static const char* s_dom_media = "Media";
static const char* s_dom_nav   = "Navigation";
typedef struct { const char* domain; void (*fn)(const void*); } E;
static E s_h[3]; static int s_cnt=0;
static int reg(const char* domain, void(*fn)(const void*)){
    if(!domain||!domain[0]||!fn) return -1;
    for(int i=0;i<s_cnt;i++) if(!strcmp(s_h[i].domain,domain)){s_h[i].fn=fn;return 0;}
    if(s_cnt>=3) return -1; s_h[s_cnt].domain=domain; s_h[s_cnt].fn=fn; s_cnt++; return 0;
}
static void reset(void){s_cnt=0;}
static int s_nohandler=0;
static void dispatch(const void* cmd){
    if(!cmd) return;
    const voice_cmd_t* c=(const voice_cmd_t*)cmd;
    for(int i=0;i<s_cnt;i++) if(!strcmp(s_h[i].domain,c->domain)){ s_h[i].fn(c); return; }
    s_nohandler++;
}
/* 造一条指令(静态表 voice_cmd 有 M01) */
static const voice_cmd_t M01={ 'A',"M01", VOICE_DOMAIN_MEDIA, "播放/暂停" };
static int s_media_calls=0; static void media_fn(const void* c){ (void)c; s_media_calls++; }
static int s_nav_calls=0;   static void nav_fn(const void* c){ (void)c; s_nav_calls++; }

int main(void){
    printf("voice_exec host 逻辑单测\n");
    /* 未注册任何 handler: dispatch 走 no-handler(不崩) */
    dispatch(&M01);
    CK(s_nohandler==1,"无 handler -> no-handler 计数=1");
    /* 注册媒体域 */
    CK(reg(s_dom_media,media_fn)==0,"注册 Media 执行器");
    dispatch(&M01);
    CK(s_media_calls==1 && s_nohandler==1,"M01 分派到 Media 执行器(1)");
    /* 未登记域(Navigation)仍 no-handler */
    { const voice_cmd_t N01={ 'A',"N01",VOICE_DOMAIN_NAV,"导航到目的地" }; dispatch(&N01); }
    CK(s_nohandler==2,"Navigation 未登记 -> no-handler(2)");
    /* 覆盖注册 */
    reg(s_dom_media,media_fn); /* 覆盖为同 fn(计数继续) */
    dispatch(&M01);
    CK(s_media_calls==2,"覆盖注册后 M01 仍到 Media(2)");
    /* reset 后不触发 */
    reset();
    dispatch(&M01);
    CK(s_media_calls==2 && s_nohandler==3,"reset 后转 no-handler(3)");
    printf("\n结果: %s (失败 %d)\n",g_fail?"FAIL":"ALL PASS",g_fail);
    return g_fail;
}
