/*
 * Client-side proxy implementation for the mediaplayerserver daemon.
 *
 * Replaces the previous D-Bus version, which suffered from libdbus
 * multi-threading reply-stall issues (send_with_reply_and_block racing the
 * dispatch thread's read_write/dispatch, replies sitting in the incoming
 * queue matched to no pending call).
 *
 * Each MediaPlayer method is translated into a CMessage request sent over an
 * abstract unix socket (multimedia/ipc MpsIpcClient + multimedia/ipc/utils
 * CMessage), the same model carplay uses for its control plane. Asynchronous
 * events (state/info/error) arrive as indications (IND_*) on the same socket
 * and are forwarded to the callbacks registered by the application.
 *
 * Synchronous request/reply: the public API is blocking. Each request carries
 * a monotonic msgId in arg1; the server's reply sets MPS_REPLY_FLAG in `what`
 * and echoes msgId in arg1. We pair them with a condition_variable on the
 * CMessageHandler thread (handleMessage runs there, the caller blocks on the
 * worker thread).
 *
 * Surface handover (mirrors the server stub):
 *   1.  IAtcSurface_getNativeData() extracts the dma-buf fd(s) and a
 *       native-data blob from the app-side IAtcSurface.
 *   2.  The fd is sent to the server over a separate abstract Unix socket
 *       (SCM_RIGHTS).  The server connects to the socket name we pass in the
 *       CMD_SETVIDEOSURFACE_FD message.
 *   3.  The native-data blob is sent as a byte-array extra in the
 *       CMD_SETVIDEOSURFACE_DATA message.  The server combines the fd and
 *       the blob via atc_createsurface_from_nativedata().
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <stdarg.h>
#include <syslog.h>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>

#include "atcmediaplayer.h"
#include "mps_types.h"
#include "mps_ipc_client.h"
#include "cmessagehandler.h"
#include "atcsurface.h"

#define MPS_CLIENT_TAG  "[msdkclient]"

/* Reply wait timeout (ms). Finite so a vanished daemon or a lost reply can't
 * block the caller forever. openUri can take longer (demux probe). */
#define MPS_REPLY_TIMEOUT_MS          3000
#define MPS_OPENURI_TIMEOUT_MS        10000
#define MPS_CONNECT_WAIT_MS           5000   /* setup() waits this long for the daemon */
#define MPS_DELETE_TIMEOUT_MS         1000   /* best-effort deleteplayer in dtor */

static void mps_log(const char *fmt, ...)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    char body[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);

    syslog(LOG_INFO, "%s [%ld.%03d][t%ld] %s",
        MPS_CLIENT_TAG,
        (long)tv.tv_sec, (int)(tv.tv_usec / 1000),
        (long)syscall(SYS_gettid), body);
}

#define MPS_LOG(fmt, ...)  mps_log(fmt, ##__VA_ARGS__)

/* ---- ancillary fd send (SCM_RIGHTS) ---- */
static int mps_ancil_send_fd(int sock, int fd)
{
    struct msghdr msghdr;
    struct iovec iov;
    char dummy = 'F';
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

    cmsg = CMSG_FIRSTHDR(&msghdr);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cmsg), &fd, sizeof(int));

    return (sendmsg(sock, &msghdr, 0) >= 0) ? 0 : -1;
}

/* context for the accept-and-send-fd thread */
struct AcceptSendCtx {
    int listen_sock;
    int fd;
    bool ok;
};

static void* acceptAndSendFd(void* arg)
{
    AcceptSendCtx* ctx = (AcceptSendCtx*)arg;
    ctx->ok = false;

    struct timeval tv = { 5, 0 };  /* 5s timeout */
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(ctx->listen_sock, &rfds);

    int sel = select(ctx->listen_sock + 1, &rfds, NULL, NULL, &tv);
    if (sel <= 0) {
        MPS_LOG("acceptor: select=%d (%s)", sel, sel < 0 ? strerror(errno) : "timeout");
        return NULL;
    }

    int conn_sock = accept(ctx->listen_sock, NULL, NULL);
    if (conn_sock < 0) {
        MPS_LOG("acceptor: accept failed: %s", strerror(errno));
        return NULL;
    }
    MPS_LOG("acceptor: server connected, sending fd=%d", ctx->fd);

    int sret = mps_ancil_send_fd(conn_sock, ctx->fd);
    if (sret == 0) {
        ctx->ok = true;
        MPS_LOG("acceptor: sendmsg ok");
    } else {
        MPS_LOG("acceptor: sendmsg failed=%d (%s)", sret, strerror(errno));
    }
    close(conn_sock);
    return NULL;
}

