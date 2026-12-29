#include <jni.h>
#include <android/log.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "game.h"

namespace {

constexpr const char* kTag = "Blood2D";
constexpr const char* kCrashTag = "Blood2DCrash";
constexpr size_t kMaxDrawCmds = 2048;
constexpr int32_t kFloatsPerCmd = 15; // x, y, w, h, u0, v0, u1, v1, r, g, b, a, rotation, pivot_x, pivot_y
constexpr int32_t kIntsPerCmd = 3;    // tex_id, kind, flags

// Serialized on the single render thread to avoid per-frame heap/stack overhead.
blood2d_graphics_DrawCmd g_cmds[kMaxDrawCmds];
jfloat g_float_buf[kMaxDrawCmds * kFloatsPerCmd];
jint g_int_buf[kMaxDrawCmds * kIntsPerCmd];
uint32_t g_last_abi = 0;

bool check_trap(JNIEnv* env, const char* op) {
    const int32_t code = blood_last_trap_code();
    if (code == 0) {
        return false;
    }
    const char* raw_msg = blood_last_trap_msg();
    char buf[384];
    snprintf(
        buf,
        sizeof(buf),
        "Blood trap op=%s code=%d abi=%u msg=%s",
        op,
        code,
        g_last_abi,
        (raw_msg != nullptr && raw_msg[0] != '\0') ? raw_msg : "<no message>"
    );
    __android_log_print(ANDROID_LOG_FATAL, kCrashTag, "%s", buf);
    __android_log_print(ANDROID_LOG_ERROR, kTag, "%s", buf);
    jclass ex_cls = env->FindClass("java/lang/RuntimeException");
    if (ex_cls != nullptr) {
        env->ThrowNew(ex_cls, buf);
    }
    return true;
}

} // namespace

