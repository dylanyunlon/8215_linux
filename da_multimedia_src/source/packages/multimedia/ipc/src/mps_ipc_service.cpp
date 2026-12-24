/*
 * MpsIpcService implementation: abstract-socket server for the
 * mediaplayerserver daemon. Single client.
 */

#include "mps_ipc_service.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/poll.h>
#include <sys/types.h>
#include <sys/time.h>

#ifndef TEMP_FAILURE_RETRY
#define TEMP_FAILURE_RETRY(exp) ({         \
    __typeof__(exp) _rc;                  \
    do {                                   \
        _rc = (exp);                       \
    } while (_rc == -1 && errno == EINTR); \
    _rc; })
#endif

#define MPS_IPC_LOG_TAG "[MpsIpcService]"
#define MPS_IPC_MAX_MSG        10240
#define MPS_IPC_LEN_PREFIX    5
#define MPS_IPC_MAX_BUF       (MPS_IPC_MAX_MSG + MPS_IPC_LEN_PREFIX)

using atc_mm_ipc::CMessage;
using atc_mm_ipc::CMessageHandler;

namespace atc_mm_ipc {

MpsIpcService::MpsIpcService(const std::string &socketName, CMessageHandler *handler)
    : mSocketName(socketName)
    , mHandler(handler)
    , mListenFd(-1)
    , mClientFd(-1)
    , mThread(0)
    , mKeepRunning(false)
{
    mCtrlPipe[0] = mCtrlPipe[1] = -1;
}

MpsIpcService::~MpsIpcService()
{
    stop();
}

int MpsIpcService::start()
{
    if (mKeepRunning)
        return 0;

    mListenFd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (mListenFd < 0)
        return -errno;

    /* abstract namespace */
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path + 1, mSocketName.c_str(), sizeof(addr.sun_path) - 2);
    socklen_t addrLen = offsetof(struct sockaddr_un, sun_path) + 1 + mSocketName.length();

    if (bind(mListenFd, (struct sockaddr*)&addr, addrLen) < 0) {
        close(mListenFd);
        mListenFd = -1;
        return -errno;
    }
    if (listen(mListenFd, 1) < 0) {
        close(mListenFd);
        mListenFd = -1;
        return -errno;
    }

    if (pipe(mCtrlPipe)) {
        mCtrlPipe[0] = mCtrlPipe[1] = -1;
    }

    mKeepRunning = true;
    if (pthread_create(&mThread, nullptr, MpsIpcService::threadEntry, this) != 0) {
        mKeepRunning = false;
        close(mListenFd);
        mListenFd = -1;
        return -errno;
    }
    return 0;
}

void MpsIpcService::stop()
{
    if (!mKeepRunning)
        return;
    mKeepRunning = false;

    if (mCtrlPipe[1] != -1) {
        char c = 0;
        TEMP_FAILURE_RETRY(write(mCtrlPipe[1], &c, 1));
    }
    if (mThread) {
        pthread_join(mThread, nullptr);
        mThread = 0;
    }
    if (mCtrlPipe[0] != -1) { close(mCtrlPipe[0]); mCtrlPipe[0] = -1; }
    if (mCtrlPipe[1] != -1) { close(mCtrlPipe[1]); mCtrlPipe[1] = -1; }
    if (mClientFd >= 0) { close(mClientFd); mClientFd = -1; }
    if (mListenFd >= 0) { close(mListenFd); mListenFd = -1; }
}

void MpsIpcService::sendToClient(const CMessage &message)
{
    if (mClientFd < 0)
        return;
    writeFrame(mClientFd, message);
}

