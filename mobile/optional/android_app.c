#include "android_app.h"

#ifdef __ANDROID__

#include "fallback_screen.h"

#if defined(MUGFX_DIAGNOSTICS)
#include "diagnostics.h"
#define APP_DLOG(...) mugfx_diag_log(__VA_ARGS__)
#define APP_DERR(...) mugfx_diag_error(__VA_ARGS__)
#else
#define APP_DLOG(...) ((void)0)
#define APP_DERR(...) ((void)0)
#endif

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "mugfx_android"

static void app_diag_failure(AndroidApp *app) {
#ifdef MUGFX_DIAGNOSTICS
    if (app && app->native)
        mugfx_diag_show_failure(app->native, app->fail_title, app->fail_detail);
#else
    (void)app;
#endif
}

// Build the Gpu, surface and frame graph for the current window. On failure the
// recorded title/detail describe what to tell the player; nothing is asserted
// here because a phone can genuinely be missing Vulkan or a drawable window.
static bool android_try_init(AndroidApp *app) {
    ANativeWindow *win = app->native ? app->native->window : NULL;
    APP_DLOG("try_init: begin window=%p", (void *)win);
    snprintf(app->fail_title, sizeof app->fail_title, "%s", "NO DRAWING SURFACE");
    snprintf(app->fail_detail, sizeof app->fail_detail, "%s",
             "Android has not given the app a window to draw into yet. Bring the app to the front and retry.");
    if (!win) {
        APP_DERR("try_init: no window");
        return false;
    }

    uint32_t w = (uint32_t)ANativeWindow_getWidth(win);
    uint32_t h = (uint32_t)ANativeWindow_getHeight(win);
    APP_DLOG("try_init: window size=%ux%u", w, h);
    if (!w || !h) {
        APP_DERR("try_init: window has zero size");
        return false;
    }

    if (!app->gpu) {
        GpuDesc d = app->gpu_desc;
        if (!d.name) d.name = "mugfx_android";
        d.width  = w;
        d.height = h;
        APP_DLOG("try_init: gpu_create name=%s size=%ux%u", d.name, w, h);
        app->gpu = gpu_create(&d);
        if (!app->gpu) {
            snprintf(app->fail_title, sizeof app->fail_title, "%s", "VULKAN UNAVAILABLE");
            snprintf(app->fail_detail, sizeof app->fail_detail,
                     "This device did not provide a usable Vulkan device for %s. Update Android or the GPU driver, then retry. (%s)",
                     d.name, gpu_last_error());
            APP_DERR("try_init: gpu_create failed: %s", gpu_last_error());
            return false;
        }
        APP_DLOG("try_init: gpu_create ok");
    }

    VkAndroidSurfaceCreateInfoKHR sci = {
        .sType  = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
        .window = win
    };
    APP_DLOG("try_init: vkCreateAndroidSurfaceKHR");
    if (vkCreateAndroidSurfaceKHR(gpu_raw_instance(app->gpu), &sci, NULL, &app->surface) != VK_SUCCESS) {
        app->surface = VK_NULL_HANDLE;
        snprintf(app->fail_title, sizeof app->fail_title, "%s", "SURFACE UNAVAILABLE");
        snprintf(app->fail_detail, sizeof app->fail_detail, "%s",
                 "The app could not attach a Vulkan surface to the Android window. Rotate the device or reopen the app, then retry.");
        APP_DERR("try_init: vkCreateAndroidSurfaceKHR failed");
        return false;
    }
    APP_DLOG("try_init: android surface ok");

    bool ok = app->gpu_has_surface
        ? gpu_resume(app->gpu, app->surface, w, h)
        : gpu_set_surface(app->gpu, app->surface);
    if (!ok) {
        snprintf(app->fail_title, sizeof app->fail_title, "%s", "GRAPHICS SETUP FAILED");
        snprintf(app->fail_detail, sizeof app->fail_detail, "%s", gpu_error(app->gpu));
        APP_DERR("try_init: %s failed: %s", app->gpu_has_surface ? "gpu_resume" : "gpu_set_surface",
                 gpu_error(app->gpu));
        vkDestroySurfaceKHR(gpu_raw_instance(app->gpu), app->surface, NULL);
        app->surface = VK_NULL_HANDLE;
        return false;
    }
    app->gpu_has_surface = true;
    APP_DLOG("try_init: swapchain ok");

    if (!app->fg) {
        APP_DLOG("try_init: fg_create");
        app->fg = fg_create(app->gpu);
        if (!app->fg) {
            snprintf(app->fail_title, sizeof app->fail_title, "%s", "RENDERER SETUP FAILED");
            snprintf(app->fail_detail, sizeof app->fail_detail, "%s (%s)",
                     "The frame graph could not be created for this GPU. Retry, or close and reopen the app.",
                     gpu_error(app->gpu));
            APP_DERR("try_init: fg_create failed: %s", gpu_error(app->gpu));
            return false;
        }
    }

    app->width  = w;
    app->height = h;
    app->ready  = true;
    APP_DLOG("try_init: ready %ux%u", w, h);
    return true;
}

