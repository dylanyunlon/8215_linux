/**
 * @file pcm_policy_test.c
 * @brief 使用 HAL 测试替身验证 PCM 分类、增益、过期事件和生命周期。
 */

#include <assert.h>
#include <time.h>

#ifdef _WIN32
#include <sys/types.h>
static ssize_t test_readlink(const char *path, char *buffer, size_t size)
{
    (void)path;
    (void)buffer;
    (void)size;
    return -1;
}
#define readlink test_readlink
#endif

#include "../audio/pcm_policy.c"

static int test_open_result = 7;
static int test_reply_result;
static int test_update_result;
static int test_replies;
static int test_updates;
static int test_closed;
static struct hcn_pcm_reply test_last_reply;

int hal_audio_pcm_policy_open(void)
{
    return test_open_result;
}

int hal_audio_pcm_policy_read_event(int descriptor, struct hcn_pcm_event *event, int timeout_ms)
{
    struct timespec delay = {0, timeout_ms * 1000000L};
    (void)descriptor;
    (void)event;
    nanosleep(&delay, NULL);
    return -EAGAIN;
}

int hal_audio_pcm_policy_reply(int descriptor, const struct hcn_pcm_reply *reply)
{
    (void)descriptor;
    test_replies++;
    test_last_reply = *reply;
    return test_reply_result;
}

int hal_audio_pcm_policy_update(int descriptor, const struct hcn_pcm_reply *reply)
{
    (void)descriptor;
    test_updates++;
    test_last_reply = *reply;
    return test_update_result;
}

int hal_audio_pcm_policy_close(int descriptor)
{
    assert(descriptor == 7);
    test_closed++;
    return 0;
}

static void test_reset(void)
{
    memset(pcm_active, 0, sizeof(pcm_active));
    memset(pcm_producer, 0, sizeof(pcm_producer));
    memset(pcm_bound, 0, sizeof(pcm_bound));
    memset(pcm_slots, 0, sizeof(pcm_slots));
    memset(pcm_gain_set, 0, sizeof(pcm_gain_set));
    for (int role = 0; role < VS_AUDIO_PCM_UNKNOWN; role++)
        pcm_gain[role] = HCN_PCM_GAIN_ONE;
    test_reply_result = 0;
    test_update_result = 0;
    test_replies = 0;
    test_updates = 0;
}

static struct hcn_pcm_event test_start(unsigned int stream, unsigned int generation,
                                       unsigned int tgid, unsigned int speech)
{
    struct hcn_pcm_event event = {.stream_id = stream,
                                  .generation = generation,
                                  .type = HCN_PCM_EVENT_START,
                                  .tgid = tgid,
                                  .speech = speech};
    return event;
}

/* 覆盖唯一归类、生产进程隔离与未知流原幅放行。 */
static void test_classification(void)
{
    struct hcn_pcm_event local = test_start(0, 1, (unsigned int)getpid(), 0);
    struct hcn_pcm_event bluetooth = test_start(5, 2, 363, 0);
    struct hcn_pcm_event speech = test_start(4, 3, 181, 1);

    test_reset();
    assert(pcm_classify(&local) == VS_AUDIO_PCM_UNKNOWN);
    assert(vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_MUSIC, true) == 0);
    assert(pcm_classify(&local) == VS_AUDIO_PCM_LOCAL_MUSIC);
    assert(pcm_classify(&bluetooth) == VS_AUDIO_PCM_UNKNOWN);
    assert(vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_RING, true) == 0);
    assert(pcm_classify(&local) == VS_AUDIO_PCM_LOCAL_MUSIC);
    assert(vs_audio_pcm_bind_process(VS_AUDIO_PCM_LOCAL_RING, 363) == 0);
    assert(pcm_classify(&bluetooth) == VS_AUDIO_PCM_LOCAL_RING);
    assert(vs_audio_pcm_bind_process(VS_AUDIO_PCM_LOCAL_RING, getpid()) == 0);
    assert(pcm_classify(&local) == VS_AUDIO_PCM_UNKNOWN);
    assert(vs_audio_pcm_set_usage(VS_AUDIO_PCM_BT_CALL, true) == 0);
    assert(pcm_classify(&speech) == VS_AUDIO_PCM_UNKNOWN);
    assert(vs_audio_pcm_bind_process(VS_AUDIO_PCM_BT_CALL, 181) == 0);
    assert(pcm_classify(&speech) == VS_AUDIO_PCM_BT_CALL);
    speech.speech = 0;
    assert(pcm_classify(&speech) == VS_AUDIO_PCM_UNKNOWN);
    assert(vs_audio_pcm_set_usage(VS_AUDIO_PCM_UNKNOWN, true) == -EINVAL);
    assert(vs_audio_pcm_set_usage((vs_audio_pcm_usage_t)-1, true) == -EINVAL);
    assert(vs_audio_pcm_bind_process(VS_AUDIO_PCM_LOCAL_RING, -1) == -EINVAL);
    assert(vs_audio_pcm_bind_process(VS_AUDIO_PCM_LOCAL_MUSIC, getpid() + 1) == -EINVAL);
}

