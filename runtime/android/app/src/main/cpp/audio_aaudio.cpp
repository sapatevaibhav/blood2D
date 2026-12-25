#include <jni.h>
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace {

constexpr const char* kTag = "Blood2DAudio";
constexpr uint32_t kMaxClips = 16;
constexpr uint32_t kMaxVoices = 12;

constexpr int32_t kMusicCmdNone = 0;
constexpr int32_t kMusicCmdPlay = 1;
constexpr int32_t kMusicCmdStop = 2;
constexpr int32_t kMusicCmdPause = 3;
constexpr int32_t kMusicCmdResume = 4;

struct Clip {
    float* mono = nullptr;
    uint32_t frames = 0;
};

struct Voice {
    int32_t clip_idx = -1;
    uint32_t cursor = 0;
    int32_t active = 0; // accessed via __atomic builtins (lock-free audio callback)
};

inline uint32_t float_to_bits(float v) {
    uint32_t b = 0;
    memcpy(&b, &v, sizeof(b));
    return b;
}

inline float bits_to_float(uint32_t b) {
    float v = 0.0f;
    memcpy(&v, &b, sizeof(v));
    return v;
}

inline float clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

AAudioStream* g_stream = nullptr;
int32_t g_sample_rate = 48000;
int32_t g_channels = 2;
Clip g_clips[kMaxClips]{};
Voice g_voices[kMaxVoices]{};
uint32_t g_next_voice = 0;

// Lock-free mixer parameters (written by render thread, read by AAudio callback).
uint32_t g_master_vol_bits = 0x3f800000u; // 1.0f
uint32_t g_music_vol_bits = 0x3f333333u;  // 0.7f
uint32_t g_sfx_vol_bits = 0x3f800000u;    // 1.0f
int32_t g_muted = 0;

// Lock-free music channel state.
int32_t g_music_clip_idx = -1;
uint32_t g_music_cursor = 0;
int32_t g_music_playing = 0;
int32_t g_music_paused = 0;
int32_t g_music_loop = 1;

// Callback-local smoothed gains to prevent clicks on volume/mute/pause/resume.
float g_cur_master_gain = 0.0f;
float g_cur_music_gain = 0.0f;
float g_cur_sfx_gain = 1.0f;

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
        | (static_cast<uint32_t>(p[1]) << 8)
        | (static_cast<uint32_t>(p[2]) << 16)
        | (static_cast<uint32_t>(p[3]) << 24);
}

inline float ramp_toward(float cur, float target, float step) {
    if (cur < target) {
        cur += step;
        return (cur > target) ? target : cur;
    }
    if (cur > target) {
        cur -= step;
        return (cur < target) ? target : cur;
    }
    return cur;
}