// Release the swapchain so the window can be CPU-locked by the fallback screen.
// Pipelines survive gpu_suspend, so a successful retry does not rebuild them.
static void fallback_detach_surface(AndroidApp *app) {
    if (app->gpu && app->surface) {
        if (app->ready && app->on_surface_lost) app->on_surface_lost(app);
        gpu_suspend(app->gpu);
        vkDestroySurfaceKHR(gpu_raw_instance(app->gpu), app->surface, NULL);
        app->surface = VK_NULL_HANDLE;
    }
    app->ready = false;
}

// Write one fallback frame straight into the Android window buffer. No Vulkan.
static bool fallback_present(AndroidApp *app) {
    ANativeWindow *win = app->native ? app->native->window : NULL;
    if (!win) return false;
    int32_t w = ANativeWindow_getWidth(win);
    int32_t h = ANativeWindow_getHeight(win);
    if (w <= 0 || h <= 0) return false;
    if (ANativeWindow_setBuffersGeometry(win, w, h, WINDOW_FORMAT_RGBA_8888) != 0) return false;

    ANativeWindow_Buffer buf;
    if (ANativeWindow_lock(win, &buf, NULL) != 0) return false;
    if (buf.bits)
        fallback_draw((uint32_t *)buf.bits, buf.width, buf.height, buf.stride,
                      app->fail_title, app->fail_detail);
    ANativeWindow_unlockAndPost(win);
    return buf.bits != NULL;
}

bool app_fallback(AndroidApp *app, const char *title, const char *detail) {
    assert(app && app->native);
    char want_title[sizeof app->fail_title];
    char want_detail[sizeof app->fail_detail];
    snprintf(want_title, sizeof want_title, "%s",
             title && *title ? title : *app->fail_title ? app->fail_title : "SOMETHING WENT WRONG");
    snprintf(want_detail, sizeof want_detail, "%s", detail ? detail : app->fail_detail);
    memcpy(app->fail_title, want_title, sizeof want_title);
    memcpy(app->fail_detail, want_detail, sizeof want_detail);
    APP_DERR("fallback screen: %s | %s", app->fail_title, app->fail_detail);
    app_diag_failure(app);

    for (;;) {
        LOGE(TAG, "fallback screen: %s | %s", app->fail_title, app->fail_detail);
        APP_DLOG("fallback loop: retry UI shown");
        app->showing_fallback = true;
        fallback_detach_surface(app);

        bool retry = false, decided = false;
        while (!decided && !app->native->destroyRequested) {
            for (uint32_t i = 0; i < APP_MAX_TOUCHES; ++i) {
                app->input.touches[i].dx       = 0.0f;
                app->input.touches[i].dy       = 0.0f;
                app->input.touches[i].pressed  = false;
                app->input.touches[i].released = false;
            }
            app->input.back_pressed = false;

            int events = 0;
            struct android_poll_source *src = NULL;
            ALooper_pollOnce(app->native->window ? 16 : -1, NULL, &events, (void **)&src);
            if (src) src->process(app->native, src);
            if (app->native->destroyRequested) break;

            if (app->input.back_pressed) break; // back = exit, like the EXIT button

            if (app->native->window) {
                fallback_present(app);
                int32_t w = ANativeWindow_getWidth(app->native->window);
                int32_t h = ANativeWindow_getHeight(app->native->window);
                for (uint32_t i = 0; i < APP_MAX_TOUCHES; ++i) {
                    if (!app->input.touches[i].pressed) continue;
                    FallbackAction action = fallback_hit(w, h, app->input.touches[i].x, app->input.touches[i].y);
                    if (action == FALLBACK_NONE) continue;
                    retry   = action == FALLBACK_RETRY;
                    decided = true;
                    break;
                }
            }
        }
        app->showing_fallback = false;

        if (retry && android_try_init(app)) {
            APP_DLOG("fallback loop: retry succeeded");
            return true;
        }
        if (retry) {
            // init failed again: show the new reason
            APP_DERR("fallback loop: retry failed: %s", app->fail_detail);
            app_diag_failure(app);
            continue;
        }

        APP_DLOG("fallback loop: exit requested");
        app->exit_requested = true;
        if (app->native->activity) ANativeActivity_finish(app->native->activity);
        return false;
    }
}

