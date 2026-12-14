#ifndef HAL_AUDIO_PCM_POLICY_H
#define HAL_AUDIO_PCM_POLICY_H

#include <linux/types.h>
#include <linux/ioctl.h>

#define HCN_PCM_GAIN_ONE 65536u
#define HCN_PCM_STREAMS 6
#define HCN_PCM_EVENT_START 1u
#define HCN_PCM_EVENT_STOP 2u
#define HCN_PCM_POLICY_TIMEOUT_MS 250u

struct hcn_pcm_event {
    __u32 stream_id;
    __u32 generation;
    __u32 type;
    __u32 tgid;
    __u32 card;
    __u32 device;
    __u32 subdevice;
    __u32 rate;
    __u32 channels;
    __u32 speech;
    char comm[16];
};

struct hcn_pcm_reply {
    __u32 stream_id;
    __u32 generation;
    __u32 gain_q16;
};

#define HCN_PCM_POLICY_REPLY _IOW('H', 0x70, struct hcn_pcm_reply)
#define HCN_PCM_POLICY_UPDATE _IOW('H', 0x71, struct hcn_pcm_reply)

#ifndef __KERNEL__
#ifdef __cplusplus
extern "C" {
#endif
int hal_audio_pcm_policy_open(void);
int hal_audio_pcm_policy_read_event(int descriptor, struct hcn_pcm_event *event,
                                   int timeout_ms);
int hal_audio_pcm_policy_reply(int descriptor, const struct hcn_pcm_reply *reply);
int hal_audio_pcm_policy_update(int descriptor, const struct hcn_pcm_reply *reply);
int hal_audio_pcm_policy_close(int descriptor);
#ifdef __cplusplus
}
#endif
#endif

#endif
