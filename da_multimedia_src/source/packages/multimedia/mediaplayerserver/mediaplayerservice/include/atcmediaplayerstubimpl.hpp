#ifndef ATCMEDIAPLAYERSTUBIMPL_H_
#define ATCMEDIAPLAYERSTUBIMPL_H_

#include <string>
#include <mutex>
#include "atcmediaplayer.h"
#include "mps_types.h"
#include "cmessagehandler.h"
#include "mps_ipc_service.h"

/*
 * mediaplayerserver socket-based stub.
 *
 * Replaces the previous D-Bus stub (atcmediaplayerstubimpl.cpp) to avoid the
 * libdbus multi-threading reply-stall issue. Uses abstract unix socket IPC
 * (multimedia/ipc MpsIpcService + atc_mm_ipc CMessage), the same model
 * carplay uses for its control plane.
 *
 * Single-client design: one lvgl_home process connects; one MediaPlayer
 * instance is owned by the stub. Method requests (CMD_*) arrive via
 * handleMessage, are routed to the MediaPlayer, and a reply is sent back
 * carrying the same msgId. State/info/error changes are pushed to the client
 * as indications (IND_*).
 *
 * Lifecycle: constructed in daemon main(), starts the MpsIpcService
 * listening on MPS_SOCKET_NAME, idles until SIGUSR1/SIGTERM requests exit.
 */
class ATCMediaPlayerStubImpl : public atc_mm_ipc::CMessageHandler {
public:
    ATCMediaPlayerStubImpl();
    virtual ~ATCMediaPlayerStubImpl();

    /* Called from daemon main loop on exit to tear down the player + service */
    void stopAll();

protected:
    /* CMessageHandler: routes incoming CMD_* messages to MediaPlayer methods
     * and sends back a reply (same what | MPS_REPLY_FLAG, arg1=msgId). */
    int handleMessage(const atc_mm_ipc::CMessage &message) override;

private:
    /* ---- socket service ---- */
    void startService();
    /* Send one CMessage to the connected client (used for replies). */
    void sendReply(int whatReq, int msgId, long arg2);
    /* Push an indication (IND_*) to the client. */
    void sendIndication(int whatInd, int arg1, int arg2);

    /* ---- MediaPlayer callback trampolines (static) ----
     * MediaPlayer invokes these on its internal thread; we forward to
     * sendIndication() so the client gets the async event. */
    static void stateCallback(int newState, void* userData);
    static void infoCallback(int infoType, int extra, void* userData);
    static void errorCallback(int errorType, int extra, void* userData);

    /* ---- per-command handlers (called from handleMessage) ---- */
    void handleNewPlayer(const atc_mm_ipc::CMessage &msg);
    void handleDeletePlayer(const atc_mm_ipc::CMessage &msg);
    void handleOpenUri(const atc_mm_ipc::CMessage &msg);
    void handleControl(int what, int msgId);          /* play/pause/resume/stop/reset */
    void handleSeek(const atc_mm_ipc::CMessage &msg);
    void handleGetPosition(int msgId);
    void handleGetDuration(int msgId);
    void handleSetVideoSurfaceFd(const atc_mm_ipc::CMessage &msg);
    void handleSetVideoSurfaceData(const atc_mm_ipc::CMessage &msg);
    void handleReleaseVideoSurface(int msgId);

    /* ---- members ---- */
    atc_mm_ipc::MpsIpcService *mService;
    MediaPlayer *mPlayer;          /* owned; NULL until CMD_NEWPLAYER */
    int mVideoSurfaceFd;           /* dma-buf fd received via SCM_RIGHTS, -1 if none */
    void *mSurface;                /* rebuilt IAtcSurface* */

    /* serialize access to mPlayer / mSurface from concurrent indications */
    std::mutex mLock;

    /* singleton for static callback trampolines (single client) */
    static ATCMediaPlayerStubImpl *sInstance;
};

#endif /* ATCMEDIAPLAYERSTUBIMPL_H_ */
