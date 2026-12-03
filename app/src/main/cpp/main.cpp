// main.cpp - Android entry point: EGL/GLES3 setup, Dear ImGui backends, JNI bridge to MainActivity.
//
// The structure (EGL setup, event loop, soft keyboard and unicode polling) follows imgui's own
// examples/example_android_opengl3/main.cpp from the same Dear ImGui version that is vendored in third_party/imgui.
// Differences: the ui::App outlives the window (so the working theme survives the surface being destroyed when the
// app goes to the background), JNI is attached once instead of per call, and clipboard/share go through the activity.
#include "ui.h"

#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_impl_opengl3.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/configuration.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include <algorithm>
#include <memory>
#include <string>

namespace {

constexpr char kTag[] = "ImGuiPreviewer";
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, kTag, __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, kTag, __VA_ARGS__)

EGLDisplay          g_EglDisplay  = EGL_NO_DISPLAY;
EGLSurface          g_EglSurface  = EGL_NO_SURFACE;
EGLContext          g_EglContext  = EGL_NO_CONTEXT;
struct android_app* g_App         = nullptr;
bool                g_Initialized = false;
bool                g_WantTextLast = false;
std::unique_ptr<ui::App> g_Ui;

// ---------------------------------------------------------------------------
// JNI bridge to MainActivity.java. The native thread is attached once and stays attached.
// ---------------------------------------------------------------------------
struct Bridge {
    JavaVM*   vm       = nullptr;
    JNIEnv*   env      = nullptr;
    jobject   activity = nullptr;  // ANativeActivity::clazz (a global reference to the activity instance)
    jmethodID showSoftInput = nullptr, hideSoftInput = nullptr, pollUnicodeChar = nullptr;
    jmethodID setClipboardText = nullptr, getClipboardText = nullptr, shareText = nullptr;
    bool      attached = false;
    bool      ok       = false;

    void ClearException()
    {
        if (env && env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
        }
    }

    bool Attach(ANativeActivity* a)
    {
        vm       = a->vm;
        activity = a->clazz;
        const jint r = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
        if (r == JNI_EDETACHED) {
            if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
                env = nullptr;
                return false;
            }
            attached = true;
        } else if (r != JNI_OK || env == nullptr) {
            return false;
        }
        jclass cls = env->GetObjectClass(activity);
        if (cls == nullptr)
            return false;
        showSoftInput    = env->GetMethodID(cls, "showSoftInput", "()V");
        hideSoftInput    = env->GetMethodID(cls, "hideSoftInput", "()V");
        pollUnicodeChar  = env->GetMethodID(cls, "pollUnicodeChar", "()I");
        setClipboardText = env->GetMethodID(cls, "setClipboardText", "(Ljava/lang/String;)V");
        getClipboardText = env->GetMethodID(cls, "getClipboardText", "()Ljava/lang/String;");
        shareText        = env->GetMethodID(cls, "shareText", "(Ljava/lang/String;Ljava/lang/String;)V");
        env->DeleteLocalRef(cls);
        ClearException();  // GetMethodID leaves a pending NoSuchMethodError when a name is wrong
        ok = showSoftInput && hideSoftInput && pollUnicodeChar && setClipboardText && getClipboardText && shareText;
        if (!ok)
            LOGE("MainActivity is missing a method the native side needs");
        return ok;
    }

    void Detach()
    {
        if (attached && vm)
            vm->DetachCurrentThread();
        attached = false;
        ok       = false;
        env      = nullptr;
    }

    // NewStringUTF wants modified UTF-8. Everything this app sends is ASCII; anything else becomes '?'.
    jstring MakeString(const std::string& s)
    {
        std::string t = s;
        for (char& c : t)
            if (c == '\0' || (unsigned char)c >= 0x80)
                c = '?';
        return env->NewStringUTF(t.c_str());
    }

    void CallVoid(jmethodID m)
    {
        if (!ok) return;
        env->CallVoidMethod(activity, m);
        ClearException();
    }

    void PollChars(ImGuiIO& io)
    {
        if (!ok) return;
        for (int i = 0; i < 64; ++i) {  // bounded: never spin in a frame
            const jint c = env->CallIntMethod(activity, pollUnicodeChar);
            if (env->ExceptionCheck()) {
                ClearException();
                return;
            }
            if (c == 0)
                return;
            io.AddInputCharacter((unsigned int)c);
        }
    }

    void SetClipboard(const std::string& text)
    {
        if (!ok) return;
        jstring js = MakeString(text);
        if (!js) { ClearException(); return; }
        env->CallVoidMethod(activity, setClipboardText, js);
        env->DeleteLocalRef(js);
        ClearException();
    }

    std::string GetClipboard()
    {
        if (!ok) return std::string();
        jstring js = static_cast<jstring>(env->CallObjectMethod(activity, getClipboardText));
        if (env->ExceptionCheck()) { ClearException(); return std::string(); }
        if (!js) return std::string();
        std::string out;
        if (env->GetStringUTFLength(js) <= (1 << 20)) {  // ignore absurdly large clipboards
            const char* chars = env->GetStringUTFChars(js, nullptr);
            if (chars) {
                out = chars;
                env->ReleaseStringUTFChars(js, chars);
            }
        }
        env->DeleteLocalRef(js);
        return out;
    }

    void Share(const std::string& title, const std::string& text)
    {
        if (!ok) return;
        jstring jt = MakeString(title);
        jstring jb = MakeString(text);
        if (jt && jb)
            env->CallVoidMethod(activity, shareText, jt, jb);
        if (jt) env->DeleteLocalRef(jt);
        if (jb) env->DeleteLocalRef(jb);
        ClearException();
    }
};
Bridge g_Bridge;

