/*
 * MpsIpcClient implementation: abstract-socket client for libmsdkclient.
 */

#include "mps_ipc_client.h"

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
#include <vector>

#ifndef TEMP_FAILURE_RETRY
#define TEMP_FAILURE_RETRY(exp) ({         \
    __typeof__(exp) _rc;                  \
    do {                                   \
        _rc = (exp);                       \
    } while (_rc == -1 && errno == EINTR); \
    _rc; })
#endif

#define MPS_IPC_LOG_TAG "[MpsIpcClient]"
#define MPS_IPC_MAX_MSG        10240
#define MPS_IPC_LEN_PREFIX    5
#define MPS_IPC_MAX_BUF       (MPS_IPC_MAX_MSG + MPS_IPC_LEN_PREFIX)
#define MPS_IPC_POLL_MS       1000

using atc_mm_ipc::CMessage;
using atc_mm_ipc::CMessageHandler;

namespace atc_mm_ipc {

MpsIpcClient::MpsIpcClient(const std::string &socketName, CMessageHandler *handler)
    : mSocketName(socketName)
    , mHandler(handler)
    , mFd(-1)
    , mConnected(false)
    , mKeepReading(false)
    , mThread(0)
    , mDisconnectFired(true)   /* disarmed until first successful connect */
{
    mCtrlPipe[0] = mCtrlPipe[1] = -1;
}

MpsIpcClient::~MpsIpcClient()
{
    disconnect();
}

void MpsIpcClient::setDisconnectedCallback(DisconnectedCallback cb)
{
    mOnDisconnected = cb;
}

int MpsIpcClient::connect()
{
    if (mKeepReading)
        return 0;

    mFd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (mFd < 0) {
        return -errno;
    }

    if (pipe(mCtrlPipe)) {
        mCtrlPipe[0] = mCtrlPipe[1] = -1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    /* abstract namespace: sun_path[0] is NUL, name starts at [1] */
    strncpy(addr.sun_path + 1, mSocketName.c_str(), sizeof(addr.sun_path) - 2);

    if (::connect(mFd, (struct sockaddr*)&addr,
                  offsetof(struct sockaddr_un, sun_path) + 1 + mSocketName.length()) < 0) {
        /* EINPROGRESS for non-blocking connect; the poll loop retries. */
    } else {
        mConnected = true;
        mDisconnectFired = false;   /* arm disconnect notification */
    }

    mKeepReading = true;
    if (pthread_create(&mThread, nullptr, MpsIpcClient::threadEntry, this) != 0) {
        mKeepReading = false;
        return -errno;
    }
    return 0;
}

void MpsIpcClient::disconnect()
{
    if (!mKeepReading)
        return;
    mKeepReading = false;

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
    if (mFd >= 0) { close(mFd); mFd = -1; }
    mConnected = false;
}

void MpsIpcClient::sendMessageToService(const CMessage &message)
{
    if (mFd < 0)
        return;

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
        ssize_t n = TEMP_FAILURE_RETRY(send(mFd, buf + off, total - off, MSG_NOSIGNAL));
        if (n <= 0) {
            /* socket broken: let the poll loop detect and reconnect */
            mConnected = false;
            return;
        }
        off += n;
    }
}

void *MpsIpcClient::threadEntry(void *arg)
{
    ((MpsIpcClient*)arg)->receiveLoop();
    return nullptr;
}

void MpsIpcClient::receiveLoop()
{
    char *buf = new char[MPS_IPC_MAX_BUF];
    if (!buf)
        return;

    while (mKeepReading) {
        /* Fire the one-shot disconnect callback if an established connection
         * was lost since the last iteration (read failure / send failure).
         * mDisconnectFired is armed on successful connect and cleared here. */
        if (!mConnected && !mDisconnectFired) {
            mDisconnectFired = true;
            if (mOnDisconnected)
                mOnDisconnected();
        }

        std::vector<struct pollfd> fds;
        fds.reserve(2);
        fds.push_back({.fd = mCtrlPipe[0], .events = POLLIN, .revents = 0});
        fds.push_back({.fd = mFd, .events = POLLIN, .revents = 0});

        int rc = poll(fds.data(), fds.size(), mConnected ? -1 : MPS_IPC_POLL_MS);
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            continue;
        }

        /* reconnect attempt if not connected */
        if (!mConnected) {
            struct sockaddr_un addr;
            memset(&addr, 0, sizeof(addr));
            addr.sun_family = AF_UNIX;
            strncpy(addr.sun_path + 1, mSocketName.c_str(), sizeof(addr.sun_path) - 2);
            if (::connect(mFd, (struct sockaddr*)&addr,
                          offsetof(struct sockaddr_un, sun_path) + 1 + mSocketName.length()) == 0) {
                mConnected = true;
                mDisconnectFired = false;   /* re-arm for the new session */
            }
            continue;
        }

        if (fds[0].revents & POLLIN) {
            char c = 0;
            TEMP_FAILURE_RETRY(read(mCtrlPipe[0], &c, 1));
            break;  /* exit signal */
        }

        if (fds[1].revents & (POLLIN | POLLERR | POLLHUP)) {
            /* read length prefix */
            int cur = 0;
            while (cur < MPS_IPC_LEN_PREFIX) {
                ssize_t n = TEMP_FAILURE_RETRY(read(mFd, buf + cur, MPS_IPC_LEN_PREFIX - cur));
                if (n <= 0) { mConnected = false; break; }
                cur += n;
            }
            if (cur < MPS_IPC_LEN_PREFIX)
                continue;

            char lenStr[MPS_IPC_LEN_PREFIX + 1] = {0};
            memcpy(lenStr, buf, MPS_IPC_LEN_PREFIX);
            int msgLen = atoi(lenStr);
            if (msgLen <= 0 || msgLen > MPS_IPC_MAX_MSG) {
                mConnected = false;
                continue;
            }

            cur = 0;
            while (cur < msgLen) {
                ssize_t n = TEMP_FAILURE_RETRY(read(mFd, buf + cur, msgLen - cur));
                if (n <= 0) { mConnected = false; break; }
                cur += n;
            }
            if (cur < msgLen)
                continue;

            CMessage msg;
            msg.readObject(buf, msgLen);
            if (mHandler)
                mHandler->sendMessage(msg);
        }
    }

    delete[] buf;
}

}  /* namespace atc_mm_ipc */