aaudio_data_callback_result_t on_audio_ready(
    AAudioStream* /* stream */,
    void* /* user_data */,
    void* audio_data,
    int32_t num_frames
) {
    float* out = static_cast<float*>(audio_data);
    const int32_t ch = g_channels;
    const int32_t total = num_frames * ch;
    memset(out, 0, static_cast<size_t>(total) * sizeof(float));

    const int32_t muted = __atomic_load_n(&g_muted, __ATOMIC_ACQUIRE);
    const float target_master = muted ? 0.0f : bits_to_float(__atomic_load_n(&g_master_vol_bits, __ATOMIC_ACQUIRE));
    const float target_sfx = bits_to_float(__atomic_load_n(&g_sfx_vol_bits, __ATOMIC_ACQUIRE));
    const int32_t m_playing = __atomic_load_n(&g_music_playing, __ATOMIC_ACQUIRE);
    const int32_t m_paused = __atomic_load_n(&g_music_paused, __ATOMIC_ACQUIRE);
    const float target_music = (m_playing && !m_paused)
        ? bits_to_float(__atomic_load_n(&g_music_vol_bits, __ATOMIC_ACQUIRE))
        : 0.0f;
    const float ramp_step = (g_sample_rate > 0) ? (1.0f / (static_cast<float>(g_sample_rate) * 0.006f)) : 0.01f;

    // 1. Mix concurrent SFX voices.
    for (uint32_t v = 0; v < kMaxVoices; ++v) {
        if (__atomic_load_n(&g_voices[v].active, __ATOMIC_ACQUIRE) == 0) {
            continue;
        }
        const int32_t cidx = g_voices[v].clip_idx;
        if (cidx < 0 || static_cast<uint32_t>(cidx) >= kMaxClips || !g_clips[cidx].mono) {
            __atomic_store_n(&g_voices[v].active, 0, __ATOMIC_RELEASE);
            continue;
        }
        const Clip& clip = g_clips[cidx];
        uint32_t cur = g_voices[v].cursor;
        float sfx_gain = g_cur_sfx_gain;
        for (int32_t f = 0; f < num_frames; ++f) {
            if (cur >= clip.frames) {
                __atomic_store_n(&g_voices[v].active, 0, __ATOMIC_RELEASE);
                break;
            }
            sfx_gain = ramp_toward(sfx_gain, target_sfx, ramp_step);
            const float sample = clip.mono[cur++] * sfx_gain;
            const int32_t base = f * ch;
            for (int32_t c = 0; c < ch; ++c) {
                out[base + c] += sample;
            }
        }
        g_voices[v].cursor = cur;
    }
    g_cur_sfx_gain = ramp_toward(g_cur_sfx_gain, target_sfx, ramp_step * static_cast<float>(num_frames));

    // 2. Mix looping background music channel.
    const int32_t m_idx = __atomic_load_n(&g_music_clip_idx, __ATOMIC_ACQUIRE);
    const int32_t m_loop = __atomic_load_n(&g_music_loop, __ATOMIC_ACQUIRE);
    if (m_idx >= 0 && static_cast<uint32_t>(m_idx) < kMaxClips && g_clips[m_idx].mono && (m_playing || g_cur_music_gain > 0.0001f)) {
        const Clip& mclip = g_clips[m_idx];
        uint32_t mcur = g_music_cursor;
        float mg = g_cur_music_gain;
        for (int32_t f = 0; f < num_frames; ++f) {
            mg = ramp_toward(mg, target_music, ramp_step);
            if (!m_playing || m_paused) {
                if (mg <= 0.0001f) {
                    mg = 0.0f;
                    break;
                }
            }
            if (mcur >= mclip.frames) {
                if (m_loop) {
                    mcur = 0;
                } else {
                    __atomic_store_n(&g_music_playing, 0, __ATOMIC_RELEASE);
                    mg = 0.0f;
                    break;
                }
            }
            const float sample = mclip.mono[mcur++] * mg;
            const int32_t base = f * ch;
            for (int32_t c = 0; c < ch; ++c) {
                out[base + c] += sample;
            }
        }
        g_music_cursor = mcur;
        g_cur_music_gain = mg;
    } else {
        g_cur_music_gain = ramp_toward(g_cur_music_gain, target_music, ramp_step * static_cast<float>(num_frames));
    }

    // 3. Apply click-free master gain / mute ramp + soft clip protection.
    float master = g_cur_master_gain;
    for (int32_t f = 0; f < num_frames; ++f) {
        master = ramp_toward(master, target_master, ramp_step);
        const int32_t base = f * ch;
        for (int32_t c = 0; c < ch; ++c) {
            float s = out[base + c] * master;
            if (s > 1.0f) s = 1.0f;
            else if (s < -1.0f) s = -1.0f;
            out[base + c] = s;
        }
    }
    g_cur_master_gain = master;
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void on_audio_error(AAudioStream* /* stream */, void* /* user_data */, aaudio_result_t err) {
    __android_log_print(ANDROID_LOG_WARN, kTag, "AAudio error callback: %s", AAudio_convertResultToText(err));
}

bool decode_wav_to_clip(const uint8_t* data, size_t len, uint32_t slot) {
    if (slot >= kMaxClips || len < 44) return false;
    if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) return false;

    uint16_t audio_fmt = 0;
    uint16_t channels = 0;
    uint32_t src_rate = 0;
    uint16_t bits = 0;
    const uint8_t* pcm = nullptr;
    uint32_t pcm_bytes = 0;

    size_t pos = 12;
    while (pos + 8 <= len) {
        const uint32_t sz = read_u32_le(data + pos + 4);
        const uint8_t* body = data + pos + 8;
        if (pos + 8 + sz > len) break;
        if (memcmp(data + pos, "fmt ", 4) == 0 && sz >= 16) {
            audio_fmt = read_u16_le(body);
            channels = read_u16_le(body + 2);
            src_rate = read_u32_le(body + 4);
            bits = read_u16_le(body + 14);
        } else if (memcmp(data + pos, "data", 4) == 0) {
            pcm = body;
            pcm_bytes = sz;
        }
        pos += 8 + sz + (sz & 1u);
    }

    if (audio_fmt != 1 || bits != 16 || channels == 0 || src_rate == 0 || !pcm || pcm_bytes == 0) {
        return false;
    }

    const uint32_t src_frames = pcm_bytes / (static_cast<uint32_t>(channels) * 2u);
    if (src_frames == 0) return false;

    const double ratio = static_cast<double>(g_sample_rate) / static_cast<double>(src_rate);
    const uint32_t dst_frames = static_cast<uint32_t>(src_frames * ratio);
    if (dst_frames == 0) return false;

    float* mono = static_cast<float*>(malloc(static_cast<size_t>(dst_frames) * sizeof(float)));
    if (!mono) return false;

    const int16_t* s16 = reinterpret_cast<const int16_t*>(pcm);
    for (uint32_t i = 0; i < dst_frames; ++i) {
        const double src_pos = static_cast<double>(i) / ratio;
        uint32_t i0 = static_cast<uint32_t>(src_pos);
        if (i0 >= src_frames) i0 = src_frames - 1;
        const uint32_t i1 = (i0 + 1 < src_frames) ? (i0 + 1) : i0;
        const float frac = static_cast<float>(src_pos - static_cast<double>(i0));

        float v0 = 0.0f;
        float v1 = 0.0f;
        for (uint16_t c = 0; c < channels; ++c) {
            v0 += static_cast<float>(s16[i0 * channels + c]) / 32768.0f;
            v1 += static_cast<float>(s16[i1 * channels + c]) / 32768.0f;
        }
        v0 /= static_cast<float>(channels);
        v1 /= static_cast<float>(channels);
        mono[i] = v0 + (v1 - v0) * frac;
    }

    if (g_clips[slot].mono) free(g_clips[slot].mono);
    g_clips[slot].mono = mono;
    g_clips[slot].frames = dst_frames;
    return true;
}

