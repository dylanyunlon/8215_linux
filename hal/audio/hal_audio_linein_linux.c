#include "hal_audio.h"
#include "hal_audio_volume_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <pthread.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define AUDIO_LINEIN_CLI          0x0022205cUL
#define AUDIO_LINEIN_FRONT_MEDIA  0x00222078UL
#define AUDIO_LINEIN_INPUT        0x00224020UL
#define AUDIO_LINEIN_ADC          0x00224040UL
#define AUDIO_LINEIN_MUTE         0x002220a0UL
#define AUDIO_AMP_COMMAND "/sys/bus/i2c/devices/1-0034/command"
#define AUDIO_AMP_VOLUME "/sys/bus/i2c/devices/1-0034/volume"
#define AUDIO_VOLUME_MIN 0
#define AUDIO_VOLUME_MAX 100
#define AUDIO_VOLUME_REGISTER_MAX 1023

struct audio_linein_ioctl {
    void *input;
    int input_size;
    void *output;
    int output_size;
    uint32_t *returned;
};

struct audio_linein_cli {
    uint32_t type, argument1, argument2, argument3, argument4;
    void **parameters;
};

struct audio_linein_adc {
    uint32_t mode, control, group;
};

#if defined(__arm__)
_Static_assert(sizeof(struct audio_linein_ioctl) == 20, "adec ioctl ABI");
_Static_assert(sizeof(struct audio_linein_cli) == 24, "adec CLI ABI");
_Static_assert(sizeof(struct audio_linein_adc) == 12, "adec ADC ABI");
#endif

static pthread_mutex_t audio_lock = PTHREAD_MUTEX_INITIALIZER;
static hal_audio_volume_changed_cb_t volume_callback;
static void *volume_context;

void hal_audio_set_volume_changed_callback(hal_audio_volume_changed_cb_t callback, void *context)
{
    pthread_mutex_lock(&audio_lock);
    volume_callback = callback;
    volume_context = context;
    pthread_mutex_unlock(&audio_lock);
}

static int audio_fd = -1;
static int media_selected;
static int adc_started;
static int amp_touched;

static int audio_linein_call(unsigned long command, void *input, int size)
{
    uint32_t returned = 0;
    struct audio_linein_ioctl request = { input, size, NULL, 0, &returned };

    if (ioctl(audio_fd, command, &request) < 0)
        return -errno;
    return 0;
}

static int audio_amp_write(const char *path, const char *command)
{
    int descriptor;
    int result = 0;
    size_t length = strlen(command);
    ssize_t written;

    descriptor = open(path, O_WRONLY | O_CLOEXEC);
    if (descriptor < 0)
        return -errno;
    do {
        written = write(descriptor, command, length);
    } while (written < 0 && errno == EINTR);
    if (written < 0)
        result = -errno;
    else if ((size_t)written != length)
        result = -EIO;
    if (close(descriptor) < 0 && result == 0)
        result = -errno;
    return result;
}

static int audio_amp_command(const char *command)
{
    return audio_amp_write(AUDIO_AMP_COMMAND, command);
}

static int audio_decoder_gain(unsigned int policy, unsigned int gain)
{
    uint32_t payload[5] = { policy, 0, gain, 0, 0 };
    uint32_t returned = 0;
    struct audio_linein_ioctl request = { payload, sizeof(payload), NULL, 0, &returned };
    int result = 0;
    pthread_mutex_lock(&audio_lock);
    int descriptor = open("/dev/adec", O_RDWR);
    if (descriptor < 0) {
        result = -errno;
    } else {
        if (ioctl(descriptor, 0x00222200UL, &request) < 0) result = -errno;
        close(descriptor);
    }
    pthread_mutex_unlock(&audio_lock);
    return result;
}

int hal_audio_set_decoder_gain(unsigned int gain)
{
    if (gain > 0x20000u) return -EINVAL;
    return audio_decoder_gain(1, gain);
}

int hal_audio_reset_decoder_gain(void)
{
    return audio_decoder_gain(2, 0);
}

int hal_audio_output_start(void)
{
    int result;
    pthread_mutex_lock(&audio_lock);
    result = audio_amp_command("start\n");
    pthread_mutex_unlock(&audio_lock);
    return result;
}

int hal_audio_output_stop(void)
{
    int result;
    pthread_mutex_lock(&audio_lock);
    result = audio_amp_command("stop\n");
    pthread_mutex_unlock(&audio_lock);
    return result;
}

static unsigned int audio_min_attenuation = 128;
static unsigned int audio_max_attenuation = 512;
static const unsigned int audio_curve[] = {
    1000, 880, 760, 650, 550, 450, 360, 270, 180, 90, 0
};

static int audio_volume_attenuation(int volume)
{
    /* 零音量独立使用最大衰减，避免与第一级共用寄存器值而读回为 1。 */
    if (volume == 0)
        return AUDIO_VOLUME_REGISTER_MAX;
    unsigned int position = (volume - 1) * 10;
    unsigned int segment = position / 99;
    unsigned int fraction = position % 99;
    unsigned int weight;

    if (segment == 10)
        return audio_min_attenuation;
    weight = (audio_curve[segment] * (99 - fraction) +
              audio_curve[segment + 1] * fraction + 49) / 99;
    return audio_min_attenuation +
        ((audio_max_attenuation - audio_min_attenuation) * weight + 500) / 1000;
}

int hal_audio_set_attenuation_range(unsigned int minimum, unsigned int maximum)
{
    if (maximum > AUDIO_VOLUME_REGISTER_MAX || minimum >= maximum ||
        maximum - minimum < 99)
        return -EINVAL;
    pthread_mutex_lock(&audio_lock);
    audio_min_attenuation = minimum;
    audio_max_attenuation = maximum;
    pthread_mutex_unlock(&audio_lock);
    return 0;
}

