#include <errno.h>

#include "check.h"
#include "media_video.h"

int main(void)
{
    media_video_snapshot_t s;
    CHECK_EQ(media_video_init(), -ENOTSUP);
    CHECK_EQ(media_video_select(true), -ENOTSUP);
    CHECK_EQ(media_video_select(false), 0);
    CHECK_EQ(media_video_rescan(), -ENODEV);
    CHECK_EQ(media_video_play(), -ENODEV);
    CHECK_EQ(media_video_seek(10), -ENODEV);
    CHECK_EQ(media_video_set_window(0, 0, 10, 10), -ENODEV);
    media_video_poll();
    media_video_set_driving_watch(true);
    media_video_storage_event(false, "/media/sd");
    media_video_get_snapshot(&s);
    CHECK_EQ(s.state, MEDIA_VIDEO_STATE_IDLE);
    CHECK_EQ(s.can_watch, 1);
    media_video_deinit();
    REPORT();
}