/* ============================================================== */
/*  pImpl                                                         */
/* ============================================================== */

using atc_mm_ipc::CMessage;
using atc_mm_ipc::CMessageHandler;
using atc_mm_ipc::MpsIpcClient;

class MediaPlayerPrivate : public CMessageHandler
{
public:
    MediaPlayerPrivate();
    ~MediaPlayerPrivate();

    /* Best-effort CMD_DELETEPLAYER before teardown. Called by ~MediaPlayer. */
    void dispose();

    /* ---- session ---- */
    bool ensureSession();       /* sends CMD_NEWPLAYER if not done yet */
    bool waitForConnection(int timeoutMs);

    /* ---- request/reply helper ----
     * Sends `what` with arg1=msgId, optionally fills extras via builder,
     * waits for the reply (what | MPS_REPLY_FLAG, arg1=msgId).
     * Returns reply.arg2, or -1 on timeout / no connection. */
    int sendAndWait(int what, int msgId,
                    std::function<void(CMessage&)> builder = nullptr,
                    int timeoutMs = MPS_REPLY_TIMEOUT_MS);

    /* ---- control methods ---- */
    bool openUri(const char* uri);
    void play();
    void pause();
    void resume();
    void stop();
    void reset();
    void seek(double positionMs, int mode);
    bool setVideoSurface(void* surface);
    __s64 getPosition();
    __s64 getDuration();

    /* ---- callbacks ---- */
    void setStateCallback(MediaPlayerStateCallback cb, void* ud)
    { m_stateCb = cb; m_stateUserData = ud; }
    void setInfoCallback(MediaPlayerInfoCallback cb, void* ud)
    { m_infoCb = cb; m_infoUserData = ud; }
    void setErrorCallback(MediaPlayerErrorCallback cb, void* ud)
    { m_errorCb = cb; m_errorUserData = ud; }

protected:
    /* CMessageHandler: runs on the handler thread. Routes replies to the
     * waiting worker thread (via m_replyCv) and indications to the user
     * callbacks. NOTE: user callbacks run here; do not call synchronous
     * MediaPlayer methods from within them (would deadlock on m_replyCv). */
    int handleMessage(const CMessage &message) override;

private:
    int nextMsgId() { return ++m_msgIdCounter; }

    MpsIpcClient  *m_ipc;
    bool           m_sessionReady;

    /* reply pairing */
    std::mutex             m_replyMutex;
    std::condition_variable m_replyCv;
    int                    m_expectedMsgId;   /* 0 = none waiting */
    int                    m_replyArg2;
    bool                   m_replyReceived;
    int                    m_msgIdCounter;

    /* callbacks */
    MediaPlayerStateCallback  m_stateCb;
    void*                     m_stateUserData;
    MediaPlayerInfoCallback   m_infoCb;
    void*                     m_infoUserData;
    MediaPlayerErrorCallback  m_errorCb;
    void*                     m_errorUserData;
};

/* ============================================================== */
/*  MediaPlayer (public API – forwards to pImpl)                 */
/* ============================================================== */

MediaPlayer::MediaPlayer()
{
    m_priv = new MediaPlayerPrivate();
}

MediaPlayer::~MediaPlayer()
{
    if (m_priv) {
        MediaPlayerPrivate* p = (MediaPlayerPrivate*)m_priv;
        p->dispose();   /* best-effort: tell the server to release this session */
        delete p;
        m_priv = NULL;
    }
}

bool MediaPlayer::setVideoSurface(void *surface)
{
    return ((MediaPlayerPrivate*)m_priv)->setVideoSurface(surface);
}

bool MediaPlayer::setup()
{
    return ((MediaPlayerPrivate*)m_priv)->ensureSession();
}

bool MediaPlayer::openUri(const char *uri)
{
    return ((MediaPlayerPrivate*)m_priv)->openUri(uri);
}

void MediaPlayer::play()
{
    ((MediaPlayerPrivate*)m_priv)->play();
}

void MediaPlayer::pause()
{
    ((MediaPlayerPrivate*)m_priv)->pause();
}

void MediaPlayer::resume()
{
    ((MediaPlayerPrivate*)m_priv)->resume();
}

void MediaPlayer::stop()
{
    ((MediaPlayerPrivate*)m_priv)->stop();
}

