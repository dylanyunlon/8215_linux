/**
 * @file pcm_policy.c
 * @brief PCM 流用途识别与 Q16 衰减策略，通过内核事件在流播放前下发增益。
 *
 * 未知或冲突用途按原幅放行；铃声/通话按 adapter 状态与生产进程联合识别。
 * 收音与蓝牙音乐走 ADEC，不纳入此 PCM 衰减分类。
 */

#include "vs_audio.h"
#include <mw/hal_audio_pcm_policy.h>

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

/* 本地音乐 PCM 默认原幅，与收音/蓝牙的 ADEC 策略增益分属不同通路。 */
#define PCM_LOCAL_MUSIC_DEFAULT_GAIN_Q16 65536u

/* stream_id 可被复用，generation 拒绝旧事件；pending 等待 adapter 状态，
 * deadline 到期后未知用途按原幅放行。 */
struct pcm_slot {
    bool present;
    bool pending;
    uint64_t deadline;
    struct hcn_pcm_event event;
    vs_audio_pcm_usage_t usage;
    unsigned int gain;
};

/* lifecycle 保护初始化/销毁，lock 保护流槽、用途、增益与生产者绑定。
 * 同时持锁时先 lifecycle 后 lock；工作线程从不获取 lifecycle。 */
static pthread_mutex_t pcm_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t pcm_lifecycle = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool pcm_stop = ATOMIC_VAR_INIT(false);
static pthread_t pcm_thread;
static bool pcm_running;
static int pcm_fd = -1;
static bool pcm_active[VS_AUDIO_PCM_UNKNOWN];
static int pcm_producer[VS_AUDIO_PCM_UNKNOWN];
static bool pcm_bound[VS_AUDIO_PCM_UNKNOWN];
static unsigned int pcm_gain[VS_AUDIO_PCM_UNKNOWN] = {
    PCM_LOCAL_MUSIC_DEFAULT_GAIN_Q16, HCN_PCM_GAIN_ONE, HCN_PCM_GAIN_ONE, HCN_PCM_GAIN_ONE};
static bool pcm_gain_set[VS_AUDIO_PCM_UNKNOWN];
static struct pcm_slot pcm_slots[HCN_PCM_STREAMS];
static unsigned int pcm_candidates;
static bool pcm_error_reported;

static bool pcm_valid_usage(vs_audio_pcm_usage_t usage)
{
    return usage >= VS_AUDIO_PCM_LOCAL_MUSIC && usage < VS_AUDIO_PCM_UNKNOWN;
}

/* 只记录首个实际故障；过期流与可重试错误不刷屏。 */
static void pcm_error(const char *operation, int result)
{
    if (!pcm_error_reported && result != -ESTALE && result != -EAGAIN && result != -EINTR) {
        fprintf(stderr, "pcm-policy: %s failed: %d\n", operation, result);
        pcm_error_reported = true;
    }
}

/* 按 /proc/<tgid>/exe 的文件名精确匹配；同名进程不唯一时不绑定，防止误衰减。 */
static int pcm_find_process(const char *name)
{
    struct dirent *entry;
    DIR *directory;
    int found = 0;

    if (name == NULL || *name == '\0' || strchr(name, '/') != NULL)
        return 0;
    directory = opendir("/proc");
    if (directory == NULL)
        return 0;
    while ((entry = readdir(directory)) != NULL) {
        char path[64];
        char executable[4096];
        char *end;
        char *basename;
        long tgid;
        ssize_t length;

        if (entry->d_name[0] < '0' || entry->d_name[0] > '9')
            continue;
        errno = 0;
        tgid = strtol(entry->d_name, &end, 10);
        if (errno || *end != '\0' || tgid <= 0 || tgid > INT_MAX)
            continue;
        snprintf(path, sizeof(path), "/proc/%ld/exe", tgid);
        length = readlink(path, executable, sizeof(executable) - 1);
        if (length <= 0 || length == (ssize_t)sizeof(executable) - 1)
            continue;
        executable[length] = '\0';
        basename = strrchr(executable, '/');
        if (basename == NULL || strcmp(basename + 1, name) != 0)
            continue;
        if (found != 0) {
            found = 0;
            break;
        }
        found = (int)tgid;
    }
    closedir(directory);
    return found;
}

