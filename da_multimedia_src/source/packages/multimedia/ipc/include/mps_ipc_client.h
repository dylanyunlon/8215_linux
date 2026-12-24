#ifndef MPS_IPC_CLIENT_H
#define MPS_IPC_CLIENT_H

/*
 * Lightweight abstract-socket IPC client for the mediaplayerserver cross-process
 * transport. Replaces the D-Bus client to avoid libdbus multi-threading
 * reply-stall issues.
 *
 * One-to-one mirror of the carplay UStreamSkClient model but trimmed to the
 * essentials: connect an abstract unix socket, a background poll thread reads
 * length-prefixed CMessage frames and forwards them to an upper-layer handler
 * (which dispatches replies/indications). Outbound messages are written
 * synchronously by the calling thread.
 *
 * Wire format (same as carlink utils/ipc): 5-byte ASCII decimal length prefix
 * (no NUL) followed by the CMessage payload produced by writeObject().
 */

#include <pthread.h>
#include <string>
#include <functional>
#include "cmessagehandler.h"

namespace atc_mm_ipc {

class MpsIpcClient {
public:
    /* Called once when the connection drops after being established.
     * Invoked from the receiver thread; must not block or call back into
     * the client. Set before connect(). */
    typedef std::function<void()> DisconnectedCallback;

    /* handler receives every inbound CMessage (replies + indications). */
    MpsIpcClient(const std::string &abstractSocketName,
                 CMessageHandler *handler);
    ~MpsIpcClient();

    /* Register a one-shot callback fired when an established connection
     * is lost (server died / socket error). Pass nullptr to disable. */
    void setDisconnectedCallback(DisconnectedCallback cb);

    /* Connect to the server's abstract socket. Returns 0 on success.
     * Spawns the receiver thread; reconnect is attempted periodically if
     * the server is not yet up. */
    int connect();

    /* Tear down: stop the receiver thread, close the socket. */
    void disconnect();

    /* Send a CMessage to the server (blocks until the full frame is written).
     * No reply is awaited here -- the upper layer pairs requests with replies
     * by msgId in its handleMessage. */
    void sendMessageToService(const atc_mm_ipc::CMessage &message);

    bool isConnected() const { return mConnected; }

private:
    static void *threadEntry(void *arg);
    void receiveLoop();

    std::string                         mSocketName;
    CMessageHandler                    *mHandler;
    int                                 mFd;
    bool                                mConnected;
    bool                                mKeepReading;
    pthread_t                           mThread;
    int                                 mCtrlPipe[2];   /* wakeup/exit */
    DisconnectedCallback                mOnDisconnected;
    bool                                mDisconnectFired;  /* one-shot guard */
};

}  /* namespace atc_mm_ipc */

#endif /* MPS_IPC_CLIENT_H */