/* 覆盖 START/STOP、待决流以及用途增益的动态更新。 */
static void test_events_and_gains(void)
{
    struct hcn_pcm_event event = test_start(5, 10, (unsigned int)getpid(), 0);
    struct hcn_pcm_event old;

    test_reset();
    pcm_event(&event);
    assert(pcm_slots[5].usage == VS_AUDIO_PCM_UNKNOWN);
    assert(test_replies == 0 && pcm_slots[5].pending);
    assert(vs_audio_pcm_set_gain(VS_AUDIO_PCM_LOCAL_MUSIC, 12345) == 0);
    assert(vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_MUSIC, true) == 0);
    pcm_updates();
    assert(pcm_slots[5].usage == VS_AUDIO_PCM_LOCAL_MUSIC);
    assert(test_replies == 1 && test_updates == 0 && test_last_reply.gain_q16 == 12345);
    assert(vs_audio_pcm_set_gain(VS_AUDIO_PCM_LOCAL_MUSIC, 0) == 0);
    pcm_updates();
    assert(test_last_reply.gain_q16 == 0);
    assert(vs_audio_pcm_set_gain(VS_AUDIO_PCM_LOCAL_MUSIC, 65537) == -EINVAL);
    assert(vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_MUSIC, false) == 0);
    assert(vs_audio_pcm_set_usage(VS_AUDIO_PCM_LOCAL_RING, true) == 0);
    pcm_updates();
    assert(pcm_slots[5].usage == VS_AUDIO_PCM_LOCAL_MUSIC);
    pcm_event(&event);
    assert(pcm_slots[5].usage == VS_AUDIO_PCM_LOCAL_MUSIC);
    assert(test_last_reply.gain_q16 == 0);
    old = event;
    event.generation = 11;
    event.tgid = 777;
    pcm_event(&event);
    assert(pcm_slots[5].event.generation == 11);
    assert(pcm_slots[5].usage == VS_AUDIO_PCM_UNKNOWN);
    assert(pcm_slots[5].pending);
    pcm_slots[5].deadline = 0;
    pcm_updates();
    assert(test_last_reply.gain_q16 == HCN_PCM_GAIN_ONE);
    test_reply_result = -ESTALE;
    pcm_event(&old);
    assert(pcm_slots[5].event.generation == 11);
    old.type = HCN_PCM_EVENT_STOP;
    pcm_event(&old);
    assert(pcm_slots[5].present);
    event.type = HCN_PCM_EVENT_STOP;
    pcm_event(&event);
    assert(!pcm_slots[5].present);
    event.type = HCN_PCM_EVENT_START;
    event.generation++;
    test_reply_result = 0;
    pcm_event(&event);
    assert(pcm_slots[5].pending);
    event.type = HCN_PCM_EVENT_STOP;
    pcm_event(&event);
    int before_stop = test_replies;
    pcm_updates();
    assert(test_replies == before_stop);
    event.stream_id = HCN_PCM_STREAMS;
    event.type = HCN_PCM_EVENT_START;
    int replies = test_replies;
    pcm_event(&event);
    assert(test_replies == replies);
}

