/**
 * @file hal_audio.h
 * @brief 音频路由测试使用的最小 HAL 声明，不是设备侧中间件头。
 */

int hal_audio_set_decoder_gain(unsigned int gain);
int hal_audio_reset_decoder_gain(void);
int hal_audio_output_start(void);
int hal_audio_output_stop(void);
int hal_audio_linein_start(void);
int hal_audio_linein_set_mute(int muted);
int hal_audio_linein_stop(void);
typedef void (*hal_audio_volume_changed_cb_t)(void *context);
void hal_audio_set_volume_changed_callback(hal_audio_volume_changed_cb_t callback, void *context);
int hal_audio_set_volume(int volume);
int hal_audio_get_volume(int *volume);