static void android_init_window(AndroidApp *app) {
    APP_DLOG("lifecycle: APP_CMD_INIT_WINDOW");
    if (!android_try_init(app)) {
        APP_DERR("lifecycle: init failed, entering fallback");
        app_fallback(app, NULL, NULL);
    }
}


static void android_term_window(AndroidApp *app) {
    APP_DLOG("lifecycle: APP_CMD_TERM_WINDOW");
    if (app->ready && app->on_surface_lost)
        app->on_surface_lost(app);
    app->ready = false;
    if (app->gpu && app->surface) {
        gpu_suspend(app->gpu);
        vkDestroySurfaceKHR(gpu_raw_instance(app->gpu), app->surface, NULL);
        app->surface = VK_NULL_HANDLE;
    }
}

static void on_app_cmd(struct android_app *native, int32_t cmd) {
    AndroidApp *app = (AndroidApp *)native->userData;
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        if (app->showing_fallback) break; // the fallback loop re-initializes after Retry
        android_init_window(app);
        break;
    case APP_CMD_TERM_WINDOW:
        android_term_window(app);
        break;
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONFIG_CHANGED:
        APP_DLOG("lifecycle: resize/config cmd=%d", (int)cmd);
        if (app->ready && app->native->window) {
            uint32_t w = (uint32_t)ANativeWindow_getWidth(app->native->window);
            uint32_t h = (uint32_t)ANativeWindow_getHeight(app->native->window);
            if (w && h && (w != app->width || h != app->height)) {
                APP_DLOG("lifecycle: gpu_resize %ux%u -> %ux%u", app->width, app->height, w, h);
                app->width  = w;
                app->height = h;
                if (gpu_resize(app->gpu, w, h) && app->on_resize)
                    app->on_resize(app);
                else
                    APP_DERR("lifecycle: gpu_resize failed: %s", gpu_error(app->gpu));
            }
        }
        break;
    case APP_CMD_GAINED_FOCUS: app->focused = true;  APP_DLOG("lifecycle: gained focus"); break;
    case APP_CMD_LOST_FOCUS:   app->focused = false; APP_DLOG("lifecycle: lost focus"); break;
    case APP_CMD_RESUME:       app->paused  = false; APP_DLOG("lifecycle: resume"); break;
    case APP_CMD_PAUSE:        app->paused  = true;  APP_DLOG("lifecycle: pause"); break;
    case APP_CMD_DESTROY:      APP_DLOG("lifecycle: destroy"); break;
    default: break;
    }
}

