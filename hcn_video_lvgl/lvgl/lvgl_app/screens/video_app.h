#ifndef VIDEO_APP_H
#define VIDEO_APP_H

#ifdef __cplusplus
extern "C" {
#endif

int hcn_video_app_register(void (*release_other_sources)(void));
void hcn_video_app_storage_event(int event, const char *device, const char *mount_point,
                                 const char *fs_type, int media_type);

#ifdef __cplusplus
}
#endif

#endif
