#include <stdio.h>
#include "hcn_music_mw.h"
#include "hal_music.h"

int main(void)
{
    int err = 0;
    hcn_music_mw_t *h;

    if (hal_music_available()) {
        printf("FAIL engine reported available without libmusicplayer.so\n");
        return 1;
    }
    h = hcn_music_mw_open(NULL, &err);
    if (h || err != HCN_MUSIC_MW_ENOTSUP) {
        printf("FAIL open without engine: handle=%p err=%d\n", (void *)h, err);
        return 1;
    }
    printf("no engine: hal_music_available()=0, hcn_music_mw_open -> ENOTSUP\n");
    return 0;
}
