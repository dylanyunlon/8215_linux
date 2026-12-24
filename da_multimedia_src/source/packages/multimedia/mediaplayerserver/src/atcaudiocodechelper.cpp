/* Copyright Statement:
 *
 * This software/firmware and related documentation ("AutoChips Software") are
 * protected under relevant copyright laws. The information contained herein is
 * confidential and proprietary to AutoChips Inc. and/or its licensors. Without
 * the prior written permission of AutoChips inc. and/or its licensors, any
 * reproduction, modification, use or disclosure of AutoChips Software, and
 * information contained herein, in whole or in part, shall be strictly
 * prohibited.
 *
 * AutoChips Inc. (C) 2016. All rights reserved.
 *
 * BY OPENING THIS FILE, RECEIVER HEREBY UNEQUIVOCALLY ACKNOWLEDGES AND AGREES
 * THAT THE SOFTWARE/FIRMWARE AND ITS DOCUMENTATIONS ("AUTOCHIPS SOFTWARE")
 * RECEIVED FROM AUTOCHIPS AND/OR ITS REPRESENTATIVES ARE PROVIDED TO RECEIVER
 * ON AN "AS-IS" BASIS ONLY. AUTOCHIPS EXPRESSLY DISCLAIMS ANY AND ALL
 * WARRANTIES, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE OR
 * NONINFRINGEMENT. NEITHER DOES AUTOCHIPS PROVIDE ANY WARRANTY WHATSOEVER WITH
 * RESPECT TO THE SOFTWARE OF ANY THIRD PARTY WHICH MAY BE USED BY,
 * INCORPORATED IN, OR SUPPLIED WITH THE AUTOCHIPS SOFTWARE, AND RECEIVER AGREES
 * TO LOOK ONLY TO SUCH THIRD PARTY FOR ANY WARRANTY CLAIM RELATING THERETO.
 * RECEIVER EXPRESSLY ACKNOWLEDGES THAT IT IS RECEIVER'S SOLE RESPONSIBILITY TO
 * OBTAIN FROM ANY THIRD PARTY ALL PROPER LICENSES CONTAINED IN AUTOCHIPS
 * SOFTWARE. AUTOCHIPS SHALL ALSO NOT BE RESPONSIBLE FOR ANY AUTOCHIPS SOFTWARE
 * RELEASES MADE TO RECEIVER'S SPECIFICATION OR TO CONFORM TO A PARTICULAR
 * STANDARD OR OPEN FORUM. RECEIVER'S SOLE AND EXCLUSIVE REMEDY AND AUTOCHIPS'S
 * ENTIRE AND CUMULATIVE LIABILITY WITH RESPECT TO THE AUTOCHIPS SOFTWARE
 * RELEASED HEREUNDER WILL BE, AT AUTOCHIPS'S OPTION, TO REVISE OR REPLACE THE
 * AUTOCHIPS SOFTWARE AT ISSUE, OR REFUND ANY SOFTWARE LICENSE FEES OR SERVICE
 * CHARGE PAID BY RECEIVER TO AUTOCHIPS FOR SUCH AUTOCHIPS SOFTWARE AT ISSUE.
 */

#include <string.h>
#include "atcaudiocodechelper.h"
#include "atcplayerdecoder.h"

#include "mm_log.h"
#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "[MM][MP][ADECHELPER]"

#define PRINT_DEBUG(format, arg...)  MMLOG_DEBUG(LOG_MOD_DT, format, ##arg)
#define PRINT_TRACE(format, arg...)  MMLOG_TRACE(LOG_MOD_DT, format, ##arg)
#define PRINT_INFO(format, arg...)   MMLOG_INFO(LOG_MOD_DT, format, ##arg)
#define PRINT_ERROR(format, arg...)  MMLOG_ERROR(LOG_MOD_DT, format, ##arg)

int audio_wait_eos_done(AtcAudioDecoder *decoder, int timeoutMs)
{
    if (decoder == NULL)
        return -1;
    return decoder->waitEosDone(timeoutMs);
}

bool audio_decoder_seek_with_flush(AtcAudioDecoder *decoder, int64_t seekTimeUs,
    bool alreadyPaused, bool resumeAfterSeek)
{
    if (decoder == NULL)
        return false;
    return decoder->seekWithFlush(seekTimeUs, alreadyPaused, resumeAfterSeek);
}

bool audio_decoder_queue(AtcAudioDecoder *decoder, __u8 *data, __u32 len, int64_t pts)
{
    if (decoder == NULL)
        return false;
    return decoder->queueInput(data, len, pts);
}