void MpsIpcService::writeFrame(int fd, const CMessage &message)
{
    char buf[MPS_IPC_MAX_BUF];
    int pktLen = message.writeObject(buf + MPS_IPC_LEN_PREFIX, MPS_IPC_MAX_MSG);
    if (pktLen < 0)
        return;

    char lenStr[MPS_IPC_LEN_PREFIX + 1] = {0};
    snprintf(lenStr, sizeof(lenStr), "%05d", pktLen);
    memcpy(buf, lenStr, MPS_IPC_LEN_PREFIX);

    int total = pktLen + MPS_IPC_LEN_PREFIX;
    int off = 0;
    while (off < total) {
        ssize_t n = TEMP_FAILURE_RETRY(send(fd, buf + off, total - off, MSG_NOSIGNAL));
        if (n <= 0) {
            /* client gone; drop it so accept loop re-arms */
            if (fd == mClientFd) {
                close(mClientFd);
                mClientFd = -1;
            }
            return;
        }
        off += n;
    }
}

bool MpsIpcService::readFrame(int fd, CMessage &msg)
{
    char buf[MPS_IPC_MAX_BUF];

    int cur = 0;
    while (cur < MPS_IPC_LEN_PREFIX) {
        ssize_t n = TEMP_FAILURE_RETRY(read(fd, buf + cur, MPS_IPC_LEN_PREFIX - cur));
        if (n <= 0)
            return false;
        cur += n;
    }

    char lenStr[MPS_IPC_LEN_PREFIX + 1] = {0};
    memcpy(lenStr, buf, MPS_IPC_LEN_PREFIX);
    int msgLen = atoi(lenStr);
    if (msgLen <= 0 || msgLen > MPS_IPC_MAX_MSG)
        return false;

    cur = 0;
    while (cur < msgLen) {
        ssize_t n = TEMP_FAILURE_RETRY(read(fd, buf + cur, msgLen - cur));
        if (n <= 0)
            return false;
        cur += n;
    }

    msg.readObject(buf, msgLen);
    return true;
}

void *MpsIpcService::threadEntry(void *arg)
{
    ((MpsIpcService*)arg)->serverLoop();
    return nullptr;
}

void MpsIpcService::serverLoop()
{
    while (mKeepRunning) {
        /* accept a client if none */
        if (mClientFd < 0) {
            struct pollfd pfds[2];
            pfds[0].fd = mCtrlPipe[0]; pfds[0].events = POLLIN; pfds[0].revents = 0;
            pfds[1].fd = mListenFd;   pfds[1].events = POLLIN; pfds[1].revents = 0;
            int rc = poll(pfds, 2, 1000);
            if (rc > 0 && (pfds[0].revents & POLLIN)) {
                char c = 0;
                TEMP_FAILURE_RETRY(read(mCtrlPipe[0], &c, 1));
                break;
            }
            if (rc > 0 && (pfds[1].revents & POLLIN)) {
                int c = TEMP_FAILURE_RETRY(accept4(mListenFd, nullptr, nullptr, SOCK_CLOEXEC));
                if (c >= 0)
                    mClientFd = c;
            }
            continue;
        }

        /* read frames from the connected client */
        struct pollfd pfds[2];
        pfds[0].fd = mCtrlPipe[0]; pfds[0].events = POLLIN; pfds[0].revents = 0;
        pfds[1].fd = mClientFd;    pfds[1].events = POLLIN; pfds[1].revents = 0;
        int rc = poll(pfds, 2, 1000);
        if (rc <= 0)
            continue;

        if (pfds[0].revents & POLLIN) {
            char c = 0;
            TEMP_FAILURE_RETRY(read(mCtrlPipe[0], &c, 1));
            break;
        }

        if (pfds[1].revents & (POLLIN | POLLERR | POLLHUP)) {
            CMessage msg;
            if (!readFrame(mClientFd, msg)) {
                /* client gone */
                close(mClientFd);
                mClientFd = -1;
                continue;
            }
            if (mHandler)
                mHandler->sendMessage(msg);
        }
    }

    if (mClientFd >= 0) { close(mClientFd); mClientFd = -1; }
}

}  /* namespace atc_mm_ipc */