void trigger_clip(uint32_t slot) {
    if (slot >= kMaxClips || !g_clips[slot].mono) return;
    const uint32_t v = g_next_voice;
    g_next_voice = (v + 1u) % kMaxVoices;
    __atomic_store_n(&g_voices[v].active, 0, __ATOMIC_RELEASE);
    g_voices[v].clip_idx = static_cast<int32_t>(slot);
    g_voices[v].cursor = 0;
    __atomic_store_n(&g_voices[v].active, 1, __ATOMIC_RELEASE);
}

void apply_music_cmd(int32_t slot, int32_t cmd, int32_t loop) {
    switch (cmd) {
        case kMusicCmdPlay:
            if (slot >= 0 && static_cast<uint32_t>(slot) < kMaxClips && g_clips[slot].mono) {
                __atomic_store_n(&g_music_playing, 0, __ATOMIC_RELEASE);
                __atomic_store_n(&g_music_clip_idx, slot, __ATOMIC_RELEASE);
                __atomic_store_n(&g_music_loop, loop ? 1 : 0, __ATOMIC_RELEASE);
                g_music_cursor = 0;
                __atomic_store_n(&g_music_paused, 0, __ATOMIC_RELEASE);
                __atomic_store_n(&g_music_playing, 1, __ATOMIC_RELEASE);
            }
            break;
        case kMusicCmdStop:
            __atomic_store_n(&g_music_playing, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&g_music_paused, 0, __ATOMIC_RELEASE);
            g_music_cursor = 0;
            break;
        case kMusicCmdPause:
            __atomic_store_n(&g_music_paused, 1, __ATOMIC_RELEASE);
            break;
        case kMusicCmdResume:
            __atomic_store_n(&g_music_paused, 0, __ATOMIC_RELEASE);
            break;
        default:
            break;
    }
}

void close_stream() {
    if (g_stream) {
        AAudioStream_requestStop(g_stream);
        AAudioStream_close(g_stream);
        g_stream = nullptr;
    }
    __atomic_store_n(&g_music_playing, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_music_paused, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_music_clip_idx, -1, __ATOMIC_RELEASE);
    g_music_cursor = 0;
    g_cur_master_gain = 0.0f;
    g_cur_music_gain = 0.0f;
    for (uint32_t v = 0; v < kMaxVoices; ++v) {
        __atomic_store_n(&g_voices[v].active, 0, __ATOMIC_RELEASE);
    }
    for (uint32_t i = 0; i < kMaxClips; ++i) {
        if (g_clips[i].mono) {
            free(g_clips[i].mono);
            g_clips[i].mono = nullptr;
            g_clips[i].frames = 0;
        }
    }
}

} // namespace

