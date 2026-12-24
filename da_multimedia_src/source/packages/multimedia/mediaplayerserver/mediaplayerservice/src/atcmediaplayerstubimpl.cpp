/*
 * mediaplayerserver socket-based stub implementation.
 *
 * Replaces the D-Bus stub. Runs inside the mediaplayerserver daemon process.
 * Receives CMessage requests (CMD_*) over an abstract unix socket via
 * MpsIpcService, routes each to the MediaPlayer instance, and sends back a
 * reply carrying the same msgId. MediaPlayer's state/info/error callbacks are
 * bridged to the client as async indications (IND_*).
 *
 * Surface handover: the dma-buf fd is received over a separate abstract unix
 * socket via SCM_RIGHTS (same scheme as the D-Bus version, kept unchanged),
 * and the native-data blob arrives in the CMD_SETVIDEOSURFACE_DATA message.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <errno.h>
#include <sys/time.h>
#include <sys/syscall.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <stdint.h>
#include <syslog.h>

#include "atcmediaplayerstubimpl.hpp"
#include "atcsurface.h"

#define MPS_TAG "[MM][MPServer]"

static void mps_log(int level, const char *fmt, ...)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    char body[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    syslog(level, "%s [%ld.%03d][t%ld] %s", MPS_TAG,
        (long)tv.tv_sec, (int)(tv.tv_usec / 1000),
        (long)syscall(SYS_gettid), body);
}

#define MPS_TRACE(fmt, ...)  mps_log(LOG_INFO, "[T]%s " fmt, __func__, ##__VA_ARGS__)
#define MPS_ERROR(fmt, ...)  mps_log(LOG_ERR,  "[E]%s:%d " fmt, __func__, __LINE__, ##__VA_ARGS__)

/* ---- ancillary fd receive (SCM_RIGHTS) ---- */
static int mps_ancil_recv_fd(int sock, int *fd)
{
    struct msghdr msghdr;
    struct iovec iov;
    char dummy;
    char cmsgbuf[CMSG_SPACE(sizeof(int))];
    struct cmsghdr *cmsg;

    iov.iov_base = &dummy;
    iov.iov_len = 1;
    msghdr.msg_name = NULL;
    msghdr.msg_namelen = 0;
    msghdr.msg_iov = &iov;
    msghdr.msg_iovlen = 1;
    msghdr.msg_control = cmsgbuf;
    msghdr.msg_controllen = sizeof(cmsgbuf);
    msghdr.msg_flags = 0;

    if (recvmsg(sock, &msghdr, 0) < 0)
        return -1;

    cmsg = CMSG_FIRSTHDR(&msghdr);
    if (cmsg && cmsg->cmsg_level == SOL_SOCKET &&
        cmsg->cmsg_type == SCM_RIGHTS) {
        memcpy(fd, CMSG_DATA(cmsg), sizeof(int));
        return 0;
    }
    return -1;
}

/* ---- static instance pointer ---- */
ATCMediaPlayerStubImpl* ATCMediaPlayerStubImpl::sInstance = NULL;

using atc_mm_ipc::CMessage;

ATCMediaPlayerStubImpl::ATCMediaPlayerStubImpl()
    : mService(NULL)
    , mPlayer(NULL)
    , mVideoSurfaceFd(-1)
    , mSurface(NULL)
{
    sInstance = this;
    startProcess();   /* CMessageHandler: start the message-queue thread */
    startService();
}

ATCMediaPlayerStubImpl::~ATCMediaPlayerStubImpl()
{
    stopAll();
    if (mService) {
        mService->stop();
        delete mService;
        mService = NULL;
    }
    sInstance = NULL;
}

/* ---- socket service setup ---- */
void ATCMediaPlayerStubImpl::startService()
{
    /* MpsIpcService listens on MPS_SOCKET_NAME and forwards received
     * CMessages to this handler's queue (handleMessage). */
    mService = new atc_mm_ipc::MpsIpcService(MPS_SOCKET_NAME, this);
    mService->start();
    MPS_TRACE("socket service ready, name=%s", MPS_SOCKET_NAME);
}

void ATCMediaPlayerStubImpl::sendReply(int whatReq, int msgId, long arg2)
{
    if (!mService)
        return;
    CMessage msg(whatReq | MPS_REPLY_FLAG);
    msg.arg1 = msgId;
    msg.arg2 = (int)arg2;
    mService->sendToClient(msg);
}

void ATCMediaPlayerStubImpl::sendIndication(int whatInd, int arg1, int arg2)
{
    if (!mService)
        return;
    CMessage msg(whatInd);
    msg.arg1 = arg1;
    msg.arg2 = arg2;
    mService->sendToClient(msg);
}