float QueryDpiScale(struct android_app* app)
{
    const int32_t d = app->config ? AConfiguration_getDensity(app->config) : 0;
    if (d <= 0 || d == ACONFIGURATION_DENSITY_ANY || d == ACONFIGURATION_DENSITY_NONE)
        return 2.0f;  // unknown density: assume a typical phone
    return std::min(6.0f, std::max(0.75f, (float)d / 160.0f));
}

// ---------------------------------------------------------------------------
// EGL
// ---------------------------------------------------------------------------
void CleanupEgl()
{
    if (g_EglDisplay != EGL_NO_DISPLAY) {
        eglMakeCurrent(g_EglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g_EglContext != EGL_NO_CONTEXT)
            eglDestroyContext(g_EglDisplay, g_EglContext);
        if (g_EglSurface != EGL_NO_SURFACE)
            eglDestroySurface(g_EglDisplay, g_EglSurface);
        eglTerminate(g_EglDisplay);
    }
    g_EglDisplay = EGL_NO_DISPLAY;
    g_EglContext = EGL_NO_CONTEXT;
    g_EglSurface = EGL_NO_SURFACE;
}

bool InitEgl()
{
    g_EglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g_EglDisplay == EGL_NO_DISPLAY) {
        LOGE("eglGetDisplay(EGL_DEFAULT_DISPLAY) returned EGL_NO_DISPLAY");
        return false;
    }
    if (eglInitialize(g_EglDisplay, nullptr, nullptr) != EGL_TRUE) {
        LOGE("eglInitialize() failed");
        CleanupEgl();
        return false;
    }

    const EGLint attributes[] = {EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_RED_SIZE, 8, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_NONE};
    EGLConfig config = nullptr;
    EGLint    numConfigs = 0;
    if (eglChooseConfig(g_EglDisplay, attributes, &config, 1, &numConfigs) != EGL_TRUE || numConfigs < 1) {
        LOGE("eglChooseConfig() found no matching config");
        CleanupEgl();
        return false;
    }
    EGLint format = 0;
    eglGetConfigAttrib(g_EglDisplay, config, EGL_NATIVE_VISUAL_ID, &format);
    ANativeWindow_setBuffersGeometry(g_App->window, 0, 0, format);

    const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    g_EglContext = eglCreateContext(g_EglDisplay, config, EGL_NO_CONTEXT, contextAttributes);
    if (g_EglContext == EGL_NO_CONTEXT) {
        LOGE("eglCreateContext() failed (OpenGL ES 3 is required)");
        CleanupEgl();
        return false;
    }
    g_EglSurface = eglCreateWindowSurface(g_EglDisplay, config, g_App->window, nullptr);
    if (g_EglSurface == EGL_NO_SURFACE) {
        LOGE("eglCreateWindowSurface() failed");
        CleanupEgl();
        return false;
    }
    if (eglMakeCurrent(g_EglDisplay, g_EglSurface, g_EglSurface, g_EglContext) != EGL_TRUE) {
        LOGE("eglMakeCurrent() failed");
        CleanupEgl();
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// window lifecycle
// ---------------------------------------------------------------------------
void Init(struct android_app* app)
{
    if (g_Initialized)
        return;
    g_App = app;
    ANativeWindow_acquire(g_App->window);

    if (!InitEgl()) {
        ANativeWindow_release(g_App->window);
        ANativeActivity_finish(app->activity);  // nothing useful can run without GLES3
        return;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // the app persists its own state; no imgui.ini
    io.Fonts->AddFontDefaultVector();

    ImGui_ImplAndroid_Init(g_App->window);
    ImGui_ImplOpenGL3_Init("#version 300 es");

    if (g_Ui) {
        g_Ui->SetDpiScale(QueryDpiScale(app));
        g_Ui->InvalidateGraphics();  // the new context starts with default style
    }
    g_WantTextLast = false;
    g_Initialized  = true;
}

void Shutdown()
{
    if (!g_Initialized)
        return;
    if (g_Ui)
        g_Ui->SaveSession();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplAndroid_Shutdown();
    ImGui::DestroyContext();
    CleanupEgl();
    ANativeWindow_release(g_App->window);
    g_Initialized = false;
}

void MainLoopStep()
{
    if (!g_Initialized || g_EglDisplay == EGL_NO_DISPLAY || !g_Ui)
        return;
    ImGuiIO& io = ImGui::GetIO();

    g_Bridge.PollChars(io);
    if (io.WantTextInput && !g_WantTextLast)
        g_Bridge.CallVoid(g_Bridge.showSoftInput);
    else if (!io.WantTextInput && g_WantTextLast)
        g_Bridge.CallVoid(g_Bridge.hideSoftInput);
    g_WantTextLast = io.WantTextInput;

    g_Ui->BeforeNewFrame();
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplAndroid_NewFrame();
    ImGui::NewFrame();
    g_Ui->Frame();
    ImGui::Render();

    glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
    glClearColor(0.06f, 0.07f, 0.085f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (eglSwapBuffers(g_EglDisplay, g_EglSurface) != EGL_TRUE) {
        static bool logged = false;
        if (!logged) {
            LOGE("eglSwapBuffers() failed: 0x%x", (unsigned)eglGetError());
            logged = true;
        }
    }
}

void HandleAppCmd(struct android_app* app, int32_t cmd)
{
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        Init(app);
        break;
    case APP_CMD_TERM_WINDOW:
        Shutdown();
        break;
    case APP_CMD_PAUSE:
    case APP_CMD_STOP:
    case APP_CMD_SAVE_STATE:
        if (g_Ui)
            g_Ui->SaveSession();
        break;
    case APP_CMD_CONFIG_CHANGED:  // the glue has already refreshed app->config
        if (g_Ui)
            g_Ui->SetDpiScale(QueryDpiScale(app));
        break;
    default:
        break;
    }
}

int32_t HandleInputEvent(struct android_app*, AInputEvent* event)
{
    if (!g_Initialized)  // no ImGui context before INIT_WINDOW or after TERM_WINDOW
        return 0;
    return ImGui_ImplAndroid_HandleInputEvent(event);
}

}  // namespace

void android_main(struct android_app* app)
{
    app->onAppCmd     = HandleAppCmd;
    app->onInputEvent = HandleInputEvent;
    g_App             = app;

    if (!g_Bridge.Attach(app->activity))
        LOGE("JNI bridge unavailable: soft keyboard, clipboard and share will not work");

    ui::Platform p;
    p.dataDir      = app->activity->internalDataPath ? app->activity->internalDataPath : "";
    p.dpiScale     = QueryDpiScale(app);
    p.setClipboard = [](const std::string& s) { g_Bridge.SetClipboard(s); };
    p.getClipboard = []() { return g_Bridge.GetClipboard(); };
    p.share        = [](const std::string& title, const std::string& text) { g_Bridge.Share(title, text); };
    g_Ui           = std::make_unique<ui::App>(std::move(p));
    LOGI("started, dataDir=%s", g_Ui->themesDir().c_str());

    for (;;) {
        int                         events = 0;
        struct android_poll_source* source = nullptr;

        // Blocks while there is no window; otherwise polls without waiting and renders continuously.
        while (ALooper_pollOnce(g_Initialized ? 0 : -1, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
            if (source != nullptr)
                source->process(app, source);

            if (app->destroyRequested != 0) {
                Shutdown();  // no-op when TERM_WINDOW already did it
                if (g_Ui)
                    g_Ui->SaveSession();
                g_Ui.reset();
                g_Bridge.Detach();
                return;
            }
        }
        MainLoopStep();
    }
}
