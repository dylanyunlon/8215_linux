#include "hcn_music_mw.h"

const char *music_backend_kind(void)
{
    return "mw";
}

int music_backend_abi(void)
{
    return HCN_MUSIC_MW_ABI_VERSION;
}
