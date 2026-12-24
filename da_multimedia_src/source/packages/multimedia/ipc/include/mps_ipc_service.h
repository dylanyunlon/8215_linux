#ifndef MPS_IPC_SERVICE_H
#define MPS_IPC_SERVICE_H

/*
 * Lightweight abstract-socket IPC server for the mediaplayerserver daemon.
 * Listens on an abstract unix socket, accepts ONE client connection (the
 * lvgl_home process via libmsdkclient), and runs a background poll thread
 * that reads length-prefixed CMessage frames and forwards them to an
 * upper-layer handler (which routes CMD_* to MediaPlayer and sends replies).
 *
 * Single-client design: when a client disconnects we go back to accepting.
 * No thread pool -- the upper handler runs on its own CMessageHandler thread,
 * so accept/receive here stays non-blocking on the handler.
 */

#include <pthread.h>
#include <string>
#include "cmessagehandler.h"

namespace atc_mm_ipc {

class MpsIpcService {
public:
    /* handler receives every inbound CMessage (CMD_* requests). */
    MpsIpcService(const std::string &abstractSocketName,
                  atc_mm_ipc::CMessageHandler *handler);
    ~MpsIpcService();

    /* Bind + listen on the abstract socket and start the accept/receive
     * thread. Returns 0 on success. */
    int start();
    void stop();

    /* Push a CMessage (reply / indication) to the connected client.
     * No-op if no client is connected. */
    void sendToClient(const atc_mm_ipc::CMessage &message);

private:
    static void *threadEntry(void *arg);
    void serverLoop();          /* accept + read frames */
    bool readFrame(int fd, CMessage &msg);
    void writeFrame(int fd, const CMessage &msg);

    std::string                         mSocketName;
    CMessageHandler                    *mHandler;
    int                                 mListenFd;
    int                                 mClientFd;     /* -1 if none */
    pthread_t                           mThread;
    bool                                mKeepRunning;
    int                                 mCtrlPipe[2];
};

}  /* namespace atc_mm_ipc */

#endif /* MPS_IPC_SERVICE_H */
