#ifndef MPS_TYPES_H
#define MPS_TYPES_H

/*
 * Cross-process protocol between the atcVideo/atcMusic apps (via libmsdkclient)
 * and the mediaplayerserver daemon. Replaces the previous D-Bus method-call
 * scheme, which suffered from libdbus multi-threading reply-stall issues
 * (send_with_reply_and_block racing the dispatch thread's read_write/dispatch,
 * replies sitting in the incoming queue matched to no pending call).
 *
 * Transport: abstract unix socket, fire-and-forget + request/reply pairing by
 * msgId. Mirrors the carplay IPC model (carlink/utils/ipc/UStreamSkClient/
 * UStreamSkService + multimedia/ipc/utils CMessage).
 *
 * Message layout (atc_mm_ipc::CMessage):
 *   what : command / indication / reply discriminant (see MpsWhat below)
 *   arg1 : msgId (request/reply pairing) for CMD with reply; or infoType/errorType
 *   arg2 : int payload (positionMs / state / extra ...)
 *   putExtra : variable-length data (uri string / nativedata blob / socket name)
 *
 * Reply messages set the REPLY bit in `what`; `arg1` echoes the request's msgId.
 */

/* Socket abstract namespace (both client and server use this name). */
#define MPS_SOCKET_NAME         "mediaplayerserver"

/* Reply bit OR'd into `what` for responses to CMD_* requests. */
#define MPS_REPLY_FLAG          0x80000000

/* Message IDs (CMessage.what). Low values = commands (client->server),
 * mid values = indications (server->client, async push), reply = |REPLY_FLAG. */
enum MpsWhat {
    /* ---- commands (client -> server) ---- */
    MPS_CMD_NEWPLAYER          = 0x100,  /* setup a MediaPlayer; reply: arg2=ok(0/1) */
    MPS_CMD_DELETEPLAYER       = 0x101,  /* tear down the MediaPlayer */
    MPS_CMD_OPENURI           = 0x102,  /* extra("uri",string); reply: arg2=ok */
    MPS_CMD_PLAY              = 0x103,
    MPS_CMD_PAUSE             = 0x104,
    MPS_CMD_RESUME            = 0x105,
    MPS_CMD_STOP              = 0x106,
    MPS_CMD_RESET             = 0x107,
    MPS_CMD_SEEK              = 0x108,  /* arg2=positionMs; extra("mode",int); reply */
    MPS_CMD_GETPOSITION       = 0x109,  /* reply: arg2=posMs */
    MPS_CMD_GETDURATION       = 0x10a,  /* reply: arg2=durMs */
    MPS_CMD_SETVIDEOSURFACE_FD    = 0x10b,  /* extra("socket",string); reply */
    MPS_CMD_SETVIDEOSURFACE_DATA  = 0x10c,  /* extra("nativedata",array); reply: arg2=ok */
    MPS_CMD_RELEASEVIDEOSURFACE   = 0x10d,  /* reply */

    /* ---- indications (server -> client, async push) ---- */
    MPS_IND_STATE_CHANGED     = 0x200,  /* arg2 = MpsPlayState */
    MPS_IND_INFO_NOTIFY       = 0x201,  /* arg1 = infoType, arg2 = extra */
    MPS_IND_ERROR             = 0x202,  /* arg1 = errorType, arg2 = extra */
};

/* Mirror of MediaPlayer::media_play_state for cross-process use. */
enum MpsPlayState {
    MPS_STATE_PAUSED  = 0,
    MPS_STATE_PLAYING = 1,
    MPS_STATE_STOPPED = 2,
    MPS_STATE_ERROR   = 3,
};

#endif /* MPS_TYPES_H */