void MediaPlayer::reset()
{
    ((MediaPlayerPrivate*)m_priv)->reset();
}

void MediaPlayer::seek(double positionMs, int mode)
{
    ((MediaPlayerPrivate*)m_priv)->seek(positionMs, mode);
}

void MediaPlayer::setStateCallback(MediaPlayerStateCallback callback, void* userData)
{
    ((MediaPlayerPrivate*)m_priv)->setStateCallback(callback, userData);
}

void MediaPlayer::setInfoCallback(MediaPlayerInfoCallback callback, void* userData)
{
    ((MediaPlayerPrivate*)m_priv)->setInfoCallback(callback, userData);
}

void MediaPlayer::setErrorCallback(MediaPlayerErrorCallback callback, void* userData)
{
    ((MediaPlayerPrivate*)m_priv)->setErrorCallback(callback, userData);
}

__s64 MediaPlayer::getPosition()
{
    return ((MediaPlayerPrivate*)m_priv)->getPosition();
}

__s64 MediaPlayer::getDuration()
{
    return ((MediaPlayerPrivate*)m_priv)->getDuration();
}

/* ============================================================== */
/*  MediaPlayerPrivate implementation                              */
/* ============================================================== */

MediaPlayerPrivate::MediaPlayerPrivate()
    : CMessageHandler("msdkclient")
    , m_ipc(NULL)
    , m_sessionReady(false)
    , m_expectedMsgId(0)
    , m_replyArg2(0)
    , m_replyReceived(false)
    , m_msgIdCounter(0)
    , m_stateCb(NULL)
    , m_stateUserData(NULL)
    , m_infoCb(NULL)
    , m_infoUserData(NULL)
    , m_errorCb(NULL)
    , m_errorUserData(NULL)
{
    /* MpsIpcClient forwards inbound CMessages to this handler's queue via
     * sendMessage(); handleMessage runs on the CMessageHandler thread. */
    m_ipc = new MpsIpcClient(MPS_SOCKET_NAME, this);
    m_ipc->setDisconnectedCallback([this]() {
        /* Fired once from the receiver thread when an established connection
         * is lost (daemon died / socket error). Surface as ServerDied so the
         * app can stop retrying instead of blocking on a vanished daemon. */
        MPS_LOG("connection lost (daemon gone?)");
        if (m_errorCb)
            m_errorCb(MediaPlayer::ServerDied, 0, m_errorUserData);
    });
    m_ipc->connect();

    /* start the handler thread last: handleMessage reads m_ipc etc. */
    startProcess();
    MPS_LOG("client ready, socket=%s", MPS_SOCKET_NAME);
}

MediaPlayerPrivate::~MediaPlayerPrivate()
{
    /* stop the handler thread first so handleMessage can't run during teardown */
    stopProcess();
    if (m_ipc) {
        m_ipc->disconnect();
        delete m_ipc;
        m_ipc = NULL;
    }
}

void MediaPlayerPrivate::dispose()
{
    if (!m_sessionReady)
        return;
    sendAndWait(MPS_CMD_DELETEPLAYER, nextMsgId(), nullptr, MPS_DELETE_TIMEOUT_MS);
    m_sessionReady = false;
}

/* ---- connection / session ---- */

bool MediaPlayerPrivate::waitForConnection(int timeoutMs)
{
    for (int i = 0; i < timeoutMs / 100; ++i) {
        if (m_ipc && m_ipc->isConnected())
            return true;
        usleep(100 * 1000);
    }
    return m_ipc && m_ipc->isConnected();
}

bool MediaPlayerPrivate::ensureSession()
{
    if (m_sessionReady)
        return true;
    if (!m_ipc)
        return false;
    if (!waitForConnection(MPS_CONNECT_WAIT_MS)) {
        MPS_LOG("ensureSession: not connected after %dms", MPS_CONNECT_WAIT_MS);
        return false;
    }
    int msgId = nextMsgId();
    MPS_LOG("-> newplayer msgId=%d", msgId);
    int r = sendAndWait(MPS_CMD_NEWPLAYER, msgId);
    m_sessionReady = (r == 1);
    MPS_LOG("<- newplayer ok=%d", m_sessionReady);
    return m_sessionReady;
}

/* ---- request/reply ---- */

