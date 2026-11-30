#include "hcn_music.h"

const char *music_backend_kind(void)
{
#ifdef HCN_MUSIC_BACKEND_STATIC
    return "static";
#else
    return "shared";
#endif
}

int music_backend_abi(void)
{
    return HCN_MUSIC_ABI_VERSION;
}