extern "C" {

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeThreadEnter(JNIEnv* /* env */, jclass /* clazz */) {
    return static_cast<jint>(blood_thread_enter());
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeThreadLeave(JNIEnv* /* env */, jclass /* clazz */) {
    blood_thread_leave();
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeAbiVersion(JNIEnv* env, jclass /* clazz */) {
    const uint32_t ver = game_abi_version();
    g_last_abi = ver;
    if (check_trap(env, "game_abi_version")) {
        return 0;
    }
    return static_cast<jint>(ver);
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeInit(
    JNIEnv* env,
    jclass /* clazz */,
    jint width,
    jint height
) {
    const int32_t rc = game_init(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    if (check_trap(env, "game_init")) {
        return -1;
    }
    return static_cast<jint>(rc);
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeUpdate(
    JNIEnv* env,
    jclass /* clazz */,
    jfloat delta_seconds
) {
    game_update(static_cast<float>(delta_seconds));
    check_trap(env, "game_update");
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeTouch(
    JNIEnv* env,
    jclass /* clazz */,
    jint action,
    jint pointer_id,
    jfloat x,
    jfloat y
) {
    game_touch(
        static_cast<int32_t>(action),
        static_cast<int32_t>(pointer_id),
        static_cast<float>(x),
        static_cast<float>(y)
    );
    check_trap(env, "game_touch");
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeRegisterAsset(
    JNIEnv* env,
    jclass /* clazz */,
    jint slot,
    jbyteArray path_bytes,
    jint width,
    jint height,
    jint frame_count,
    jint frame_duration_ms,
    jint loop_mode,
    jfloat u0,
    jfloat v0,
    jfloat u1,
    jfloat v1
) {
    if (path_bytes == nullptr || slot <= 0) {
        return -1;
    }
    const jsize path_len = env->GetArrayLength(path_bytes);
    if (path_len <= 0) {
        return -1;
    }
    jbyte* path = env->GetByteArrayElements(path_bytes, nullptr);
    if (path == nullptr) {
        return -1;
    }
    const int32_t rc = game_register_asset(
        static_cast<uint32_t>(slot),
        reinterpret_cast<const uint8_t*>(path),
        static_cast<size_t>(path_len),
        width < 0 ? 0u : static_cast<uint32_t>(width),
        height < 0 ? 0u : static_cast<uint32_t>(height),
        frame_count <= 0 ? 1u : static_cast<uint32_t>(frame_count),
        frame_duration_ms < 0 ? 0u : static_cast<uint32_t>(frame_duration_ms),
        loop_mode < 0 ? 0u : static_cast<uint32_t>(loop_mode),
        static_cast<float>(u0),
        static_cast<float>(v0),
        static_cast<float>(u1),
        static_cast<float>(v1)
    );
    env->ReleaseByteArrayElements(path_bytes, path, JNI_ABORT);
    if (check_trap(env, "game_register_asset")) {
        return -1;
    }
    return static_cast<jint>(rc);
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeRegisterFrame(
    JNIEnv* env,
    jclass /* clazz */,
    jint slot,
    jbyteArray path_bytes,
    jint width,
    jint height,
    jint frame_count,
    jint frame_duration_ms,
    jint loop_mode,
    jint frame_index,
    jfloat u0,
    jfloat v0,
    jfloat u1,
    jfloat v1,
    jfloat trim_x,
    jfloat trim_y,
    jfloat trim_w,
    jfloat trim_h,
    jint frame_flags
) {
    if (path_bytes == nullptr || slot <= 0 || frame_index < 0) {
        return -1;
    }
    const jsize path_len = env->GetArrayLength(path_bytes);
    if (path_len <= 0) {
        return -1;
    }
    jbyte* path = env->GetByteArrayElements(path_bytes, nullptr);
    if (path == nullptr) {
        return -1;
    }
    const int32_t rc = game_register_frame(
        static_cast<uint32_t>(slot),
        reinterpret_cast<const uint8_t*>(path),
        static_cast<size_t>(path_len),
        width < 0 ? 0u : static_cast<uint32_t>(width),
        height < 0 ? 0u : static_cast<uint32_t>(height),
        frame_count <= 0 ? 1u : static_cast<uint32_t>(frame_count),
        frame_duration_ms < 0 ? 0u : static_cast<uint32_t>(frame_duration_ms),
        loop_mode < 0 ? 0u : static_cast<uint32_t>(loop_mode),
        static_cast<uint32_t>(frame_index),
        static_cast<float>(u0),
        static_cast<float>(v0),
        static_cast<float>(u1),
        static_cast<float>(v1),
        static_cast<float>(trim_x),
        static_cast<float>(trim_y),
        static_cast<float>(trim_w),
        static_cast<float>(trim_h),
        frame_flags < 0 ? 0u : static_cast<uint32_t>(frame_flags)
    );
    env->ReleaseByteArrayElements(path_bytes, path, JNI_ABORT);
    if (check_trap(env, "game_register_frame")) {
        return -1;
    }
    return static_cast<jint>(rc);
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeRegisterFont(
    JNIEnv* env,
    jclass /* clazz */,
    jbyteArray path_bytes,
    jint cols,
    jint rows,
    jint first_char,
    jint char_count,
    jfloat cell_w,
    jfloat cell_h,
    jfloat line_gap,
    jint is_sdf,
    jshortArray advances,
    jshortArray offsets
) {
    if (path_bytes == nullptr || advances == nullptr || offsets == nullptr) {
        return -1;
    }
    const jsize path_len = env->GetArrayLength(path_bytes);
    const jsize adv_len = env->GetArrayLength(advances);
    const jsize off_len = env->GetArrayLength(offsets);
    if (path_len <= 0 || adv_len <= 0 || off_len <= 0) {
        return -1;
    }
    jbyte* path = env->GetByteArrayElements(path_bytes, nullptr);
    if (path == nullptr) {
        return -1;
    }
    jshort* adv = env->GetShortArrayElements(advances, nullptr);
    if (adv == nullptr) {
        env->ReleaseByteArrayElements(path_bytes, path, JNI_ABORT);
        return -1;
    }
    jshort* off = env->GetShortArrayElements(offsets, nullptr);
    if (off == nullptr) {
        env->ReleaseShortArrayElements(advances, adv, JNI_ABORT);
        env->ReleaseByteArrayElements(path_bytes, path, JNI_ABORT);
        return -1;
    }
    const int32_t rc = game_register_font(
        reinterpret_cast<const uint8_t*>(path),
        static_cast<size_t>(path_len),
        cols <= 0 ? 0u : static_cast<uint32_t>(cols),
        rows <= 0 ? 0u : static_cast<uint32_t>(rows),
        first_char < 0 ? 0u : static_cast<uint32_t>(first_char),
        char_count <= 0 ? 0u : static_cast<uint32_t>(char_count),
        static_cast<float>(cell_w),
        static_cast<float>(cell_h),
        static_cast<float>(line_gap),
        is_sdf <= 0 ? 0u : 1u,
        reinterpret_cast<const uint16_t*>(adv),
        static_cast<size_t>(adv_len),
        reinterpret_cast<const int16_t*>(off),
        static_cast<size_t>(off_len)
    );
    env->ReleaseShortArrayElements(offsets, off, JNI_ABORT);
    env->ReleaseShortArrayElements(advances, adv, JNI_ABORT);
    env->ReleaseByteArrayElements(path_bytes, path, JNI_ABORT);
    if (check_trap(env, "game_register_font")) {
        return -1;
    }
    return static_cast<jint>(rc);
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeRegisterTag(
    JNIEnv* env,
    jclass /* clazz */,
    jbyteArray path_bytes,
    jbyteArray tag_bytes,
    jint from_frame,
    jint to_frame,
    jint direction
) {
    if (path_bytes == nullptr || tag_bytes == nullptr) {
        return -1;
    }
    const jsize path_len = env->GetArrayLength(path_bytes);
    const jsize tag_len = env->GetArrayLength(tag_bytes);
    if (path_len <= 0 || tag_len <= 0) {
        return -1;
    }
    jbyte* path = env->GetByteArrayElements(path_bytes, nullptr);
    jbyte* tag = env->GetByteArrayElements(tag_bytes, nullptr);
    if (path == nullptr || tag == nullptr) {
        if (path != nullptr) env->ReleaseByteArrayElements(path_bytes, path, JNI_ABORT);
        if (tag != nullptr) env->ReleaseByteArrayElements(tag_bytes, tag, JNI_ABORT);
        return -1;
    }
    const int32_t rc = game_register_tag(
        reinterpret_cast<const uint8_t*>(path),
        static_cast<size_t>(path_len),
        reinterpret_cast<const uint8_t*>(tag),
        static_cast<size_t>(tag_len),
        from_frame < 0 ? 0u : static_cast<uint32_t>(from_frame),
        to_frame < 0 ? 0u : static_cast<uint32_t>(to_frame),
        direction < 0 ? 0u : static_cast<uint32_t>(direction)
    );
    env->ReleaseByteArrayElements(tag_bytes, tag, JNI_ABORT);
    env->ReleaseByteArrayElements(path_bytes, path, JNI_ABORT);
    if (check_trap(env, "game_register_tag")) {
        return -1;
    }
    return static_cast<jint>(rc);
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeSaveLoad(
    JNIEnv* env,
    jclass /* clazz */,
    jbyteArray data_bytes
) {
    if (data_bytes == nullptr) {
        return -1;
    }
    const jsize len = env->GetArrayLength(data_bytes);
    if (len <= 0) {
        return -1;
    }
    jbyte* ptr = env->GetByteArrayElements(data_bytes, nullptr);
    if (ptr == nullptr) {
        return -1;
    }
    const int32_t rc = game_save_load(
        reinterpret_cast<const uint8_t*>(ptr),
        static_cast<size_t>(len)
    );
    env->ReleaseByteArrayElements(data_bytes, ptr, JNI_ABORT);
    if (check_trap(env, "game_save_load")) {
        return -1;
    }
    return static_cast<jint>(rc);
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeSaveExport(
    JNIEnv* env,
    jclass /* clazz */,
    jbyteArray out_bytes
) {
    if (out_bytes == nullptr) {
        return 0;
    }
    const jsize cap = env->GetArrayLength(out_bytes);
    if (cap <= 0) {
        return 0;
    }
    jbyte* ptr = env->GetByteArrayElements(out_bytes, nullptr);
    if (ptr == nullptr) {
        return 0;
    }
    const uint32_t written = game_save_export(
        reinterpret_cast<uint8_t*>(ptr),
        static_cast<size_t>(cap)
    );
    env->ReleaseByteArrayElements(out_bytes, ptr, written > 0 ? 0 : JNI_ABORT);
    if (check_trap(env, "game_save_export")) {
        return 0;
    }
    return static_cast<jint>(written);
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeSetSafeInsets(
    JNIEnv* env,
    jclass /* clazz */,
    jfloat left,
    jfloat top,
    jfloat right,
    jfloat bottom
) {
    game_set_safe_insets(
        static_cast<float>(left),
        static_cast<float>(top),
        static_cast<float>(right),
        static_cast<float>(bottom)
    );
    check_trap(env, "game_set_safe_insets");
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeSetStressCount(
    JNIEnv* env,
    jclass /* clazz */,
    jint count
) {
    game_set_stress_count(count < 0 ? 0u : static_cast<uint32_t>(count));
    check_trap(env, "game_set_stress_count");
}

JNIEXPORT jbyteArray JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeDecodeAseprite(
    JNIEnv* env,
    jclass /* clazz */,
    jbyteArray ase_bytes,
    jintArray out_meta
) {
    if (ase_bytes == nullptr || out_meta == nullptr || env->GetArrayLength(out_meta) < 5) {
        return nullptr;
    }
    const jsize src_len = env->GetArrayLength(ase_bytes);
    if (src_len <= 0) {
        return nullptr;
    }
    jbyte* src = env->GetByteArrayElements(ase_bytes, nullptr);
    if (src == nullptr) {
        return nullptr;
    }

    size_t cap = 64u * 1024u;
    uint8_t* rgba = static_cast<uint8_t*>(malloc(cap));
    if (rgba == nullptr) {
        env->ReleaseByteArrayElements(ase_bytes, src, JNI_ABORT);
        return nullptr;
    }

    blood2d_assets_AseInfo info{};
    int32_t rc = game_decode_aseprite(
        reinterpret_cast<const uint8_t*>(src),
        static_cast<size_t>(src_len),
        rgba,
        cap,
        &info
    );
    if (check_trap(env, "game_decode_aseprite")) {
        free(rgba);
        env->ReleaseByteArrayElements(ase_bytes, src, JNI_ABORT);
        return nullptr;
    }
    if (rc > 0) {
        cap = static_cast<size_t>(rc);
        uint8_t* bigger = static_cast<uint8_t*>(realloc(rgba, cap));
        if (bigger == nullptr) {
            free(rgba);
            env->ReleaseByteArrayElements(ase_bytes, src, JNI_ABORT);
            return nullptr;
        }
        rgba = bigger;
        rc = game_decode_aseprite(
            reinterpret_cast<const uint8_t*>(src),
            static_cast<size_t>(src_len),
            rgba,
            cap,
            &info
        );
        if (check_trap(env, "game_decode_aseprite(retry)")) {
            free(rgba);
            env->ReleaseByteArrayElements(ase_bytes, src, JNI_ABORT);
            return nullptr;
        }
    }
    env->ReleaseByteArrayElements(ase_bytes, src, JNI_ABORT);

    if (rc != 0) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "game_decode_aseprite failed rc=%d", rc);
        free(rgba);
        return nullptr;
    }

    const size_t total = static_cast<size_t>(info.strip_width) * info.height * 4u;
    jbyteArray out = env->NewByteArray(static_cast<jsize>(total));
    if (out != nullptr && total > 0) {
        env->SetByteArrayRegion(out, 0, static_cast<jsize>(total), reinterpret_cast<const jbyte*>(rgba));
    }
    free(rgba);

    const jint meta[5] = {
        static_cast<jint>(info.strip_width),
        static_cast<jint>(info.height),
        static_cast<jint>(info.frame_count),
        static_cast<jint>(info.frame_duration_ms),
        static_cast<jint>(info.loop_mode),
    };
    env->SetIntArrayRegion(out_meta, 0, 5, meta);
    return out;
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeSnapshot(
    JNIEnv* env,
    jclass /* clazz */,
    jfloatArray out_floats,
    jintArray out_ints
) {
    if (out_floats == nullptr || out_ints == nullptr) {
        return;
    }
    blood2d_core_FrameSnapshot snap{};
    game_snapshot(&snap);
    if (check_trap(env, "game_snapshot")) {
        return;
    }

    const jfloat floats[12] = {
        snap.x,
        snap.y,
        snap.size,
        snap.vx,
        snap.r,
        snap.g,
        snap.b,
        snap.width,
        snap.height,
        snap.master_volume,
        snap.music_volume,
        snap.sfx_volume,
    };
    const jint ints[12] = {
        static_cast<jint>(snap.paused),
        static_cast<jint>(snap.initialized),
        static_cast<jint>(snap.touch_count),
        static_cast<jint>(snap.bounce_count),
        static_cast<jint>(snap.tick_count),
        static_cast<jint>(snap.draw_count),
        static_cast<jint>(snap.scene),
        static_cast<jint>(snap.sfx_mask),
        static_cast<jint>(snap.music_slot),
        static_cast<jint>(snap.music_cmd),
        static_cast<jint>(snap.music_loop),
        static_cast<jint>(snap.muted),
    };
    env->SetFloatArrayRegion(out_floats, 0, 12, floats);
    env->SetIntArrayRegion(out_ints, 0, 12, ints);
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeRenderCommands(
    JNIEnv* env,
    jclass /* clazz */,
    jfloatArray out_floats,
    jintArray out_ints
) {
    if (out_floats == nullptr || out_ints == nullptr) {
        return 0;
    }
    const jsize max_by_floats = env->GetArrayLength(out_floats) / kFloatsPerCmd;
    const jsize max_by_ints = env->GetArrayLength(out_ints) / kIntsPerCmd;
    size_t cap = static_cast<size_t>(max_by_floats < max_by_ints ? max_by_floats : max_by_ints);
    if (cap > kMaxDrawCmds) {
        cap = kMaxDrawCmds;
    }
    if (cap == 0) {
        return 0;
    }

    const uint32_t count = game_render_commands(g_cmds, cap);
    if (check_trap(env, "game_render_commands")) {
        return 0;
    }
    const size_t n = (static_cast<size_t>(count) <= cap) ? static_cast<size_t>(count) : cap;
    if (n == 0) {
        return 0;
    }

    for (size_t i = 0; i < n; ++i) {
        const size_t f = i * static_cast<size_t>(kFloatsPerCmd);
        g_float_buf[f + 0] = g_cmds[i].x;
        g_float_buf[f + 1] = g_cmds[i].y;
        g_float_buf[f + 2] = g_cmds[i].w;
        g_float_buf[f + 3] = g_cmds[i].h;
        g_float_buf[f + 4] = g_cmds[i].u0;
        g_float_buf[f + 5] = g_cmds[i].v0;
        g_float_buf[f + 6] = g_cmds[i].u1;
        g_float_buf[f + 7] = g_cmds[i].v1;
        g_float_buf[f + 8] = g_cmds[i].r;
        g_float_buf[f + 9] = g_cmds[i].g;
        g_float_buf[f + 10] = g_cmds[i].b;
        g_float_buf[f + 11] = g_cmds[i].a;
        g_float_buf[f + 12] = g_cmds[i].rotation;
        g_float_buf[f + 13] = g_cmds[i].pivot_x;
        g_float_buf[f + 14] = g_cmds[i].pivot_y;

        const size_t k = i * static_cast<size_t>(kIntsPerCmd);
        g_int_buf[k + 0] = static_cast<jint>(g_cmds[i].tex_id);
        g_int_buf[k + 1] = static_cast<jint>(g_cmds[i].kind);
        g_int_buf[k + 2] = static_cast<jint>(g_cmds[i].flags);
    }

    env->SetFloatArrayRegion(out_floats, 0, static_cast<jsize>(n * kFloatsPerCmd), g_float_buf);
    env->SetIntArrayRegion(out_ints, 0, static_cast<jsize>(n * kIntsPerCmd), g_int_buf);
    return static_cast<jint>(n);
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativePause(JNIEnv* env, jclass /* clazz */) {
    game_pause();
    check_trap(env, "game_pause");
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeResume(JNIEnv* env, jclass /* clazz */) {
    game_resume();
    check_trap(env, "game_resume");
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_BloodBridge_nativeShutdown(JNIEnv* env, jclass /* clazz */) {
    game_shutdown();
    check_trap(env, "game_shutdown");
}

} // extern "C"
