#include "voice_cmd.h"
#include <stdio.h>
#include <string.h>
static int g_fail=0;
#define CK(c,...) do{ if(c){printf("  [PASS] ");printf(__VA_ARGS__);printf("\n");} else{printf("  [FAIL] ");printf(__VA_ARGS__);printf("\n");g_fail++;} }while(0)
int main(void){
    printf("voice_cmd host 逻辑单测\n");
    CK(voice_cmds_cnt==52,"指令条数==52(实际%u)",voice_cmds_cnt);
    int bad=0;
    for(unsigned i=0;i<voice_cmds_cnt;i++){
        const voice_cmd_t*c=voice_cmd_find(voice_cmds[i].id,(int)strlen(voice_cmds[i].id));
        if(c!=&voice_cmds[i]) bad++;
    }
    CK(bad==0,"52条逐条lookup自洽(0失配)");
    const voice_cmd_t*n01=voice_cmd_find("N01",3);
    CK(n01&&!strcmp(n01->domain,VOICE_DOMAIN_NAV)&&n01->prio=='A',"N01->Navigation/prioA");
    const voice_cmd_t*ai01=voice_cmd_find("AI01",4);
    CK(ai01&&!strcmp(ai01->domain,VOICE_DOMAIN_SMARTAI),"AI01->Smart AI(4字符ID)");
    const voice_cmd_t*c02=voice_cmd_find("C02",3);
    CK(c02&&!strcmp(c02->intent,"拍照"),"C02->拍照");
    const voice_cmd_t*x04=voice_cmd_find("X04",3);
    CK(x04&&!strcmp(x04->domain,VOICE_DOMAIN_VEHCtrl),"X04->Vehicle Control");
    CK(voice_cmd_find("ZZ9",3)==NULL,"未知ID 'ZZ9'->NULL");
    CK(voice_cmd_find("N010",4)==NULL,"不存在'N010'->NULL");
    CK(voice_cmd_find("n01",3)==NULL,"小写'n01'(大小写敏感)->NULL");
    CK(voice_cmd_find("N0!",3)==NULL,"含非法字符'N0!'->NULL");
    CK(voice_cmd_find("",0)==NULL,"空串->NULL");
    CK(voice_cmd_find("ABCDEFG7",8)==NULL,"超长len=8->NULL");
    CK(voice_cmd_find("N01",0)==NULL,"len=0->NULL");
    printf("\n结果: %s (失败 %d)\n",g_fail?"FAIL":"ALL PASS",g_fail);
    return g_fail;
}