/* ---- message router ---- */
int ATCMediaPlayerStubImpl::handleMessage(const CMessage &message)
{
    int what = message.what;
    int msgId = message.arg1;
    MPS_TRACE(">> what=0x%x msgId=%d", what, msgId);

    switch (what) {
    case MPS_CMD_NEWPLAYER:        handleNewPlayer(message); break;
    case MPS_CMD_DELETEPLAYER:     handleDeletePlayer(message); break;
    case MPS_CMD_OPENURI:          handleOpenUri(message); break;
    case MPS_CMD_PLAY:
    case MPS_CMD_PAUSE:
    case MPS_CMD_RESUME:
    case MPS_CMD_STOP:
    case MPS_CMD_RESET:            handleControl(what, msgId); break;
    case MPS_CMD_SEEK:             handleSeek(message); break;
    case MPS_CMD_GETPOSITION:      handleGetPosition(msgId); break;
    case MPS_CMD_GETDURATION:      handleGetDuration(msgId); break;
    case MPS_CMD_SETVIDEOSURFACE_FD:   handleSetVideoSurfaceFd(message); break;
    case MPS_CMD_SETVIDEOSURFACE_DATA: handleSetVideoSurfaceData(message); break;
    case MPS_CMD_RELEASEVIDEOSURFACE:  handleReleaseVideoSurface(msgId); break;
    default:
        MPS_ERROR("unknown what=0x%x", what);
        break;
    }
    return 0;
}

/* ---- per-command handlers ---- */
void ATCMediaPlayerStubImpl::handleNewPlayer(const CMessage &msg)
{
    int msgId = msg.arg1;
    bool ok = false;
    std::lock_guard<std::mutex> lk(mLock);
    if (mPlayer == NULL) {
        mPlayer = new MediaPlayer();
        if (mPlayer) {
            mPlayer->setStateCallback(stateCallback, NULL);
            mPlayer->setInfoCallback(infoCallback, NULL);
            mPlayer->setErrorCallback(errorCallback, NULL);
            ok = true;
        }
    } else {
        ok = true;  /* already created */
    }
    MPS_TRACE("newplayer ok=%d", ok);
    sendReply(MPS_CMD_NEWPLAYER, msgId, ok ? 1 : 0);
}

void ATCMediaPlayerStubImpl::handleDeletePlayer(const CMessage &msg)
{
    int msgId = msg.arg1;
    std::lock_guard<std::mutex> lk(mLock);
    if (mSurface) {
        IAtcSurface_release((IAtcSurface*)mSurface);
        mSurface = NULL;
    }
    if (mVideoSurfaceFd >= 0) {
        close(mVideoSurfaceFd);
        mVideoSurfaceFd = -1;
    }
    if (mPlayer) {
        delete mPlayer;
        mPlayer = NULL;
    }
    MPS_TRACE("deleteplayer done");
    sendReply(MPS_CMD_DELETEPLAYER, msgId, 1);
}

void ATCMediaPlayerStubImpl::handleOpenUri(const CMessage &msg)
{
    int msgId = msg.arg1;
    unsigned int len = 0;
    const unsigned char* data = msg.getArrayExtra("uri", &len);
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(mLock);
        if (mPlayer && data && len > 0) {
            /* data is not NUL-terminated; copy + terminate */
            char* uri = (char*)malloc(len + 1);
            if (uri) {
                memcpy(uri, data, len);
                uri[len] = '\0';
                ok = mPlayer->openUri(uri);
                free(uri);
            }
        }
    }
    MPS_TRACE("openuri ok=%d", ok);
    sendReply(MPS_CMD_OPENURI, msgId, ok ? 1 : 0);
}

void ATCMediaPlayerStubImpl::handleControl(int what, int msgId)
{
    std::lock_guard<std::mutex> lk(mLock);
    if (mPlayer) {
        switch (what) {
        case MPS_CMD_PLAY:    mPlayer->play(); break;
        case MPS_CMD_PAUSE:   mPlayer->pause(); break;
        case MPS_CMD_RESUME:  mPlayer->resume(); break;
        case MPS_CMD_STOP:    mPlayer->stop(); break;
        case MPS_CMD_RESET:   mPlayer->reset(); break;
        }
    }
    sendReply(what, msgId, 1);
}

void ATCMediaPlayerStubImpl::handleSeek(const CMessage &msg)
{
    int msgId = msg.arg1;
    double posMs = (double)msg.arg2;
    int mode = msg.getIntExtra("mode", 0);
    {
        std::lock_guard<std::mutex> lk(mLock);
        if (mPlayer)
            mPlayer->seek(posMs, mode);
    }
    sendReply(MPS_CMD_SEEK, msgId, 1);
}

void ATCMediaPlayerStubImpl::handleGetPosition(int msgId)
{
    __s64 pos = 0;
    {
        std::lock_guard<std::mutex> lk(mLock);
        if (mPlayer)
            pos = mPlayer->getPosition();
    }
    sendReply(MPS_CMD_GETPOSITION, msgId, (long)pos);
}