static int32_t on_input_event(struct android_app *native, AInputEvent *ev) {
    AndroidApp *app = (AndroidApp *)native->userData;
    int32_t type = AInputEvent_getType(ev);
    if (type == AINPUT_EVENT_TYPE_KEY) {
        if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_DOWN &&
            AKeyEvent_getKeyCode(ev) == AKEYCODE_BACK) {
            app->input.back_pressed = true;
            return 1;
        }
        return 0;
    }
    if (type != AINPUT_EVENT_TYPE_MOTION) return 0;

    int32_t action = AMotionEvent_getAction(ev);
    int32_t code   = action & AMOTION_EVENT_ACTION_MASK;
    int32_t pidx   = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
    size_t  pcount = AMotionEvent_getPointerCount(ev);

    if (code == AMOTION_EVENT_ACTION_CANCEL) {
        for (uint32_t i = 0; i < APP_MAX_TOUCHES; ++i) {
            if (app->input.touches[i].down) {
                app->input.touches[i].down     = false;
                app->input.touches[i].released = true;
            }
        }
        app->input.touch_count = 0;
        return 1;
    }

    for (size_t pi = 0; pi < pcount; ++pi) {
        int32_t id = AMotionEvent_getPointerId(ev, pi);
        float   x  = AMotionEvent_getX(ev, pi);
        float   y  = AMotionEvent_getY(ev, pi);
        bool is_target = ((int32_t)pi == pidx);
        bool is_down   = (code == AMOTION_EVENT_ACTION_DOWN || code == AMOTION_EVENT_ACTION_POINTER_DOWN);
        bool is_up     = (code == AMOTION_EVENT_ACTION_UP   || code == AMOTION_EVENT_ACTION_POINTER_UP);

        int32_t slot = -1;
        for (uint32_t i = 0; i < APP_MAX_TOUCHES; ++i) {
            if ((app->input.touches[i].down || app->input.touches[i].released) && app->input.touches[i].id == id) {
                slot = (int32_t)i;
                break;
            }
            if (slot < 0 && !app->input.touches[i].down && !app->input.touches[i].released)
                slot = (int32_t)i;
        }
        if (slot < 0) continue;

        TouchPoint *t = &app->input.touches[slot];
        if (is_target && is_down) {
            *t = (TouchPoint){ .id = id, .x = x, .y = y, .down = true, .pressed = true };
        } else if (is_target && is_up) {
            t->dx += x - t->x; t->dy += y - t->y;
            t->x = x; t->y = y; t->down = false; t->released = true;
        } else if (t->down) {
            t->dx += x - t->x; t->dy += y - t->y;
            t->x = x; t->y = y;
        }
    }

    uint32_t active = 0;
    for (uint32_t i = 0; i < APP_MAX_TOUCHES; ++i)
        if (app->input.touches[i].down) ++active;
    app->input.touch_count = active;
    return 1;
}

bool app_start_desc(AndroidApp *app, struct android_app *native, const GpuDesc *desc) {
    assert(app && native);
    memset(app, 0, sizeof *app);
    app->native = native;
    app->gpu_desc = desc ? *desc : (GpuDesc){
        .name = "mugfx_android",
#ifdef ENABLE_VALIDATION
        .enable_validation = true,
#endif
        .vsync = true,
        .enable_async_frames = true,
    };
    native->userData     = app;
    native->onAppCmd     = on_app_cmd;
    native->onInputEvent = on_input_event;
#ifdef MUGFX_DIAGNOSTICS
    const char *diag_name = app->gpu_desc.name ? app->gpu_desc.name : "mugfx_android";
    mugfx_diag_start(native, diag_name);
    APP_DLOG("app_start: activity=%p sdk=%d name=%s", (void *)native->activity,
             native->activity ? (int)native->activity->sdkVersion : -1, diag_name);
#endif

    while (!app->ready && !native->destroyRequested) {
        int events = 0;
        struct android_poll_source *src = NULL;
        if (ALooper_pollOnce(-1, NULL, &events, (void **)&src) >= 0 && src)
            src->process(native, src);
    }
    return app->ready;
}

bool app_start(AndroidApp *app, struct android_app *native, const char *name) {
    GpuDesc desc = {
        .name = name ? name : "mugfx_android",
#ifdef ENABLE_VALIDATION
        .enable_validation = true,
#endif
        .vsync = true,
        .enable_async_frames = true,
    };
    return app_start_desc(app, native, &desc);
}

bool app_poll(AndroidApp *app) {
    assert(app && app->native);
    if (app->exit_requested) return false;
    app->native->userData   = app;
    app->input.back_pressed = false;
    for (uint32_t i = 0; i < APP_MAX_TOUCHES; ++i) {
        app->input.touches[i].dx       = 0.0f;
        app->input.touches[i].dy       = 0.0f;
        app->input.touches[i].pressed  = false;
        app->input.touches[i].released = false;
    }

    int events = 0;
    struct android_poll_source *src = NULL;
    while (ALooper_pollOnce((app->ready && !app->paused) ? 0 : -1, NULL, &events, (void **)&src) >= 0) {
        if (src) src->process(app->native, src);
        if (app->native->destroyRequested) return false;
        if (!app->ready) break;
    }

    if (app->ready && app->native->window) {
        uint32_t w = (uint32_t)ANativeWindow_getWidth(app->native->window);
        uint32_t h = (uint32_t)ANativeWindow_getHeight(app->native->window);
        if (w && h && (w != app->width || h != app->height)) {
            app->width  = w;
            app->height = h;
            if (gpu_resize(app->gpu, w, h) && app->on_resize)
                app->on_resize(app);
        }
    }
    return !app->native->destroyRequested;
}

