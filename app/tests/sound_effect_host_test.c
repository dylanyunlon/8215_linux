/* test_sound.c -- host 逻辑单测: sound_effect 映射表 + 优先级打断调度 */
#include "sound_effect.h"
#include <stdio.h>
#include <string.h>
static int g_fail=0;
#define CK(c,...) do{ if(c){printf("  [PASS] ");printf(__VA_ARGS__);printf("\n");} else{printf("  [FAIL] ");printf(__VA_ARGS__);printf("\n");g_fail++;} }while(0)

/* ---- 从 sound_effect.c 内联: 表 + find + 调度(纯逻辑) ---- */
const sound_map_t sound_maps[] = {
    { SEV_FIND_VEHICLE,      SOUND_PRIO_HIGH,  1, 1, "sfx_find_10s", ""},
    { SEV_READY,             SOUND_PRIO_HIGH,  0, 0, "sfx_ready",     ""},
    { SEV_CHARGER_PLUG,      SOUND_PRIO_NORMAL,0, 0, "sfx_chg_plug",  ""},
    { SEV_CHARGING_START,    SOUND_PRIO_NORMAL,0, 0, "sfx_chg_start", ""},
    { SEV_DRIVE_MODE_CHANGE, SOUND_PRIO_HIGH,  0, 0, "sfx_mode",      ""},
    { SEV_TURN_LEFT,         SOUND_PRIO_CRIT,  0, 0, "sfx_turn_l",    ""},
    { SEV_TURN_RIGHT,        SOUND_PRIO_CRIT,  0, 0, "sfx_turn_r",    ""},
    { SEV_FAULT,             SOUND_PRIO_CRIT,  1, 0, "sfx_fault",     ""},
    { SEV_UNLOCK,            SOUND_PRIO_NORMAL,0, 0, "sfx_unlock",    ""},
    { SEV_LOCK,              SOUND_PRIO_NORMAL,0, 0, "sfx_lock",      ""},
    { SEV_BSD_ALARM,         SOUND_PRIO_CRIT,  1, 0, "sfx_bsd",       ""},
    { SEV_LOW_BATTERY,       SOUND_PRIO_CRIT,  1, 0, "sfx_lowbat",    ""},
    { SEV_LOCK_COUNTDOWN,    SOUND_PRIO_HIGH,  1, 0, "sfx_countdown", ""},
    { SEV_BOOTING,           SOUND_PRIO_NORMAL,0, 0, "sfx_boot",      ""},
    { SEV_SHUTDOWN,          SOUND_PRIO_NORMAL,0, 0, "sfx_shutdown",  ""},
    { SEV_HELLO,             SOUND_PRIO_LOW,   0, 0, "sfx_hello",     ""},
    { SEV_ALARM,             SOUND_PRIO_CRIT,  1, 10,"sfx_alarm",     ""},
    { SEV_FESTIVAL,          SOUND_PRIO_LOW,   0, 0, "sfx_festival",  ""},
    { SEV_ANNIVERSARY,       SOUND_PRIO_LOW,   0, 0, "sfx_anni",      ""},
    { SEV_MILESTONE,         SOUND_PRIO_LOW,   0, 0, "sfx_mile",      ""},
    { SEV_CHEAT,             SOUND_PRIO_LOW,   0, 0, "sfx_cheat",     ""},
    { SEV_CUSTOM,            SOUND_PRIO_LOW,   0, 0, "sfx_custom",    ""},
};
const unsigned sound_maps_cnt = (unsigned)(sizeof(sound_maps)/sizeof(sound_maps[0]));
const sound_map_t* sound_map_find(sound_event_id_e ev){
    for(unsigned i=0;i<sound_maps_cnt;i++) if(sound_maps[i].event==ev) return &sound_maps[i];
    return NULL;
}
/* 调度: 空闲允播; nw.prio >= cur.prio 抢占, 否则丢 */
static int schedule_allows(const sound_map_t* cur, const sound_map_t* nw){
    if(!cur) return 1;
    return nw->prio >= cur->prio;
}
int main(void){
    printf("sound_effect host 逻辑单测\n");
    CK(sound_maps_cnt==22,"音效条目==22(实际%u)",sound_maps_cnt);
    int dup=0;
    for(unsigned i=0;i<sound_maps_cnt;i++)
        for(unsigned j=i+1;j<sound_maps_cnt;j++) if(sound_maps[i].event==sound_maps[j].event) dup++;
    CK(dup==0,"事件无重复");
    const sound_map_t*f=sound_map_find(SEV_FAULT);
    CK(f&&f->prio==SOUND_PRIO_CRIT&&f->loop==1,"SEV_FAULT->CRIT/循环");
    const sound_map_t*u=sound_map_find(SEV_UNLOCK);
    CK(u&&u->prio==SOUND_PRIO_NORMAL,"SEV_UNLOCK->NORMAL");
    const sound_map_t*fest=sound_map_find(SEV_FESTIVAL);
    CK(fest&&fest->prio==SOUND_PRIO_LOW,"SEV_FESTIVAL->LOW");
    CK(sound_map_find((sound_event_id_e)SEV_MAX)==NULL,"未知事件->NULL");
    /* 调度 */
    CK(schedule_allows(NULL,sound_map_find(SEV_UNLOCK))==1,"空闲->允许");
    const sound_map_t*turn=sound_map_find(SEV_TURN_LEFT); /* CRIT */
    CK(schedule_allows(turn,sound_map_find(SEV_UNLOCK))==0,"低优(NORMAL)不打断CRIT(转向)");
    CK(schedule_allows(sound_map_find(SEV_UNLOCK),sound_map_find(SEV_READY))==1,"HIGH抢占NORMAL");
    CK(schedule_allows(sound_map_find(SEV_FAULT),sound_map_find(SEV_BSD_ALARM))==1,"CRIT抢占CRIT(同优)");
    CK(schedule_allows(sound_map_find(SEV_CHARGER_PLUG),sound_map_find(SEV_CHARGING_START))==1,"同优NORMAL抢占NORMAL");
    CK(schedule_allows(sound_map_find(SEV_FAULT),sound_map_find(SEV_BOOTING))==0,"NORMAL不打断CRIT(故障)");
    CK(schedule_allows(sound_map_find(SEV_FAULT),sound_map_find(SEV_ALARM))==1,"报警==故障均CRIT互抢");
    printf("\n结果: %s (失败 %d)\n",g_fail?"FAIL":"ALL PASS",g_fail);
    return g_fail;
}