int MediaPlayerPrivate::sendAndWait(int what, int msgId,
                                    std::function<void(CMessage&)> builder,
                                    int timeoutMs)
{
    if (!m_ipc || !m_ipc->isConnected())
        return -1;

    CMessage msg(what);
    msg.arg1 = msgId;
    if (builder)
        builder(msg);

    {
        std::lock_guard<std::mutex> lk(m_replyMutex);
        m_expectedMsgId = msgId;
        m_replyReceived = false;
        m_replyArg2 = 0;
    }

    m_ipc->sendMessageToService(msg);

    std::unique_lock<std::mutex> lk(m_replyMutex);
    bool ok = m_replyCv.wait_for(lk,
        std::chrono::milliseconds(timeoutMs),
        [this]{ return m_replyReceived; });
    m_expectedMsgId = 0;
    if (!ok) {
        MPS_LOG("sendAndWait what=0x%x msgId=%d TIMEOUT", what, msgId);
        return -1;
    }
    return m_replyArg2;
}

/* ---- control methods ---- */

bool MediaPlayerPrivate::openUri(const char* uri)
{
    if (!ensureSession() || !uri)
        return false;
    int msgId = nextMsgId();
    MPS_LOG("-> openuri msgId=%d uri=%s", msgId, uri);
    int r = sendAndWait(MPS_CMD_OPENURI, msgId,
        [uri](CMessage& m) {
            m.putExtra("uri", (const unsigned char*)uri, strlen(uri));
        },
        MPS_OPENURI_TIMEOUT_MS);
    MPS_LOG("<- openuri r=%d", r);
    return (r == 1);
}

void MediaPlayerPrivate::play()
{
    if (!ensureSession()) return;
    int id = nextMsgId();
    sendAndWait(MPS_CMD_PLAY, id);
}

void MediaPlayerPrivate::pause()
{
    if (!ensureSession()) return;
    int id = nextMsgId();
    sendAndWait(MPS_CMD_PAUSE, id);
}

void MediaPlayerPrivate::resume()
{
    if (!ensureSession()) return;
    int id = nextMsgId();
    sendAndWait(MPS_CMD_RESUME, id);
}

void MediaPlayerPrivate::stop()
{
    if (!ensureSession()) return;
    int id = nextMsgId();
    sendAndWait(MPS_CMD_STOP, id);
}

void MediaPlayerPrivate::reset()
{
    if (!ensureSession()) return;
    int id = nextMsgId();
    sendAndWait(MPS_CMD_RESET, id);
}

void MediaPlayerPrivate::seek(double positionMs, int mode)
{
    if (!ensureSession()) return;
    int msgId = nextMsgId();
    int posMs = (int)positionMs;
    MPS_LOG("-> seek msgId=%d pos=%dms mode=%d", msgId, posMs, mode);
    sendAndWait(MPS_CMD_SEEK, msgId,
        [posMs, mode](CMessage& m) {
            m.arg2 = posMs;
            m.putExtra("mode", (int)mode);
        });
}

__s64 MediaPlayerPrivate::getPosition()
{
    if (!ensureSession()) return 0;
    int msgId = nextMsgId();
    int r = sendAndWait(MPS_CMD_GETPOSITION, msgId);
    return (r < 0) ? 0 : (__s64)r;
}

__s64 MediaPlayerPrivate::getDuration()
{
    if (!ensureSession()) return 0;
    int msgId = nextMsgId();
    int r = sendAndWait(MPS_CMD_GETDURATION, msgId);
    /* The daemon sends duration in milliseconds (MediaPlayer::getDuration()
     * returns us, but us values for long media overflow int32 arg2). Restore
     * us here so the app-side contract matches the in-process MediaPlayer:
     * getPosition() returns ms, getDuration() returns us. Apps that divide
     * by 1000 (us->ms) or by US_PER_SEC (us->sec) keep working unchanged. */
    return (r < 0) ? 0 : (__s64)r * 1000;
}

/* ---- surface handover ---- */