void ATCMediaPlayerStubImpl::handleGetDuration(int msgId)
{
    /* MediaPlayer::getDuration() returns microseconds; an int32 arg2 can
     * only hold ~24 minutes worth of us, so for long media the value would
     * overflow and arrive as a negative number (the client then maps r<0
     * to 0). Convert to ms here so it always fits; the client-side proxy
     * restores us (x1000) so the app-side contract (getPosition=ms,
     * getDuration=us) matches the in-process MediaPlayer and existing
     * apps that do `getDuration()/1000` or `/US_PER_SEC` keep working. */
    __s64 dur = 0;
    {
        std::lock_guard<std::mutex> lk(mLock);
        if (mPlayer)
            dur = mPlayer->getDuration() / 1000;
    }
    sendReply(MPS_CMD_GETDURATION, msgId, (long)dur);
}

void ATCMediaPlayerStubImpl::handleSetVideoSurfaceFd(const CMessage &msg)
{
    int msgId = msg.arg1;
    unsigned int len = 0;
    const unsigned char* data = msg.getArrayExtra("socket", &len);
    if (data && len > 0) {
        char* socket_name = (char*)malloc(len + 1);
        if (socket_name) {
            memcpy(socket_name, data, len);
            socket_name[len] = '\0';
            int sock = socket(PF_UNIX, SOCK_STREAM, 0);
            if (sock >= 0) {
                struct sockaddr_un addr;
                memset(&addr, 0, sizeof(addr));
                addr.sun_family = AF_UNIX;
                snprintf(addr.sun_path + 1, sizeof(addr.sun_path) - 1, "%s", socket_name);
                socklen_t addr_len = sizeof(sa_family_t) + 1 + strlen(socket_name);
                if (connect(sock, (struct sockaddr*)&addr, addr_len) == 0) {
                    int fd = -1;
                    if (mps_ancil_recv_fd(sock, &fd) == 0 && fd >= 0) {
                        std::lock_guard<std::mutex> lk(mLock);
                        if (mVideoSurfaceFd >= 0)
                            close(mVideoSurfaceFd);
                        mVideoSurfaceFd = fd;
                        MPS_TRACE("recv surface fd=%d", fd);
                    }
                }
                close(sock);
            }
            free(socket_name);
        }
    }
    sendReply(MPS_CMD_SETVIDEOSURFACE_FD, msgId, 1);
}

void ATCMediaPlayerStubImpl::handleSetVideoSurfaceData(const CMessage &msg)
{
    int msgId = msg.arg1;
    unsigned int len = 0;
    const unsigned char* data = msg.getArrayExtra("nativedata", &len);
    bool ok = false;
    if (data && len > 0) {
        std::lock_guard<std::mutex> lk(mLock);
        if (mSurface) {
            IAtcSurface_release((IAtcSurface*)mSurface);
            mSurface = NULL;
        }
        int fd = mVideoSurfaceFd;
        mSurface = atc_createsurface_from_nativedata(&fd, 1, (unsigned char*)data, (uint32_t)len);
        if (mSurface && mPlayer)
            ok = mPlayer->setVideoSurface(mSurface);
    }
    MPS_TRACE("rebuild surface ok=%d", ok);
    sendReply(MPS_CMD_SETVIDEOSURFACE_DATA, msgId, ok ? 1 : 0);
}

void ATCMediaPlayerStubImpl::handleReleaseVideoSurface(int msgId)
{
    std::lock_guard<std::mutex> lk(mLock);
    if (mSurface) {
        IAtcSurface_release((IAtcSurface*)mSurface);
        mSurface = NULL;
    }
    if (mVideoSurfaceFd >= 0) {
        close(mVideoSurfaceFd);
        mVideoSurfaceFd = -1;
    }
    sendReply(MPS_CMD_RELEASEVIDEOSURFACE, msgId, 1);
}

/* ---- MediaPlayer callback trampolines ----
 * MediaPlayer invokes these on its internal thread; we forward to the client
 * as indications. */
void ATCMediaPlayerStubImpl::stateCallback(int newState, void* userData)
{
    if (sInstance)
        sInstance->sendIndication(MPS_IND_STATE_CHANGED, 0, newState);
}

void ATCMediaPlayerStubImpl::infoCallback(int infoType, int extra, void* userData)
{
    if (sInstance)
        sInstance->sendIndication(MPS_IND_INFO_NOTIFY, infoType, extra);
}

void ATCMediaPlayerStubImpl::errorCallback(int errorType, int extra, void* userData)
{
    if (sInstance)
        sInstance->sendIndication(MPS_IND_ERROR, errorType, extra);
}

/* ---- shutdown ---- */
void ATCMediaPlayerStubImpl::stopAll()
{
    std::lock_guard<std::mutex> lk(mLock);
    if (mSurface) {
        IAtcSurface_release((IAtcSurface*)mSurface);
        mSurface = NULL;
    }
    if (mVideoSurfaceFd >= 0) {
        close(mVideoSurfaceFd);
        mVideoSurfaceFd = -1;
    }
    if (mPlayer) {
        delete mPlayer;
        mPlayer = NULL;
    }
}
