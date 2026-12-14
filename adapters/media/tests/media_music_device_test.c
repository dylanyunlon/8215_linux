#include "media_music_backend.h"
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
static vs_music_snapshot_t wait_for(vs_music_state_t state, int index)
{
    vs_music_snapshot_t snapshot;
    for (int attempt = 0; attempt < 150; attempt++) {
        media_music_backend_snapshot(&snapshot);
        if (snapshot.state == state && snapshot.index == index) return snapshot;
        usleep(100000);
    }
    fprintf(stderr, "FAIL state=%d index=%d expected=%d/%d error=%d\n", snapshot.state, snapshot.index, state, index, snapshot.last_error);
    exit(2);
}
int main(void)
{
    alarm(90);
    setbuf(stdout, NULL);
    if (media_music_backend_init() != 0) return 1;
    media_music_backend_enable(true);
    media_music_backend_command(MEDIA_MUSIC_COMMAND_PLAY, 0);
    vs_music_snapshot_t snapshot = wait_for(VS_MUSIC_PLAYING, 0);
    printf("tracks=%d\n", snapshot.count);
    int current = 0;
    for (int cycle = 0; cycle < 8; cycle++) {
        usleep(400000);
        media_music_backend_command(MEDIA_MUSIC_COMMAND_PAUSE, 0);
        wait_for(VS_MUSIC_PAUSED, current);
        int next = (current + snapshot.count - 1) % snapshot.count;
        printf("paused previous %d -> %d\n", current, next);
        media_music_backend_command(MEDIA_MUSIC_COMMAND_PREVIOUS, 0);
        wait_for(VS_MUSIC_PLAYING, next);
        current = next;
    }
    media_music_backend_enable(false);
    wait_for(VS_MUSIC_PAUSED, current);
    media_music_backend_enable(true);
    wait_for(VS_MUSIC_PLAYING, current);
    media_music_backend_command(MEDIA_MUSIC_COMMAND_PAUSE, 0);
    wait_for(VS_MUSIC_PAUSED, current);
    printf("paused deinit\n");
    media_music_backend_deinit();
    puts("PASS real SDK paused previous, wrap, focus resume, paused deinit");
    return 0;
}