bool MediaPlayerPrivate::setVideoSurface(void* surface)
{
    MPS_LOG("-> setVideoSurface surface=%p", surface);
    if (!ensureSession() || !surface)
        return false;

    IAtcSurface* atcSurface = (IAtcSurface*)surface;

    /* 1. extract native data (fd + blob) from the app-side surface */
    int fds[4];
    int n_fds = 4;
    u_int32_t data_size = 0;
    u_int8_t* native_data = IAtcSurface_getNativeData(atcSurface, fds, &n_fds, &data_size);
    if (!native_data || n_fds < 1 || data_size == 0) {
        MPS_LOG("getNativeData failed (n_fds=%d, size=%u)", n_fds, data_size);
        return false;
    }
    MPS_LOG("surface native data: n_fds=%d, size=%u", n_fds, data_size);

    /* 2. create an abstract unix socket for the server to connect */
    int listen_sock = socket(PF_UNIX, SOCK_STREAM, 0);
    if (listen_sock < 0) {
        MPS_LOG("socket() failed: %s", strerror(errno));
        return false;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    char socket_name[64];
    snprintf(socket_name, sizeof(socket_name),
        "mps_surface_%d_%d", (int)getpid(), (int)m_msgIdCounter);
    /* abstract namespace: first byte is NUL */
    snprintf(addr.sun_path + 1, sizeof(addr.sun_path) - 1, "%s", socket_name);

    if (bind(listen_sock, (struct sockaddr*)&addr,
             sizeof(sa_family_t) + 1 + strlen(socket_name)) < 0) {
        MPS_LOG("bind() failed: %s", strerror(errno));
        close(listen_sock);
        return false;
    }
    listen(listen_sock, 1);
    MPS_LOG("listening on abstract socket '%s' (fd=%d)", socket_name, listen_sock);

    /* 3. start a thread to accept the server's connection and send the fd.
     *    Runs concurrently with the blocking sendAndWait below, because the
     *    server connects to our socket while handling CMD_SETVIDEOSURFACE_FD
     *    -- if we blocked on the reply without a separate acceptor thread,
     *    we would deadlock. */
    AcceptSendCtx ctx;
    ctx.listen_sock = listen_sock;
    ctx.fd = fds[0];
    ctx.ok = false;
    pthread_t accept_tid;
    if (pthread_create(&accept_tid, NULL, acceptAndSendFd, &ctx) != 0) {
        MPS_LOG("pthread_create failed: %s", strerror(errno));
        close(listen_sock);
        return false;
    }

    /* 4. tell the server the socket name; it connects + recvs the fd */
    int fdMsgId = nextMsgId();
    int r = sendAndWait(MPS_CMD_SETVIDEOSURFACE_FD, fdMsgId,
        [socket_name](CMessage& m) {
            m.putExtra("socket",
                (const unsigned char*)socket_name, strlen(socket_name));
        });
    if (r < 0) {
        MPS_LOG("setvideosurfacefd sendAndWait failed");
    }

    /* 5. wait for the accept thread to finish sending the fd */
    pthread_join(accept_tid, NULL);
    close(listen_sock);
    if (!ctx.ok) {
        MPS_LOG("failed to send surface fd to server");
        return false;
    }
    MPS_LOG("sent surface fd=%d to server", fds[0]);

    /* 6. send the native-data blob */
    int dataMsgId = nextMsgId();
    r = sendAndWait(MPS_CMD_SETVIDEOSURFACE_DATA, dataMsgId,
        [native_data, data_size](CMessage& m) {
            m.putExtra("nativedata", native_data, data_size);
        });
    MPS_LOG("<- setvideosurfacedata r=%d", r);
    if (r != 1) {
        MPS_LOG("surface handover failed");
        return false;
    }

    MPS_LOG("surface handover complete");
    return true;
}

/* ---- message router ---- */

int MediaPlayerPrivate::handleMessage(const CMessage &message)
{
    int what = message.what;

    if (what & MPS_REPLY_FLAG) {
        int msgId = message.arg1;
        std::lock_guard<std::mutex> lk(m_replyMutex);
        if (msgId == m_expectedMsgId) {
            m_replyArg2 = message.arg2;
            m_replyReceived = true;
            m_replyCv.notify_one();
        }
        return 0;
    }

    /* indication (server -> client, async push) */
    switch (what) {
    case MPS_IND_STATE_CHANGED:
        /* arg2 = newState */
        if (m_stateCb)
            m_stateCb(message.arg2, m_stateUserData);
        break;
    case MPS_IND_INFO_NOTIFY:
        /* arg1 = infoType, arg2 = extra */
        if (m_infoCb)
            m_infoCb(message.arg1, message.arg2, m_infoUserData);
        break;
    case MPS_IND_ERROR:
        /* arg1 = errorType, arg2 = extra */
        if (m_errorCb)
            m_errorCb(message.arg1, message.arg2, m_errorUserData);
        break;
    default:
        MPS_LOG("unknown indication what=0x%x", what);
        break;
    }
    return 0;
}