/* 同时校验用途活动状态、生产进程与 speech 标记；本地音乐只认当前应用进程。 */
static bool pcm_matches(vs_audio_pcm_usage_t usage, const struct hcn_pcm_event *event)
{
    int producer = pcm_producer[usage];

    if (!pcm_active[usage])
        return false;
    if (event->speech && event->tgid == 0)
        return usage == VS_AUDIO_PCM_BT_CALL || usage == VS_AUDIO_PCM_INBAND_RING;
    if (event->tgid == 0)
        return false;
    if (usage == VS_AUDIO_PCM_LOCAL_MUSIC)
        return !event->speech && event->tgid == (__u32)getpid();
    if (producer <= 0 || event->tgid != (__u32)producer)
        return false;
    if (usage == VS_AUDIO_PCM_BT_CALL || usage == VS_AUDIO_PCM_INBAND_RING)
        return event->speech != 0;
    return event->speech == 0;
}

/* 只有唯一匹配才赋予用途；冲突或未知流保持原幅，避免误伤其它声音。 */
static vs_audio_pcm_usage_t pcm_classify(const struct hcn_pcm_event *event)
{
    vs_audio_pcm_usage_t selected = VS_AUDIO_PCM_UNKNOWN;
    int matches = 0;

    for (int role = VS_AUDIO_PCM_LOCAL_MUSIC; role < VS_AUDIO_PCM_UNKNOWN; role++) {
        if (pcm_matches((vs_audio_pcm_usage_t)role, event)) {
            selected = (vs_audio_pcm_usage_t)role;
            matches++;
        }
    }
    return matches == 1 ? selected : VS_AUDIO_PCM_UNKNOWN;
}

static unsigned int pcm_role_gain(vs_audio_pcm_usage_t usage)
{
    return pcm_valid_usage(usage) ? pcm_gain[usage] : HCN_PCM_GAIN_ONE;
}

/* 普通流一旦归类就保留用途；同一语音流允许在带内铃声和通话间转换。 */
static vs_audio_pcm_usage_t pcm_refresh_role(const struct pcm_slot *slot)
{
    vs_audio_pcm_usage_t selected = pcm_classify(&slot->event);

    if (slot->usage == VS_AUDIO_PCM_UNKNOWN)
        return selected;
    if ((slot->usage == VS_AUDIO_PCM_INBAND_RING || slot->usage == VS_AUDIO_PCM_BT_CALL) &&
        (selected == VS_AUDIO_PCM_INBAND_RING || selected == VS_AUDIO_PCM_BT_CALL))
        return selected;
    return slot->usage;
}

/* 等待期限使用单调时钟，避免系统校时改变新流等待时长。 */
static uint64_t pcm_now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

/* 仅处理有效流 ID；generation 区分复用槽位，旧 STOP/START 不能覆盖新流。 */
static void pcm_event(const struct hcn_pcm_event *event)
{
    struct pcm_slot *slot;
    struct hcn_pcm_reply reply;
    vs_audio_pcm_usage_t usage;
    int result;

    if (event->stream_id >= HCN_PCM_STREAMS)
        return;
    slot = &pcm_slots[event->stream_id];
    if (event->type == HCN_PCM_EVENT_STOP) {
        if (slot->present && slot->event.generation == event->generation)
            slot->present = false;
        return;
    }
    if (event->type != HCN_PCM_EVENT_START)
        return;
    if (slot->present && (int32_t)(event->generation - slot->event.generation) < 0)
        return;
    if (slot->present && slot->event.generation == event->generation)
        usage = pcm_refresh_role(slot);
    else
        usage = pcm_classify(event);
    if (usage == VS_AUDIO_PCM_UNKNOWN) {
        if (!slot->present || slot->event.generation != event->generation) {
            slot->deadline = pcm_now_ms() + 60;
            slot->pending = true;
        }
        slot->present = true;
        slot->event = *event;
        slot->usage = usage;
        return;
    }
    reply = (struct hcn_pcm_reply){event->stream_id, event->generation, pcm_role_gain(usage)};
    result = hal_audio_pcm_policy_reply(pcm_fd, &reply);
    if (result != 0) {
        pcm_error("reply", result);
        return;
    }
    slot->present = true;
    slot->pending = false;
    slot->event = *event;
    slot->usage = usage;
    slot->gain = reply.gain_q16;
    fprintf(stderr, "pcm-policy: start id=%u generation=%u tgid=%u speech=%u usage=%d gain=%u\n",
            event->stream_id, event->generation, event->tgid, event->speech, (int)usage,
            reply.gain_q16);
}