void app_quit(AndroidApp *app) {
    if (!app) return;
    APP_DLOG("app_quit: begin");
    android_term_window(app);
    if (app->fg)  { fg_destroy(app->fg);  app->fg  = NULL; }
    if (app->gpu) { gpu_destroy(app->gpu); app->gpu = NULL; }
#ifdef MUGFX_DIAGNOSTICS
    mugfx_diag_dismiss();
    mugfx_diag_stop();
#endif
}

DataSpan app_asset(struct android_app *native, const char *rel_path) {
    if (!native || !native->activity || !native->activity->assetManager || !rel_path) return SPAN_NIL;
    AAsset *asset = AAssetManager_open(native->activity->assetManager, rel_path, AASSET_MODE_BUFFER);
    if (!asset) {
        LOGE(TAG, "missing asset: %s", rel_path);
        APP_DERR("asset missing: %s", rel_path);
        return SPAN_NIL;
    }
    off64_t len = AAsset_getLength64(asset);
    if (len <= 0 || len > (off64_t)(256u * 1024u * 1024u)) {
        AAsset_close(asset);
        APP_DERR("asset has invalid length: %s (%lld)", rel_path, (long long)len);
        return SPAN_NIL;
    }
    void *buf = malloc((size_t)len);
    if (!buf) {
        AAsset_close(asset);
        APP_DERR("asset allocation failed: %s (%lld bytes)", rel_path, (long long)len);
        return SPAN_NIL;
    }
    int64_t rd = AAsset_read(asset, buf, (size_t)len);
    AAsset_close(asset);
    if (rd != len) {
        free(buf);
        APP_DERR("asset read failed: %s (%lld of %lld bytes)", rel_path, (long long)rd, (long long)len);
        return SPAN_NIL;
    }
    return (DataSpan){ .data = buf, .size = (uint32_t)len };
}

DataSpan app_asset_required(struct android_app *native, const char *rel_path) {
    for (;;) {
        DataSpan asset = app_asset(native, rel_path);
        if (asset.data) return asset;
        AndroidApp *app = native ? (AndroidApp *)native->userData : NULL;
        char what[160];
        snprintf(what, sizeof what, "%s: file is missing from the app package or unreadable.",
                 rel_path ? rel_path : "asset");
        APP_DERR("required asset failed: %s", what);
        if (!app || !app->native || !app_fallback(app, "ASSET MISSING", what)) return SPAN_NIL;
    }
}

void app_asset_free(DataSpan asset) {
    free((void *)asset.data);
}

ShaderId app_shader(Gpu *g, struct android_app *native, const char *rel_path, StageFlags stage) {
    for (;;) {
        DataSpan spv = app_asset(native, rel_path);
        if (spv.data) {
            ShaderId id = shader_load_code(g, spv, stage);
            free((void *)spv.data);
            if (id) return id;
        }
        // A missing or rejected shader used to leave the game black; the player
        // now gets the reason and a Retry that reloads it.
        AndroidApp *app = native ? (AndroidApp *)native->userData : NULL;
        char what[160];
        snprintf(what, sizeof what, "%s: %s", rel_path ? rel_path : "shader",
                 spv.data ? gpu_error(g) : "file is missing from the app package");
        APP_DERR("shader failed: %s", what);
        if (!app || !app->native || !app_fallback(app,
                spv.data ? "SHADER LOAD FAILED" : "SHADER FILE MISSING", what))
            return 0;
    }
}

bool app_data_path(struct android_app *native, const char *file, char *out, size_t out_cap) {
    if (!native || !native->activity || !native->activity->internalDataPath || !file || !out || !out_cap)
        return false;
    int n = snprintf(out, out_cap, "%s/%s", native->activity->internalDataPath, file);
    return n > 0 && (size_t)n < out_cap;
}

static bool jni_clear_exc(JNIEnv *env) {
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        return true;
    }
    return false;
}

