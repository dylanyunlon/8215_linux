#include "media_music_art.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static const unsigned char picture[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 4, 0, 0, 0, 4, 8, 6, 0, 0, 0, 169, 241, 158, 126, 0, 0, 0, 18, 73, 68, 65, 84, 120, 156, 99, 248, 207, 192, 240, 31, 25, 51, 144, 46, 0, 0, 60, 64, 31, 225, 224, 129, 119, 180, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130};
static vs_media_art_t *wait_art(const char *key)
{
    for (unsigned attempt = 0; attempt < 300; attempt++) {
        vs_media_art_t *art = media_music_art_acquire(key);
        if (art != NULL) return art;
#ifdef _WIN32
        Sleep(10);
#else
        usleep(10000);
#endif
    }
    return NULL;
}
int main(void)
{
    assert(media_music_art_request_data("bt-cover:1", NULL, 0) == -1);
    assert(media_music_art_request_data("bt-cover:1", picture, sizeof(picture)) == 0);
    vs_media_art_t *first = wait_art("bt-cover:1");
    assert(first != NULL);
    assert(!media_music_art_pending("bt-cover:1"));
    vs_media_art_pixels_t pixels = media_music_art_cover(first);
    assert(pixels.width == 240 && pixels.height == 240);
    assert(pixels.pixels[0] == 0 && pixels.pixels[2] == 255 && pixels.pixels[3] == 255);
    pixels = media_music_art_background(first);
    assert(pixels.width == 320 && pixels.height == 113 && pixels.pixels[2] == 255);
    for (unsigned index = 2; index < 32; index++) {
        char key[64];
        snprintf(key, sizeof(key), "bt-cover:%u", index);
        assert(media_music_art_request_data(key, picture, sizeof(picture)) == 0);
        vs_media_art_t *next = wait_art(key);
        assert(next != NULL);
        assert(media_music_art_acquire("bt-cover:1") == NULL);
        media_music_art_release(next);
    }
    pixels = media_music_art_cover(first);
    assert(pixels.pixels[2] == 255);
    media_music_art_release(first);
    assert(media_music_art_request_data("invalid", picture, 4) == 0);
    media_music_art_deinit();
    assert(media_music_art_acquire("invalid") == NULL);
    assert(media_music_art_request_data("restart", picture, sizeof(picture)) == 0);
    first = wait_art("restart");
    assert(first != NULL);
    media_music_art_release(first);
    media_music_art_request(NULL);
    assert(media_music_art_acquire("restart") == NULL);
    media_music_art_request("missing-artwork-test.mp3");
    for (unsigned attempt = 0; attempt < 300 && media_music_art_pending("missing-artwork-test.mp3"); attempt++) {
#ifdef _WIN32
        Sleep(10);
#else
        usleep(10000);
#endif
    }
    assert(!media_music_art_pending("missing-artwork-test.mp3"));
    assert(!media_music_art_pending("another-track"));
    assert(media_music_art_acquire("missing-artwork-test.mp3") == NULL);
    media_music_art_deinit();
    assert(!media_music_art_pending("missing-artwork-test.mp3"));
    puts("memory artwork, replacement, retained references, reset and restart: OK");
    return 0;
}