/* 在 pcm_lock 下刷新待决流和增益；同槽位只更新当前 generation，ESTALE 后丢弃。 */
static void pcm_updates(void)
{
    for (unsigned int index = 0; index < HCN_PCM_STREAMS; index++) {
        struct pcm_slot *slot = &pcm_slots[index];
        struct hcn_pcm_reply reply;
        vs_audio_pcm_usage_t usage;
        int result;

        if (!slot->present)
            continue;
        usage = pcm_refresh_role(slot);
        reply = (struct hcn_pcm_reply){index, slot->event.generation, pcm_role_gain(usage)};
        if (slot->pending) {
            if (usage == VS_AUDIO_PCM_UNKNOWN && pcm_now_ms() < slot->deadline)
                continue;
            result = hal_audio_pcm_policy_reply(pcm_fd, &reply);
            if (result == 0) {
                slot->pending = false;
                slot->usage = usage;
                slot->gain = reply.gain_q16;
                fprintf(
                    stderr,
                    "pcm-policy: start id=%u generation=%u tgid=%u speech=%u usage=%d gain=%u\n",
                    index, slot->event.generation, slot->event.tgid, slot->event.speech, (int)usage,
                    reply.gain_q16);
                if (usage == VS_AUDIO_PCM_UNKNOWN && pcm_candidates < 16) {
                    fprintf(
                        stderr,
                        "pcm-policy: unknown id=%u generation=%u tgid=%u comm=%.16s speech=%u\n",
                        index, slot->event.generation, slot->event.tgid, slot->event.comm,
                        slot->event.speech);
                    pcm_candidates++;
                }
            } else if (result == -ESTALE) {
                slot->present = false;
            } else {
                pcm_error("reply", result);
            }
            continue;
        }
        if (reply.gain_q16 == slot->gain) {
            if (slot->usage != usage)
                fprintf(stderr, "pcm-policy: usage id=%u generation=%u usage=%d gain=%u\n", index,
                        slot->event.generation, (int)usage, slot->gain);
            slot->usage = usage;
            continue;
        }
        result = hal_audio_pcm_policy_update(pcm_fd, &reply);
        if (result == 0) {
            slot->usage = usage;
            slot->gain = reply.gain_q16;
            fprintf(stderr, "pcm-policy: gain id=%u generation=%u usage=%d gain=%u\n", index,
                    slot->event.generation, (int)usage, slot->gain);
        } else if (result == -ESTALE) {
            slot->present = false;
        } else {
            pcm_error("update", result);
        }
    }
}

/* 设备读取在状态锁外进行；事件归类和增益更新在锁内串行完成。 */
static void *pcm_worker(void *unused)
{
    (void)unused;
    while (!atomic_load(&pcm_stop)) {
        struct hcn_pcm_event event;
        int result = hal_audio_pcm_policy_read_event(pcm_fd, &event, 20);

        pthread_mutex_lock(&pcm_lock);
        if (result == 0)
            pcm_event(&event);
        pcm_updates();
        if (result != 0 && result != -EAGAIN && result != -EINTR) {
            pcm_error("read", result);
            pthread_mutex_unlock(&pcm_lock);
            break;
        }
        pthread_mutex_unlock(&pcm_lock);
    }
    return NULL;
}

/* 显式 API 配置优先于环境；未绑定的生产进程在初始化时进行唯一匹配。 */
static void pcm_environment(void)
{
    static const struct {
        vs_audio_pcm_usage_t usage;
        const char *name;
    } bindings[] = {{VS_AUDIO_PCM_LOCAL_RING, "HCN_PCM_BT_LOCAL_RING_PROCESS"},
                    {VS_AUDIO_PCM_INBAND_RING, "HCN_PCM_BT_RING_PROCESS"},
                    {VS_AUDIO_PCM_BT_CALL, "HCN_PCM_BT_CALL_PROCESS"}};
    const char *value = getenv("HCN_PCM_LOCAL_GAIN_Q16");

    if (!pcm_gain_set[VS_AUDIO_PCM_LOCAL_MUSIC]) {
        char *end;
        unsigned long gain;

        pcm_gain[VS_AUDIO_PCM_LOCAL_MUSIC] = PCM_LOCAL_MUSIC_DEFAULT_GAIN_Q16;
        if (value != NULL && *value >= '0' && *value <= '9') {
            errno = 0;
            gain = strtoul(value, &end, 10);
            if (!errno && *end == '\0' && gain <= HCN_PCM_GAIN_ONE)
                pcm_gain[VS_AUDIO_PCM_LOCAL_MUSIC] = (unsigned int)gain;
        }
    }
    for (unsigned int index = 0; index < sizeof(bindings) / sizeof(bindings[0]); index++) {
        vs_audio_pcm_usage_t usage = bindings[index].usage;
        if (!pcm_bound[usage])
            pcm_producer[usage] = pcm_find_process(getenv(bindings[index].name));
    }
}