/* 覆盖语音用途转换与槽位复用后的过期更新，防止影响新流。 */
static void test_sco_and_stale_update(void)
{
    struct hcn_pcm_event event = test_start(2, 20, 0, 1);

    test_reset();
    vs_audio_pcm_bind_process(VS_AUDIO_PCM_INBAND_RING, 181);
    vs_audio_pcm_bind_process(VS_AUDIO_PCM_BT_CALL, 181);
    vs_audio_pcm_set_usage(VS_AUDIO_PCM_INBAND_RING, true);
    vs_audio_pcm_set_gain(VS_AUDIO_PCM_INBAND_RING, 20000);
    vs_audio_pcm_set_gain(VS_AUDIO_PCM_BT_CALL, 40000);
    pcm_event(&event);
    assert(pcm_slots[2].usage == VS_AUDIO_PCM_INBAND_RING);
    vs_audio_pcm_set_usage(VS_AUDIO_PCM_BT_CALL, true);
    pcm_updates();
    assert(pcm_slots[2].usage == VS_AUDIO_PCM_INBAND_RING);
    vs_audio_pcm_set_usage(VS_AUDIO_PCM_INBAND_RING, false);
    test_update_result = -EAGAIN;
    pcm_updates();
    assert(pcm_slots[2].usage == VS_AUDIO_PCM_INBAND_RING);
    test_update_result = 0;
    pcm_updates();
    assert(pcm_slots[2].usage == VS_AUDIO_PCM_BT_CALL);
    assert(test_last_reply.generation == 20 && test_last_reply.gain_q16 == 40000);
    vs_audio_pcm_set_gain(VS_AUDIO_PCM_BT_CALL, HCN_PCM_GAIN_ONE);
    test_update_result = -ESTALE;
    pcm_updates();
    assert(!pcm_slots[2].present);
}

/* 覆盖环境增益与显式配置的优先关系。 */
static void test_environment(void)
{
    const char *invalid[] = {
        "", "-1", "65537", "1x", " 12", "+12", "999999999999999999999999999999999999"};
    test_reset();
    unsetenv("HCN_PCM_LOCAL_GAIN_Q16");
    pcm_environment();
    assert(pcm_gain[VS_AUDIO_PCM_LOCAL_MUSIC] == HCN_PCM_GAIN_ONE);
    for (unsigned int index = 0; index < sizeof(invalid) / sizeof(invalid[0]); index++) {
        setenv("HCN_PCM_LOCAL_GAIN_Q16", invalid[index], 1);
        pcm_environment();
        assert(pcm_gain[VS_AUDIO_PCM_LOCAL_MUSIC] == HCN_PCM_GAIN_ONE);
    }
    setenv("HCN_PCM_LOCAL_GAIN_Q16", "0", 1);
    pcm_environment();
    assert(pcm_gain[VS_AUDIO_PCM_LOCAL_MUSIC] == 0);
    setenv("HCN_PCM_LOCAL_GAIN_Q16", "32768", 1);
    pcm_environment();
    assert(pcm_gain[VS_AUDIO_PCM_LOCAL_MUSIC] == 32768);
    vs_audio_pcm_set_gain(VS_AUDIO_PCM_LOCAL_MUSIC, 456);
    pcm_environment();
    assert(pcm_gain[VS_AUDIO_PCM_LOCAL_MUSIC] == 456);
    assert(pcm_find_process(NULL) == 0);
    assert(pcm_find_process("/usr/bin/bluetoothservice") == 0);
    assert(pcm_find_process("hcn_nonexistent_process_12345") == 0);
    unsetenv("HCN_PCM_LOCAL_GAIN_Q16");
}

/* 覆盖重复初始化、关闭和设备打开失败的清理路径。 */
static void test_lifecycle(void)
{
    struct timespec before;
    struct timespec after;
    double elapsed;

    test_reset();
    test_open_result = -ENOENT;
    assert(vs_audio_pcm_policy_init() == 0);
    assert(!pcm_running && pcm_fd == -1);
    vs_audio_pcm_policy_deinit();
    test_open_result = -EACCES;
    assert(vs_audio_pcm_policy_init() == -EACCES);
    test_open_result = 7;
    assert(vs_audio_pcm_policy_init() == 0);
    assert(vs_audio_pcm_policy_init() == 0);
    clock_gettime(CLOCK_MONOTONIC, &before);
    vs_audio_pcm_policy_deinit();
    clock_gettime(CLOCK_MONOTONIC, &after);
    elapsed = (double)(after.tv_sec - before.tv_sec) +
              (double)(after.tv_nsec - before.tv_nsec) / 1000000000.0;
    assert(elapsed < 1.0);
    vs_audio_pcm_policy_deinit();
    assert(test_closed == 1);
    assert(vs_audio_pcm_policy_init() == 0);
    vs_audio_pcm_policy_deinit();
    assert(test_closed == 2);
}

int main(void)
{
    _Static_assert(sizeof(struct hcn_pcm_event) == 56, "event ABI");
    _Static_assert(sizeof(struct hcn_pcm_reply) == 12, "reply ABI");
    _Static_assert(HCN_PCM_STREAMS == 6, "ASRC slots");
    test_classification();
    test_events_and_gains();
    test_sco_and_stale_update();
    test_environment();
    test_lifecycle();
    puts("PCM_POLICY_TEST_PASS");
    return 0;
}
