/* mediaplayerserver daemon entry point.
 *
 * Installs signal handlers, constructs the socket-based stub (which starts a
 * MpsIpcService listening on the abstract socket "mediaplayerserver"),
 * then idles until SIGUSR1/SIGTERM requests exit.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <memory>
#include <thread>
#include <chrono>

#include "atcmediaplayerstubimpl.hpp"

static bool g_fgexitDaemon = false;

static void sig_handler(int sig_nr, siginfo_t *info, void *myact)
{
    switch (sig_nr) {
    case SIGUSR1:
    case SIGTERM:
        fprintf(stderr, "[mediaplayerserver] signal %d, exiting\n", sig_nr);
        g_fgexitDaemon = true;
        break;
    default:
        break;
    }
}

int main(int argc, char **argv)
{
    printf("[mediaplayerserver] start\n");

    /* optional: redirect stdout/stderr to a log file */
    if (argc >= 2 && atoi(argv[1]) == 1) {
        const char *log_path = (argc >= 3) ? argv[2] : "/data/mediaplayer.log";
        int fd = open(log_path, O_RDWR | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            dup2(fd, 0);
            dup2(fd, 1);
            dup2(fd, 2);
            close(fd);
        }
    }

    /* construct the stub: starts the MpsIpcService listening on
     * MPS_SOCKET_NAME and spawns the CMessageHandler queue thread */
    std::shared_ptr<ATCMediaPlayerStubImpl> service =
        std::make_shared<ATCMediaPlayerStubImpl>();

    /* install signal handlers */
    struct sigaction new_action;
    new_action.sa_flags = SA_SIGINFO;
    new_action.sa_sigaction = sig_handler;
    sigemptyset(&new_action.sa_mask);
    sigaction(SIGUSR1, &new_action, NULL);
    sigaction(SIGTERM, &new_action, NULL);

    /* idle loop until exit requested */
    std::chrono::milliseconds dur(20);
    while (!g_fgexitDaemon)
        std::this_thread::sleep_for(dur);

    /* graceful shutdown */
    fprintf(stderr, "[mediaplayerserver] shutting down\n");
    service->stopAll();
    fprintf(stderr, "[mediaplayerserver] exit\n");
    return 0;
}
