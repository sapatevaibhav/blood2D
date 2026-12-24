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

struct Clip {
    float* mono = nullptr;
    uint32_t frames = 0;
};

struct Voice {
    int32_t clip_idx = -1;
    uint32_t cursor = 0;
    int32_t active = 0; // accessed via __atomic builtins (lock-free audio callback)
};

AAudioStream* g_stream = nullptr;
int32_t g_sample_rate = 48000;
int32_t g_channels = 2;
Clip g_clips[kMaxClips]{};
Voice g_voices[kMaxVoices]{};
uint32_t g_next_voice = 0;

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
        | (static_cast<uint32_t>(p[1]) << 8)
        | (static_cast<uint32_t>(p[2]) << 16)
        | (static_cast<uint32_t>(p[3]) << 24);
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
        for (int32_t f = 0; f < num_frames; ++f) {
            if (cur >= clip.frames) {
                __atomic_store_n(&g_voices[v].active, 0, __ATOMIC_RELEASE);
                break;
            }
            const float sample = clip.mono[cur++];
            const int32_t base = f * ch;
            for (int32_t c = 0; c < ch; ++c) {
                out[base + c] += sample;
            }
        }
        g_voices[v].cursor = cur;
    }

    // Simple soft clip protection against multi-voice overlap distortion.
    for (int32_t i = 0; i < total; ++i) {
        if (out[i] > 1.0f) out[i] = 1.0f;
        else if (out[i] < -1.0f) out[i] = -1.0f;
    }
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

void close_stream() {
    if (g_stream) {
        AAudioStream_requestStop(g_stream);
        AAudioStream_close(g_stream);
        g_stream = nullptr;
    }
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
    if (g_stream) AAudioStream_requestPause(g_stream);
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_AudioNative_nativeResume(JNIEnv* /* env */, jclass /* clazz */) {
    if (g_stream) AAudioStream_requestStart(g_stream);
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_AudioNative_nativeRelease(JNIEnv* /* env */, jclass /* clazz */) {
    close_stream();
}

} // extern "C"
