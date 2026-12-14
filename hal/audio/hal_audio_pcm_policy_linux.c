#include "hal_audio_pcm_policy.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <unistd.h>

_Static_assert(sizeof(struct hcn_pcm_event) == 56, "PCM event ABI");
_Static_assert(sizeof(struct hcn_pcm_reply) == 12, "PCM reply ABI");

int hal_audio_pcm_policy_open(void)
{
    int descriptor = open("/dev/hcn_audio_policy", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    return descriptor < 0 ? -errno : descriptor;
}

int hal_audio_pcm_policy_read_event(int descriptor, struct hcn_pcm_event *event,
                                   int timeout_ms)
{
    struct pollfd request = { descriptor, POLLIN, 0 };
    ssize_t length;
    int result;

    if (descriptor < 0 || event == NULL || timeout_ms < 0 || timeout_ms > 100)
        return -EINVAL;
    result = poll(&request, 1, timeout_ms);
    if (result < 0)
        return -errno;
    if (result == 0)
        return -EAGAIN;
    if (request.revents & POLLNVAL)
        return -EBADF;
    if (!(request.revents & POLLIN))
        return -EIO;
    length = read(descriptor, event, sizeof(*event));
    if (length < 0)
        return -errno;
    return length == (ssize_t)sizeof(*event) ? 0 : -EIO;
}

static int pcm_policy_ioctl(int descriptor, unsigned long command,
                            const struct hcn_pcm_reply *reply)
{
    if (descriptor < 0 || reply == NULL || reply->stream_id >= HCN_PCM_STREAMS ||
        reply->gain_q16 > HCN_PCM_GAIN_ONE)
        return -EINVAL;
    return ioctl(descriptor, command, reply) < 0 ? -errno : 0;
}

int hal_audio_pcm_policy_reply(int descriptor, const struct hcn_pcm_reply *reply)
{
    return pcm_policy_ioctl(descriptor, HCN_PCM_POLICY_REPLY, reply);
}

int hal_audio_pcm_policy_update(int descriptor, const struct hcn_pcm_reply *reply)
{
    return pcm_policy_ioctl(descriptor, HCN_PCM_POLICY_UPDATE, reply);
}

int hal_audio_pcm_policy_close(int descriptor)
{
    if (descriptor < 0)
        return -EINVAL;
    return close(descriptor) < 0 ? -errno : 0;
}