/* 生命周期锁串行化 init/deinit；状态锁保护工作线程共享数据，线程创建失败关闭设备。 */
int vs_audio_pcm_policy_init(void)
{
    int result = 0;

    pthread_mutex_lock(&pcm_lifecycle);
    if (pcm_running)
        goto done;
    pthread_mutex_lock(&pcm_lock);
    pcm_environment();
    memset(pcm_slots, 0, sizeof(pcm_slots));
    pcm_candidates = 0;
    pcm_error_reported = false;
    pcm_fd = hal_audio_pcm_policy_open();
    if (pcm_fd < 0) {
        if (pcm_fd != -ENOENT) {
            result = pcm_fd;
            pcm_error("open", result);
        }
        pcm_fd = -1;
        pthread_mutex_unlock(&pcm_lock);
        goto done;
    }
    atomic_store(&pcm_stop, false);
    result = pthread_create(&pcm_thread, NULL, pcm_worker, NULL);
    if (result != 0) {
        result = -result;
        hal_audio_pcm_policy_close(pcm_fd);
        pcm_fd = -1;
    } else {
        pcm_running = true;
    }
    pthread_mutex_unlock(&pcm_lock);
done:
    pthread_mutex_unlock(&pcm_lifecycle);
    return result;
}

/* 持生命周期锁等待线程退出，但 join 时不持 pcm_lock，避免退出死锁。 */
void vs_audio_pcm_policy_deinit(void)
{
    pthread_mutex_lock(&pcm_lifecycle);
    if (pcm_running) {
        atomic_store(&pcm_stop, true);
        pthread_join(pcm_thread, NULL);
        pthread_mutex_lock(&pcm_lock);
        hal_audio_pcm_policy_close(pcm_fd);
        pcm_fd = -1;
        pcm_running = false;
        memset(pcm_slots, 0, sizeof(pcm_slots));
        pthread_mutex_unlock(&pcm_lock);
    }
    pthread_mutex_lock(&pcm_lock);
    memset(pcm_active, 0, sizeof(pcm_active));
    pthread_mutex_unlock(&pcm_lock);
    pthread_mutex_unlock(&pcm_lifecycle);
}

/* 这里只保存活动标志，工作线程按事件关联用途；不会直接静音现有流。 */
int vs_audio_pcm_set_usage(vs_audio_pcm_usage_t usage, bool active)
{
    if (!pcm_valid_usage(usage))
        return -EINVAL;
    pthread_mutex_lock(&pcm_lock);
    pcm_active[usage] = active;
    pthread_mutex_unlock(&pcm_lock);
    return 0;
}

/* Q16 增益限制在 0..原幅；显式设置标志保证下次初始化不被环境覆盖。 */
int vs_audio_pcm_set_gain(vs_audio_pcm_usage_t usage, unsigned int gain_q16)
{
    if (!pcm_valid_usage(usage) || gain_q16 > HCN_PCM_GAIN_ONE)
        return -EINVAL;
    pthread_mutex_lock(&pcm_lock);
    pcm_gain[usage] = gain_q16;
    pcm_gain_set[usage] = true;
    pthread_mutex_unlock(&pcm_lock);
    return 0;
}

/* 显式绑定优先于环境发现；TGID=0 表示明确禁用该用途的进程绑定。 */
int vs_audio_pcm_bind_process(vs_audio_pcm_usage_t usage, int tgid)
{
    if (!pcm_valid_usage(usage) || tgid < 0 ||
        (usage == VS_AUDIO_PCM_LOCAL_MUSIC && tgid != 0 && tgid != (int)getpid()))
        return -EINVAL;
    pthread_mutex_lock(&pcm_lock);
    pcm_producer[usage] = tgid;
    pcm_bound[usage] = true;
    pthread_mutex_unlock(&pcm_lock);
    return 0;
}