extern "C" {

JNIEXPORT jboolean JNICALL
Java_dev_blood2d_poc_AudioNative_nativeInit(JNIEnv* /* env */, jclass /* clazz */) {
    close_stream();

    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) {
        return JNI_FALSE;
    }
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_EXCLUSIVE);
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_SONIFICATION);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setDataCallback(builder, on_audio_ready, nullptr);
    AAudioStreamBuilder_setErrorCallback(builder, on_audio_error, nullptr);

    aaudio_result_t rc = AAudioStreamBuilder_openStream(builder, &g_stream);
    AAudioStreamBuilder_delete(builder);
    if (rc != AAUDIO_OK || !g_stream) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "AAudio openStream failed: %s", AAudio_convertResultToText(rc));
        g_stream = nullptr;
        return JNI_FALSE;
    }

    g_sample_rate = AAudioStream_getSampleRate(g_stream);
    g_channels = AAudioStream_getChannelCount(g_stream);
    const int32_t burst = AAudioStream_getFramesPerBurst(g_stream);
    AAudioStream_setBufferSizeInFrames(g_stream, burst * 2);
    const int32_t buf_frames = AAudioStream_getBufferSizeInFrames(g_stream);
    const int32_t perf = AAudioStream_getPerformanceMode(g_stream);
    const int32_t sharing = AAudioStream_getSharingMode(g_stream);
    g_cur_master_gain = 0.0f;

    rc = AAudioStream_requestStart(g_stream);
    if (rc != AAUDIO_OK) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "AAudio requestStart failed: %s", AAudio_convertResultToText(rc));
        close_stream();
        return JNI_FALSE;
    }

    __android_log_print(
        ANDROID_LOG_INFO, kTag,
        "AAudio started: sr=%d ch=%d burst=%d bufFrames=%d (%.1f ms) perf=%s sharing=%s",
        g_sample_rate, g_channels, burst, buf_frames,
        (g_sample_rate > 0) ? (1000.0 * buf_frames / g_sample_rate) : 0.0,
        (perf == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY) ? "LOW_LATENCY" : "NORMAL",
        (sharing == AAUDIO_SHARING_MODE_EXCLUSIVE) ? "EXCLUSIVE" : "SHARED"
    );
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_dev_blood2d_poc_AudioNative_nativeLoadWav(
    JNIEnv* env,
    jclass /* clazz */,
    jint slot,
    jbyteArray wav_bytes
) {
    if (!wav_bytes || slot < 0 || static_cast<uint32_t>(slot) >= kMaxClips) return JNI_FALSE;
    const jsize len = env->GetArrayLength(wav_bytes);
    if (len <= 0) return JNI_FALSE;
    jbyte* ptr = env->GetByteArrayElements(wav_bytes, nullptr);
    if (!ptr) return JNI_FALSE;
    const bool ok = decode_wav_to_clip(reinterpret_cast<const uint8_t*>(ptr), static_cast<size_t>(len), static_cast<uint32_t>(slot));
    env->ReleaseByteArrayElements(wav_bytes, ptr, JNI_ABORT);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_AudioNative_nativeApplyState(
    JNIEnv* /* env */,
    jclass /* clazz */,
    jfloat master_vol,
    jfloat music_vol,
    jfloat sfx_vol,
    jint muted,
    jint music_slot,
    jint music_cmd,
    jint music_loop
) {
    if (!g_stream) return;
    __atomic_store_n(&g_master_vol_bits, float_to_bits(clamp01(master_vol)), __ATOMIC_RELEASE);
    __atomic_store_n(&g_music_vol_bits, float_to_bits(clamp01(music_vol)), __ATOMIC_RELEASE);
    __atomic_store_n(&g_sfx_vol_bits, float_to_bits(clamp01(sfx_vol)), __ATOMIC_RELEASE);
    __atomic_store_n(&g_muted, muted ? 1 : 0, __ATOMIC_RELEASE);
    if (music_cmd != kMusicCmdNone) {
        apply_music_cmd(music_slot, music_cmd, music_loop);
    }
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_AudioNative_nativePlayMask(JNIEnv* /* env */, jclass /* clazz */, jint mask) {
    if (!g_stream || mask == 0) return;
    const uint32_t m = static_cast<uint32_t>(mask);
    for (uint32_t bit = 0; bit < 16u; ++bit) {
        if ((m & (1u << bit)) != 0u) {
            trigger_clip(bit);
        }
    }
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_AudioNative_nativePause(JNIEnv* /* env */, jclass /* clazz */) {
    if (g_stream) {
        g_cur_master_gain = 0.0f;
        AAudioStream_requestPause(g_stream);
    }
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_AudioNative_nativeResume(JNIEnv* /* env */, jclass /* clazz */) {
    if (g_stream) {
        g_cur_master_gain = 0.0f;
        AAudioStream_requestStart(g_stream);
    }
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_AudioNative_nativeRelease(JNIEnv* /* env */, jclass /* clazz */) {
    close_stream();
}

} // extern "C"