int hal_audio_set_volume(int volume)
{
    char buffer[32];
    int attenuation;
    int result;

    if (volume < AUDIO_VOLUME_MIN || volume > AUDIO_VOLUME_MAX)
        return -EINVAL;
    pthread_mutex_lock(&audio_lock);
    attenuation = audio_volume_attenuation(volume);
    snprintf(buffer, sizeof(buffer), "%d %d\n", attenuation, attenuation);
    result = audio_amp_write(AUDIO_AMP_VOLUME, buffer);
    if (result == 0 && volume_callback != NULL) {
        volume_callback(volume_context);
    }
    pthread_mutex_unlock(&audio_lock);
    return result;
}

int hal_audio_get_volume(int *volume)
{
    char buffer[64];
    char extra;
    unsigned int left;
    unsigned int right;
    ssize_t length;
    int descriptor;
    int result = 0;
    int value = 0;

    if (volume == NULL)
        return -EINVAL;
    pthread_mutex_lock(&audio_lock);
    descriptor = open(AUDIO_AMP_VOLUME, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        result = -errno;
        goto done;
    }
    do {
        length = read(descriptor, buffer, sizeof(buffer) - 1);
    } while (length < 0 && errno == EINTR);
    if (length < 0)
        result = -errno;
    else if (length == 0 || length == (ssize_t)sizeof(buffer) - 1)
        result = -EIO;
    if (close(descriptor) < 0 && result == 0)
        result = -errno;
    if (result != 0)
        goto done;
    buffer[length] = '\0';
    if (sscanf(buffer, "%u %u %c", &left, &right, &extra) != 2 ||
        left > AUDIO_VOLUME_REGISTER_MAX || right > AUDIO_VOLUME_REGISTER_MAX) {
        result = -EIO;
        goto done;
    }
    if (left != right) {
        result = -ERANGE;
        goto done;
    }
    value = 0;
    for (int candidate = 1; candidate <= AUDIO_VOLUME_MAX; candidate++) {
        int previous_delta = (int)left - audio_volume_attenuation(value);
        int candidate_delta = (int)left - audio_volume_attenuation(candidate);
        if (previous_delta < 0) previous_delta = -previous_delta;
        if (candidate_delta < 0) candidate_delta = -candidate_delta;
        if (candidate_delta < previous_delta)
            value = candidate;
    }
    *volume = value;
done:
    pthread_mutex_unlock(&audio_lock);
    return result;
}

static int audio_linein_stop_locked(void)
{
    struct audio_linein_adc control = { 0, 1, 1 };
    uint32_t media = 0;
    int result = 0;
    int status;

    if (audio_fd < 0)
        return 0;
    if (amp_touched) {
        status = audio_amp_command("stop\n");
        if (status < 0)
            result = status;
    }
    if (adc_started) {
        status = audio_linein_call(AUDIO_LINEIN_ADC, &control, sizeof(control));
        if (status < 0 && result == 0)
            result = status;
    }
    if (media_selected) {
        status = audio_linein_call(AUDIO_LINEIN_FRONT_MEDIA, &media, sizeof(media));
        if (status < 0 && result == 0)
            result = status;
    }
    if (close(audio_fd) < 0 && result == 0)
        result = -errno;
    audio_fd = -1;
    media_selected = 0;
    adc_started = 0;
    amp_touched = 0;
    return result;
}

static int audio_linein_start_locked(void)
{
    struct audio_linein_cli config = { 53, 0, 1, 1, 0, NULL };
    struct audio_linein_adc control = { 0, 0, 1 };
    uint32_t media = 2;
    uint32_t input = 0;
    uint32_t mute_value = 0;
    int result;

    if (audio_fd >= 0)
        return 0;
    audio_fd = open("/dev/adec", O_RDWR | O_CLOEXEC);
    if (audio_fd < 0)
        return -errno;
    amp_touched = 1;
    result = audio_amp_command("stop\n");
    if (result < 0)
        goto fail;
    result = audio_linein_call(AUDIO_LINEIN_CLI, &config, sizeof(config));
    if (result < 0)
        goto fail;
    result = audio_linein_call(AUDIO_LINEIN_FRONT_MEDIA, &media, sizeof(media));
    if (result < 0)
        goto fail;
    media_selected = 1;
    result = audio_linein_call(AUDIO_LINEIN_INPUT, &input, sizeof(input));
    if (result < 0)
        goto fail;
    adc_started = 1;
    result = audio_linein_call(AUDIO_LINEIN_ADC, &control, sizeof(control));
    if (result < 0)
        goto fail;
    result = audio_linein_call(AUDIO_LINEIN_MUTE, &mute_value, sizeof(mute_value));
    if (result < 0)
        goto fail;
    return 0;

fail:
    audio_linein_stop_locked();
    return result;
}

int hal_audio_linein_start(void)
{
    int result;

    pthread_mutex_lock(&audio_lock);
    result = audio_linein_start_locked();
    pthread_mutex_unlock(&audio_lock);
    return result;
}

int hal_audio_linein_stop(void)
{
    int result;

    pthread_mutex_lock(&audio_lock);
    result = audio_linein_stop_locked();
    pthread_mutex_unlock(&audio_lock);
    return result;
}

int hal_audio_linein_set_mute(int muted)
{
    int result = 0;

    pthread_mutex_lock(&audio_lock);
    if (audio_fd >= 0)
        result = audio_amp_command(muted ? "stop\n" : "start\n");
    pthread_mutex_unlock(&audio_lock);
    return result;
}
