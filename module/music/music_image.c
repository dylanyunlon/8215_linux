#include "dev_config.h"

#if MW_MUSIC_ENABLE

#include <stddef.h>
#include <stdint.h>

#include "hcn_music_mw.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_GIF
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop

int hcn_music_mw_image_info(const uint8_t *data, size_t size, int *w, int *h)
{
    int comp = 0;

    if (!data || size == 0 || size > INT32_MAX || !w || !h) return HCN_MUSIC_MW_EINVAL;
    return stbi_info_from_memory(data, (int)size, w, h, &comp) ? HCN_MUSIC_MW_OK : HCN_MUSIC_MW_EDECODE;
}

int hcn_music_mw_image_decode(const uint8_t *data, size_t size, uint8_t **rgba, int *w, int *h)
{
    int comp = 0;

    if (!rgba) return HCN_MUSIC_MW_EINVAL;
    *rgba = NULL;
    if (!data || size == 0 || size > INT32_MAX || !w || !h) return HCN_MUSIC_MW_EINVAL;
    *rgba = stbi_load_from_memory(data, (int)size, w, h, &comp, 4);
    return *rgba ? HCN_MUSIC_MW_OK : HCN_MUSIC_MW_EDECODE;
}

#endif
