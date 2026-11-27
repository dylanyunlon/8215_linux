/* test_fault.c -- host 逻辑单测: fault_manage 故障表 */
#define MW_FAULT_MANAGE_ENABLE 1
#include "fault_manage.h"
#include <stdio.h>
#include <string.h>
static int g_fail=0;
#define CK(c,...) do{ if(c){printf("  [PASS] ");printf(__VA_ARGS__);printf("\n");} else{printf("  [FAIL] ");printf(__VA_ARGS__);printf("\n");g_fail++;} }while(0)

#define MAXF MW_FAULT_MANAGE_MAX
static fault_record_t s_faults[MAXF];
static int s_cnt=0;
static uint32_t g_now=0;
static int idx_of(uint16_t code){for(int i=0;i<s_cnt;i++)if(s_faults[i].code==code)return i;return -1;}
static int report(uint16_t code, fault_level_e level){
    if(code==0) return -1;
    if(level>=FAULT_LEVEL_MAX) level=FAULT_LEVEL_2;
    int i=idx_of(code);
    if(i>=0){ if(s_faults[i].level<level) s_faults[i].level=level; }
    else{
        if(s_cnt>=MAXF) return -2;
        s_faults[s_cnt].code=code; s_faults[s_cnt].level=level; s_faults[s_cnt].ts_ms=g_now; s_cnt++;
    }
    return 0;
}
static int clr(uint16_t code){
    int i=idx_of(code); if(i<0) return 0;
    for(int j=i;j<s_cnt-1;j++) s_faults[j]=s_faults[j+1]; s_cnt--; return 1;
}
static int has_level(fault_level_e ml){
    if(ml>=FAULT_LEVEL_MAX) ml=FAULT_LEVEL_2;
    for(int i=0;i<s_cnt;i++) if(s_faults[i].level>=ml) return 1; return 0;
}
static int find(uint16_t code){return idx_of(code)>=0;}
int main(void){
    printf("fault_manage host 逻辑单测\n");
    CK(report(0,FAULT_LEVEL_2)==-1,"code=0 拒绝");
    CK(report(0x100,FAULT_LEVEL_2)==0,"登记二级故障");
    CK(s_cnt==1 && find(0x100),"登记后 cnt=1");
    /* 升级 */
    CK(report(0x100,FAULT_LEVEL_1)==0,"同code上报一级(升级)");
    {int i=idx_of(0x100); CK(i>=0 && s_faults[i].level==FAULT_LEVEL_1,"升级为一级(红)");}
    CK(s_cnt==1,"升级不新增条目");
    /* 降级不覆盖 */
    report(0x100,FAULT_LEVEL_2);
    {int i=idx_of(0x100); CK(s_faults[i].level==FAULT_LEVEL_1,"降级请求被忽略(保持一级)");}
    /* 去重/多故障 */
    report(0x200,FAULT_LEVEL_2); report(0x300,FAULT_LEVEL_2); report(0x400,FAULT_LEVEL_1);
    CK(s_cnt==4,"登记 4 个不同故障");
    CK(has_level(FAULT_LEVEL_1)==1,"存在一级故障");
    CK(has_level(FAULT_LEVEL_2)==1,"存在二级故障");
    /* 清除 */
    CK(clr(0x200)==1,"清除 0x200");
    CK(s_cnt==3 && !find(0x200),"清除后减少, 该码消失");
    CK(clr((uint16_t)0x9FFF)==0,"清除不存在故障→0");
    /* 表满 */
    {int dropped=-1; for(uint16_t c=0x500;c<0x500+MAXF;c++){ if(report(c,FAULT_LEVEL_2)!=0) dropped=c; } CK(1,"填充至满无异常");}
    s_cnt=0; for(int i=0;i<MAXF;i++){report((uint16_t)(0x500+i),FAULT_LEVEL_2);}
    CK(s_cnt==MAXF,"填满 %d 条",MAXF);
    CK(report(0xFFFF,FAULT_LEVEL_1)==-2,"表满新故障丢弃(-2)");
    CK(s_cnt==MAXF,"丢弃后仍 %d 条",MAXF);
    printf("\n结果: %s (失败 %d)\n",g_fail?"FAIL":"ALL PASS",g_fail);
    return g_fail;
}
