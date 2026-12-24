#ifndef ATC_STC_TIME_SOURCE_H
#define ATC_STC_TIME_SOURCE_H

#include <pthread.h>
#include "atctimesource.h"

class AtcStcTimeSource : public TimeSource {
public:
    AtcStcTimeSource();
    virtual ~AtcStcTimeSource();

    virtual __s64 getRealTimeUs();
    virtual void setTimeUs(__s64 time);
    virtual void setRate(__s32 rate);
    virtual void pause();
    virtual void start();

    virtual __s64 getVideoSyncTimeUs();
    virtual void alignBaseToVideoPts(__s64 videoPts);

private:
    pthread_mutex_t mPositionLock;
    __s64 mStartTimeUs;
    __s32 mPbRate;
    __s64 mCurrentTime;
    bool mStarted;
    int mFd;
    __u32 mStcDevId;
    bool mStcReady;
    __s64 mBaseTimeUs;
};

#endif
