#include <libgen.h>
#include "atcstctimesource.h"
#include "MSDKUtils.h"
#include "mm_log.h"

#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "[MM][MP][STC]"

#define PRINT_INFO(format, arg...)   MMLOG_INFO(LOG_MOD_DT, format, ##arg)
#define PRINT_ERROR(format, arg...)  MMLOG_ERROR(LOG_MOD_DT, format, ##arg)

AtcStcTimeSource::AtcStcTimeSource()
    : mStartTimeUs(0),
      mPbRate(1),
      mCurrentTime(0),
      mStarted(false),
      mFd(-1),
      mStcDevId((__u32)-1),
      mStcReady(false),
      mBaseTimeUs(0)
{
    pthread_mutex_init(&mPositionLock, NULL);

    if (!MUtil_STC_Init(&mFd)) {
        PRINT_ERROR("stc init failed");
        return;
    }

    if (!MUtil_STC_AcquireDev(mFd, &mStcDevId)) {
        PRINT_ERROR("stc acquire failed, fd:%d", mFd);
        MUtil_STC_DeInit(mFd);
        mFd = -1;
        return;
    }

    mStcReady = true;
    setTimeUs(0);
    if (!MUtil_STC_Pause(mFd, mStcDevId)) {
        PRINT_ERROR("stc initial pause failed, fd:%d, dev:%d", mFd, mStcDevId);
    }
    PRINT_INFO("stc time source created, fd:%d, dev:%d", mFd, mStcDevId);
}

AtcStcTimeSource::~AtcStcTimeSource()
{
    if (mStcReady) {
        MUtil_STC_Pause(mFd, mStcDevId);
        MUtil_STC_ReleaseDev(mFd, mStcDevId);
    }

    if (mFd >= 0) {
        MUtil_STC_DeInit(mFd);
        mFd = -1;
    }

    pthread_mutex_destroy(&mPositionLock);
}

__s64 AtcStcTimeSource::getRealTimeUs()
{
    __u64 curStc = 0;
    __s64 stcUs = 0;
    __s64 currentTime = 0;

    pthread_mutex_lock(&mPositionLock);

    if (!mStcReady || !MUtil_STC_GetTime(mFd, mStcDevId, &curStc)) {
        pthread_mutex_unlock(&mPositionLock);
        return mCurrentTime;
    }

    stcUs = ((__s64)curStc) * 100 / 9;
    currentTime = (stcUs - mStartTimeUs) * mPbRate + mStartTimeUs;

    if (mPbRate > 0) {
        mCurrentTime = currentTime > mCurrentTime ? currentTime : mCurrentTime;
    } else {
        mCurrentTime = currentTime < mCurrentTime ? currentTime : mCurrentTime;
    }
    //PRINT_DEBUG("getRealTimeUs curStc:%lld,currentTime:%lld,mCurrentTime:%lld", curStc, 
    //currentTime, mCurrentTime);

    pthread_mutex_unlock(&mPositionLock);
    return mCurrentTime;
}

__s64 AtcStcTimeSource::getVideoSyncTimeUs()
{
    __u64 curStc = 0;
    __s64 stcUs = 0;

    pthread_mutex_lock(&mPositionLock);

    if (!mStcReady || !MUtil_STC_GetTime(mFd, mStcDevId, &curStc)) {
        pthread_mutex_unlock(&mPositionLock);
        return mCurrentTime - mBaseTimeUs;
    }

    stcUs = ((__s64)curStc) * 100 / 9;
    __s64 videoSyncTime = (stcUs - mStartTimeUs) * mPbRate + mStartTimeUs - mBaseTimeUs;

    pthread_mutex_unlock(&mPositionLock);
    return videoSyncTime;
}

void AtcStcTimeSource::alignBaseToVideoPts(__s64 videoPts)
{
    __u64 curStc = 0;
    __s64 stcUs = 0;

    pthread_mutex_lock(&mPositionLock);

    if (!mStcReady || !MUtil_STC_GetTime(mFd, mStcDevId, &curStc)) {
        pthread_mutex_unlock(&mPositionLock);
        return;
    }

    stcUs = ((__s64)curStc) * 100 / 9;
    __s64 currentClockUs = (stcUs - mStartTimeUs) * mPbRate + mStartTimeUs;
    mBaseTimeUs = currentClockUs - videoPts;

    PRINT_INFO("alignBaseToVideoPts videoPts:%lld, currentClockUs:%lld, mBaseTimeUs:%lld",
        videoPts, currentClockUs, mBaseTimeUs);

    pthread_mutex_unlock(&mPositionLock);
}
void AtcStcTimeSource::setTimeUs(__s64 time)
{
    pthread_mutex_lock(&mPositionLock);

    if (mStcReady && !MUtil_STC_SetTime(mFd, mStcDevId, time * 9 / 100)) {
        PRINT_ERROR("stc set time failed, fd:%d, dev:%d", mFd, mStcDevId);
    }

    mStartTimeUs = time;
    mBaseTimeUs = 0;
    mCurrentTime = time;
    PRINT_INFO("setTimeUs time:%lld", time);

    pthread_mutex_unlock(&mPositionLock);
}

void AtcStcTimeSource::setRate(__s32 rate)
{
    pthread_mutex_lock(&mPositionLock);
    mPbRate = rate;
    pthread_mutex_unlock(&mPositionLock);
}

void AtcStcTimeSource::pause()
{
    pthread_mutex_lock(&mPositionLock);
    PRINT_INFO("stc pause ");

    if (mStarted && mStcReady) {
        if (!MUtil_STC_Pause(mFd, mStcDevId)) {
            PRINT_ERROR("stc pause failed, fd:%d, dev:%d", mFd, mStcDevId);
        }
        mStarted = false;
    }

    pthread_mutex_unlock(&mPositionLock);
}

void AtcStcTimeSource::start()
{
    pthread_mutex_lock(&mPositionLock);
    PRINT_INFO("stc start ");

    if (!mStarted && mStcReady) {
        if (!MUtil_STC_Start(mFd, mStcDevId)) {
            PRINT_ERROR("stc start failed, fd:%d, dev:%d", mFd, mStcDevId);
        } else {
            mStarted = true;
        }
    }

    pthread_mutex_unlock(&mPositionLock);
}