bool app_device_info(struct android_app *native, AppDeviceInfo *out) {
    if (!out) return false;
    memset(out, 0, sizeof *out);
    out->battery_pct = 255u;
    if (!native || !native->activity || !native->activity->vm || !native->activity->clazz)
        return false;

    JavaVM *vm = native->activity->vm;
    JNIEnv *env = NULL;
    bool attached = false;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) {
        if ((*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK || !env)
            return false;
        attached = true;
    }

    jobject ctx = native->activity->clazz;
    jclass cls_ctx = (*env)->GetObjectClass(env, ctx);
    if (!cls_ctx || jni_clear_exc(env)) goto done;

    /* --- Battery sticky intent --- */
    jclass cls_if = (*env)->FindClass(env, "android/content/IntentFilter");
    if (cls_if && !jni_clear_exc(env)) {
        jmethodID m_if_ctor = (*env)->GetMethodID(env, cls_if, "<init>", "(Ljava/lang/String;)V");
        jstring s_action = (*env)->NewStringUTF(env, "android.intent.action.BATTERY_CHANGED");
        jobject filter = (m_if_ctor && s_action) ? (*env)->NewObject(env, cls_if, m_if_ctor, s_action) : NULL;
        jmethodID m_reg = (*env)->GetMethodID(env, cls_ctx, "registerReceiver",
            "(Landroid/content/BroadcastReceiver;Landroid/content/IntentFilter;)Landroid/content/Intent;");
        if (filter && m_reg && !jni_clear_exc(env)) {
            jobject intent = (*env)->CallObjectMethod(env, ctx, m_reg, NULL, filter);
            if (intent && !jni_clear_exc(env)) {
                jclass cls_intent = (*env)->GetObjectClass(env, intent);
                jmethodID m_int = cls_intent ? (*env)->GetMethodID(env, cls_intent, "getIntExtra", "(Ljava/lang/String;I)I") : NULL;
                if (m_int && !jni_clear_exc(env)) {
                    jstring k_lvl = (*env)->NewStringUTF(env, "level");
                    jstring k_scl = (*env)->NewStringUTF(env, "scale");
                    jstring k_sts = (*env)->NewStringUTF(env, "status");
                    jstring k_hlt = (*env)->NewStringUTF(env, "health");
                    jstring k_tmp = (*env)->NewStringUTF(env, "temperature");
                    jint lvl = (*env)->CallIntMethod(env, intent, m_int, k_lvl, -1);
                    jint scl = (*env)->CallIntMethod(env, intent, m_int, k_scl, -1);
                    jint sts = (*env)->CallIntMethod(env, intent, m_int, k_sts, -1);
                    jint hlt = (*env)->CallIntMethod(env, intent, m_int, k_hlt, -1);
                    jint tmp = (*env)->CallIntMethod(env, intent, m_int, k_tmp, 0);
                    if (!jni_clear_exc(env)) {
                        if (lvl >= 0 && scl > 0) {
                            int pct = (lvl * 100) / scl;
                            out->battery_pct = (uint8_t)(pct < 0 ? 0 : (pct > 100 ? 100 : pct));
                        }
                        if (sts == 2 /* CHARGING */ || sts == 5 /* FULL */)
                            out->flags |= (1u << 1);
                        switch (hlt) {
                            case 2: out->battery_health = 1u; break; /* GOOD */
                            case 3: out->battery_health = 2u; break; /* OVERHEAT */
                            case 4: out->battery_health = 3u; break; /* DEAD */
                            case 5: out->battery_health = 4u; break; /* OVER_VOLTAGE */
                            case 7: out->battery_health = 5u; break; /* COLD */
                            default: out->battery_health = 0u; break;
                        }
                        if (tmp > -1000 && tmp < 2000) out->temp_deci_c = (int16_t)tmp;
                        out->flags |= (1u << 0);
                    }
                    if (k_lvl) (*env)->DeleteLocalRef(env, k_lvl);
                    if (k_scl) (*env)->DeleteLocalRef(env, k_scl);
                    if (k_sts) (*env)->DeleteLocalRef(env, k_sts);
                    if (k_hlt) (*env)->DeleteLocalRef(env, k_hlt);
                    if (k_tmp) (*env)->DeleteLocalRef(env, k_tmp);
                }
                if (cls_intent) (*env)->DeleteLocalRef(env, cls_intent);
                (*env)->DeleteLocalRef(env, intent);
            }
        }
        if (filter) (*env)->DeleteLocalRef(env, filter);
        if (s_action) (*env)->DeleteLocalRef(env, s_action);
        (*env)->DeleteLocalRef(env, cls_if);
    }

    /* --- PowerManager (low-power + API>=29 thermal status) --- */
    jmethodID m_svc = (*env)->GetMethodID(env, cls_ctx, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    if (m_svc && !jni_clear_exc(env)) {
        jstring s_pwr = (*env)->NewStringUTF(env, "power");
        jobject pm = s_pwr ? (*env)->CallObjectMethod(env, ctx, m_svc, s_pwr) : NULL;
        if (pm && !jni_clear_exc(env)) {
            jclass cls_pm = (*env)->GetObjectClass(env, pm);
            if (cls_pm && !jni_clear_exc(env)) {
                jmethodID m_save = (*env)->GetMethodID(env, cls_pm, "isPowerSaveMode", "()Z");
                if (m_save && !jni_clear_exc(env)) {
                    jboolean low = (*env)->CallBooleanMethod(env, pm, m_save);
                    if (!jni_clear_exc(env) && low) out->flags |= (1u << 2);
                }
                if (native->activity->sdkVersion >= 29) {
                    jmethodID m_th = (*env)->GetMethodID(env, cls_pm, "getCurrentThermalStatus", "()I");
                    if (m_th && !jni_clear_exc(env)) {
                        jint th = (*env)->CallIntMethod(env, pm, m_th);
                        if (!jni_clear_exc(env) && th >= 0) {
                            out->thermal_state = (uint8_t)(th > 4 ? 4 : th);
                        }
                    }
                }
                (*env)->DeleteLocalRef(env, cls_pm);
            }
            (*env)->DeleteLocalRef(env, pm);
        }
        if (s_pwr) (*env)->DeleteLocalRef(env, s_pwr);

        /* --- ActivityManager totalMem -> coarse perf tier --- */
        jstring s_act = (*env)->NewStringUTF(env, "activity");
        jobject am = s_act ? (*env)->CallObjectMethod(env, ctx, m_svc, s_act) : NULL;
        if (am && !jni_clear_exc(env)) {
            jclass cls_am = (*env)->GetObjectClass(env, am);
            jclass cls_mi = (*env)->FindClass(env, "android/app/ActivityManager$MemoryInfo");
            if (cls_am && cls_mi && !jni_clear_exc(env)) {
                jmethodID m_mi_ctor = (*env)->GetMethodID(env, cls_mi, "<init>", "()V");
                jmethodID m_get_mi = (*env)->GetMethodID(env, cls_am, "getMemoryInfo",
                    "(Landroid/app/ActivityManager$MemoryInfo;)V");
                jfieldID f_tot = (*env)->GetFieldID(env, cls_mi, "totalMem", "J");
                jobject mi = m_mi_ctor ? (*env)->NewObject(env, cls_mi, m_mi_ctor) : NULL;
                if (mi && m_get_mi && f_tot && !jni_clear_exc(env)) {
                    (*env)->CallVoidMethod(env, am, m_get_mi, mi);
                    jlong total = (*env)->GetLongField(env, mi, f_tot);
                    if (!jni_clear_exc(env) && total > 0) {
                        uint64_t mb = (uint64_t)total / (1024u * 1024u);
                        uint64_t div64 = mb / 64u;
                        out->ram_mb_div64 = (uint16_t)(div64 > 65535u ? 65535u : div64);
                        out->perf_tier = (mb >= 6000u) ? 3u : ((mb >= 3500u) ? 2u : 1u);
                        out->flags |= (1u << 0);
                    }
                }
                if (mi) (*env)->DeleteLocalRef(env, mi);
            }
            if (cls_mi) (*env)->DeleteLocalRef(env, cls_mi);
            if (cls_am) (*env)->DeleteLocalRef(env, cls_am);
            (*env)->DeleteLocalRef(env, am);
        }
        if (s_act) (*env)->DeleteLocalRef(env, s_act);
    }

    (*env)->DeleteLocalRef(env, cls_ctx);
done:
    if (attached) (*vm)->DetachCurrentThread(vm);
    return (out->flags & (1u << 0)) != 0u;
}

#endif // __ANDROID__
