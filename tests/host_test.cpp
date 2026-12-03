// Headless host test: runs the real design model and UI code against real Dear ImGui, without a renderer.
//   host_test              run everything
//   host_test --emit DIR   only write the export fixture used by export_check
#include "design.h"
#include "ui.h"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

static int g_failures = 0;
static int g_checks   = 0;
#define CHECK(cond)                                                               \
    do {                                                                          \
        ++g_checks;                                                               \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);  \
            ++g_failures;                                                         \
        }                                                                         \
    } while (0)

// ---------------------------------------------------------------------------
// fixtures
// ---------------------------------------------------------------------------

static design::Theme MakeCheckTheme()
{
    design::Theme t;
    design::ApplyPreset(t, design::Preset::Dark);
    t.name        = "Check";
    t.refFontSize = 15.5f;
    t.style.WindowRounding   = 7.25f;
    t.style.FramePadding     = ImVec2(9.5f, 6.125f);
    t.style.Alpha            = 0.9f;
    t.style.ScrollbarSize    = 17.0f;
    t.style.Colors[ImGuiCol_Button]   = ImVec4(0.123f, 0.456f, 0.789f, 0.333f);
    t.style.Colors[ImGuiCol_WindowBg] = ImVec4(0.0f, 0.0f, 0.0f, 1.0f);
    t.style.Colors[ImGuiCol_Text]     = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    return t;
}

static bool WriteText(const std::string& path, const std::string& text)
{
    std::ofstream f(path, std::ios::binary);
    f << text;
    return f.good();
}

static int Emit(const std::string& dir)
{
    const design::Theme t = MakeCheckTheme();
    const bool a = WriteText(dir + "/ApplyTheme_Check.h", design::ExportCpp(t));
    const bool b = WriteText(dir + "/expected.imtheme", design::Serialize(t));
    return (a && b) ? 0 : 1;
}

// ---------------------------------------------------------------------------
// design model tests
// ---------------------------------------------------------------------------

static void TestRoundTrip()
{
    const design::Preset presets[3] = {design::Preset::Dark, design::Preset::Light, design::Preset::Classic};
    for (design::Preset p : presets) {
        design::Theme t;
        design::ApplyPreset(t, p);
        t.refFontSize = 14.5f;
        const std::string text = design::Serialize(t);
        design::Theme back;
        const design::ParseResult r = design::Parse(text, back);
        CHECK(r.ok);
        CHECK(r.clamped == 0);  // every preset value must sit inside the editor's slider ranges
        CHECK(r.unknown == 0);
        CHECK(r.bad == 0);
        CHECK(design::Equal(t, back));
        CHECK(design::Serialize(back) == text);  // stable
    }
    const design::Theme c = MakeCheckTheme();
    design::Theme back;
    CHECK(design::Parse(design::Serialize(c), back).ok);
    CHECK(design::Equal(c, back));
    CHECK(back.name == "Check");
}

static void TestParseRejects()
{
    design::Theme t;
    CHECK(!design::Parse("", t).ok);
    CHECK(!design::Parse("hello\n", t).ok);
    CHECK(!design::Parse("imtheme 99\n", t).ok);  // newer format
    CHECK(!design::Parse("imtheme 0\n", t).ok);
    CHECK(!design::Parse("imtheme 1.5\n", t).ok);
    CHECK(!design::Parse(std::string(design::kMaxFileBytes + 1, 'x'), t).ok);

    // header only is a valid (empty) theme
    CHECK(design::Parse("imtheme 1\n", t).ok);

    // malformed / hostile lines are skipped and counted, never applied
    const design::ParseResult r = design::Parse(
        "imtheme 1\n"
        "var WindowRounding nan\n"
        "var WindowRounding inf\n"
        "var WindowRounding 1e999\n"
        "var WindowRounding abc\n"
        "var WindowRounding 3 4\n"          // wrong component count
        "var NoSuchVar 1\n"
        "color Text 1 1 1\n"                // too few components
        "color NoSuchColor 1 1 1 1\n"
        "color Text 0x10 0 0 1\n"           // hex not accepted
        "bogus line here\n"
        "var WindowRounding 9999\n"         // clamped
        "color Button 2 -1 0.5 7\n",        // clamped
        t);
    CHECK(r.ok);
    CHECK(r.bad >= 5);
    CHECK(r.unknown >= 3);
    CHECK(r.clamped >= 5);
    CHECK(std::isfinite(t.style.WindowRounding) && t.style.WindowRounding <= 24.0f);
    const ImVec4 b = t.style.Colors[ImGuiCol_Button];
    CHECK(b.x == 1.0f && b.y == 0.0f && b.z == 0.5f && b.w == 1.0f);

    // a rejected parse must not touch the output
    design::Theme keep = MakeCheckTheme();
    design::Theme before = keep;
    CHECK(!design::Parse("nope", keep).ok);
    CHECK(design::Equal(keep, before));

    // line limits
    std::string many = "imtheme 1\n";
    for (int i = 0; i < design::kMaxLines + 5; ++i) many += "# c\n";
    CHECK(!design::Parse(many, t).ok);
    std::string longLine = "imtheme 1\nvar WindowRounding " + std::string(400, '1') + "\n";
    const design::ParseResult lr = design::Parse(longLine, t);
    CHECK(lr.ok && lr.bad == 1);
}

static void TestParseFuzz()
{
    std::mt19937 rng(42);
    const std::string seed = design::Serialize(MakeCheckTheme());
    int okCount = 0;
    for (int iter = 0; iter < 6000; ++iter) {
        std::string s = seed;
        const int edits = 1 + (int)(rng() % 12);
        for (int e = 0; e < edits; ++e) {
            if (s.empty()) break;
            const size_t pos = rng() % s.size();
            switch (rng() % 5) {
            case 0: s[pos] = (char)(rng() & 0xFF); break;
            case 1: s.erase(pos, 1 + rng() % 8); break;
            case 2: s.insert(pos, 1, "0123456789.-+eEnaif \t#"[rng() % 22]); break;
            case 3: s.resize(pos); break;
            default: s.insert(pos, "\nvar WindowRounding 1e38\n"); break;
            }
        }
        design::Theme t;
        const design::ParseResult r = design::Parse(s, t);
        if (!r.ok) continue;
        ++okCount;
        int n = 0;
        const design::VarDesc* vars = design::Vars(&n);
        for (int i = 0; i < n; ++i) {
            const float* p = design::VarPtr(t.style, vars[i]);
            for (int c = 0; c < design::VarComponents(vars[i]); ++c)
                CHECK(std::isfinite(p[c]) && p[c] >= vars[i].minV && p[c] <= vars[i].maxV);
        }
        for (int i = 0; i < ImGuiCol_COUNT; ++i) {
            const ImVec4& c = t.style.Colors[i];
            CHECK(c.x >= 0 && c.x <= 1 && c.y >= 0 && c.y <= 1 && c.z >= 0 && c.z <= 1 && c.w >= 0 && c.w <= 1);
        }
        CHECK(t.refFontSize >= design::kMinRefFont && t.refFontSize <= design::kMaxRefFont);
        CHECK(design::SanitizeName(t.name) == t.name);
    }
    CHECK(okCount > 1000);  // the fuzzer must actually reach the success path
}

static void TestNames()
{
    CHECK(design::SanitizeName("") == "Theme");
    CHECK(design::SanitizeName("9lives") == "T9lives");
    CHECK(design::SanitizeName("a b/c.d") == "a_b_c_d");
    CHECK(design::SanitizeName("../../etc/passwd") == "T______etc_passwd");
    CHECK(design::SanitizeName(std::string(100, 'a')).size() == (size_t)design::kMaxNameLen);
    CHECK(design::SanitizeName(std::string(40, '9')).size() <= (size_t)design::kMaxNameLen);
    const std::string once = design::SanitizeName("x y!");
    CHECK(design::SanitizeName(once) == once);  // idempotent
}

static void TestExport()
{
    const design::Theme t = MakeCheckTheme();
    const std::string cpp = design::ExportCpp(t);
    CHECK(cpp.find("inline void ApplyTheme_Check(ImGuiStyle* dst = nullptr)") != std::string::npos);
    CHECK(cpp.find("style.WindowRounding = 7.25f;") != std::string::npos);
    CHECK(cpp.find("style.FramePadding = ImVec2(9.5f, 6.125f);") != std::string::npos);
    CHECK(cpp.find("style.ScrollbarSize = 17.0f;") != std::string::npos);  // integral floats keep a decimal point
    CHECK(cpp.find("#if IMGUI_VERSION_NUM >= 19090") != std::string::npos);
    CHECK(cpp.find("c[ImGuiCol_TabActive]") != std::string::npos);        // pre-1.90.9 fallback
    CHECK(cpp.find("#ifdef IMGUI_HAS_DOCK") != std::string::npos);
    CHECK(cpp.find("c[ImGuiCol_Text] = ") != std::string::npos);

    // balanced preprocessor conditionals
    int open = 0, close = 0;
    size_t pos = 0;
    while ((pos = cpp.find("\n#if", pos)) != std::string::npos) { ++open; pos += 4; }
    pos = 0;
    while ((pos = cpp.find("\n#endif", pos)) != std::string::npos) { ++close; pos += 6; }
    CHECK(open == close && open > 5);

    // every color of this build is mentioned, either directly or via its version-guarded alias
    for (int i = 0; i < ImGuiCol_COUNT; ++i)
        CHECK(cpp.find(std::string("c[ImGuiCol_") + design::ColorName(i) + "]") != std::string::npos);
}

static void TestPalette()
{
    design::Theme t;
    design::ApplyPreset(t, design::Preset::Dark);
    design::Palette p;
    p.bg     = ImVec4(0.1f, 0.0f, 0.2f, 1.0f);
    p.accent = ImVec4(1.0f, 0.5f, 0.0f, 1.0f);
    p.text   = ImVec4(0.9f, 0.9f, 0.9f, 1.0f);
    const float roundingBefore = t.style.WindowRounding;
    design::ApplyPalette(t, p);
    CHECK(t.style.WindowRounding == roundingBefore);  // metrics untouched
    const ImVec4 txt = t.style.Colors[ImGuiCol_Text];
    CHECK(txt.x == 0.9f && txt.w == 1.0f);
    const ImVec4 hov = t.style.Colors[ImGuiCol_ButtonHovered];
    CHECK(hov.x == 1.0f && hov.y == 0.5f);
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        const ImVec4& c = t.style.Colors[i];
        CHECK(std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z) && std::isfinite(c.w));
        CHECK(c.x >= 0 && c.x <= 1 && c.w >= 0 && c.w <= 1);
    }
    // hostile palette input (NaN / out of range) is sanitised
    p.bg = ImVec4(NAN, 5.0f, -3.0f, 1.0f);
    design::ApplyPalette(t, p);
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        const ImVec4& c = t.style.Colors[i];
        CHECK(c.x >= 0 && c.x <= 1 && c.y >= 0 && c.y <= 1 && c.z >= 0 && c.z <= 1);
    }
}

static std::string MakeTempDir()
{
    char tmpl[] = "/tmp/previewer_test_XXXXXX";
    const char* d = mkdtemp(tmpl);
    return d ? std::string(d) : std::string();
}

static void TestFiles()
{
    const std::string dir = MakeTempDir();
    CHECK(!dir.empty());
    std::string err;
    CHECK(design::EnsureDir(dir + "/a/b/c", &err));
    CHECK(design::EnsureDir(dir + "/a/b/c", &err));  // idempotent
    CHECK(!design::EnsureDir("", &err));

    const std::string path = dir + "/a/f.txt";
    CHECK(design::WriteFileAtomic(path, "hello", &err));
    std::string got;
    CHECK(design::ReadFileBounded(path, &got, &err) && got == "hello");
    CHECK(design::WriteFileAtomic(path, "", &err));
    CHECK(design::ReadFileBounded(path, &got, &err) && got.empty());
    CHECK(access((path + ".tmp").c_str(), F_OK) != 0);  // no stray temp file

    CHECK(design::WriteFileAtomic(dir + "/big.bin", std::string(design::kMaxFileBytes + 1, 'x'), &err));
    CHECK(!design::ReadFileBounded(dir + "/big.bin", &got, &err));
    CHECK(!design::ReadFileBounded(dir + "/missing", &got, &err));
    CHECK(!design::ReadFileBounded(dir + "/a", &got, &err));  // a directory
    CHECK(!design::WriteFileAtomic(dir + "/nodir/x", "x", &err));

    const std::string tdir = dir + "/themes";
    CHECK(design::EnsureDir(tdir, &err));
    CHECK(design::WriteFileAtomic(design::ThemePath(tdir, "Zed"), "imtheme 1\n", &err));
    CHECK(design::WriteFileAtomic(design::ThemePath(tdir, "Alpha"), "imtheme 1\n", &err));
    WriteText(tdir + "/bad name.imtheme", "x");  // not something this app could have written
    WriteText(tdir + "/readme.txt", "x");
    WriteText(tdir + "/.imtheme", "x");
    const std::vector<std::string> names = design::ListThemeNames(tdir);
    CHECK(names.size() == 2 && names[0] == "Alpha" && names[1] == "Zed");
    CHECK(!design::DeleteTheme(tdir, "../x", &err));
    CHECK(design::DeleteTheme(tdir, "Zed", &err));
    CHECK(design::ListThemeNames(tdir).size() == 1);
    CHECK(!design::DeleteTheme(tdir, "Zed", &err));  // already gone
    CHECK(design::ListThemeNames("").empty());

    std::string cmd = "rm -rf '" + dir + "'";
    CHECK(std::system(cmd.c_str()) == 0);
}

// ---------------------------------------------------------------------------
// UI harness
// ---------------------------------------------------------------------------

struct Harness {
    ImGuiContext* ctx = nullptr;
    ui::App*      app = nullptr;
    int           frames = 0;

    void Create(const ui::Platform& p, float w, float h)
    {
        ctx = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        io.Fonts->AddFontDefaultVector();
        io.DisplaySize = ImVec2(w, h);
        app = new ui::App(p);
    }
    void Destroy()
    {
        delete app;
        app = nullptr;
        ImGui::DestroyContext(ctx);
        ctx = nullptr;
    }
    void Frame()
    {
        ImGuiIO& io = ImGui::GetIO();
        io.DeltaTime = 1.0f / 60.0f;
        app->BeforeNewFrame();
        ImGui::NewFrame();
        app->Frame();
        ImGui::Render();
        // what a real renderer backend must do with texture requests (docs/BACKENDS.md)
        if (ImVector<ImTextureData*>* texs = ImGui::GetDrawData()->Textures) {
            for (ImTextureData* tex : *texs) {
                if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates) {
                    tex->SetTexID((ImTextureID)1);
                    tex->SetStatus(ImTextureStatus_OK);
                } else if (tex->Status == ImTextureStatus_WantDestroy && tex->UnusedFrames > 0) {
                    tex->SetTexID(ImTextureID_Invalid);
                    tex->SetStatus(ImTextureStatus_Destroyed);
                }
            }
        }
        ++frames;
        // invariants that must hold after every frame
        const ui::PreviewProbe& pr = app->probe();
        if (std::fabs(pr.chromeFontBefore - pr.chromeFontAfter) > 0.001f) {
            std::fprintf(stderr, "chrome font size changed during frame: %f -> %f\n", (double)pr.chromeFontBefore, (double)pr.chromeFontAfter);
            ++g_failures;
        }
        ++g_checks;
    }
    void Frames(int n) { for (int i = 0; i < n; ++i) Frame(); }

    void Touch(float x, float y)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(x, y);
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frames(2);
        io.AddMouseButtonEvent(0, false);
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);  // what imgui_impl_android does on release
        Frames(2);
    }
    void Drag(float x0, float y0, float x1, float y1, int steps)
    {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(x0, y0);
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frame();
        for (int i = 1; i <= steps; ++i) {
            const float t = (float)i / (float)steps;
            io.AddMousePosEvent(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t);
            Frame();
        }
        io.AddMouseButtonEvent(0, false);
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        Frames(2);
    }
};

static ui::Platform MakePlatform(const std::string& dir, float dpi, std::string* clip, std::string* shared)
{
    ui::Platform p;
    p.dataDir     = dir;
    p.dpiScale    = dpi;
    p.setClipboard = [clip](const std::string& s) { if (clip) *clip = s; };
    p.getClipboard = [clip]() { return clip ? *clip : std::string(); };
    p.share        = [shared](const std::string& title, const std::string& text) { if (shared) *shared = title + "\n" + text; };
    return p;
}

static void TestUiBasics()
{
    const std::string dir = MakeTempDir();
    std::string clip, shared;
    Harness h;
    h.Create(MakePlatform(dir, 2.6f, &clip, &shared), 1080.0f, 2400.0f);
    h.Frames(5);

    const ui::PreviewProbe& pr = h.app->probe();
    CHECK(pr.valid);
    const float scale = 2.6f;  // dpi * previewZoom(1.0)
    CHECK(std::fabs(pr.fontSize - h.app->theme().refFontSize * scale) < 0.6f);
    CHECK(std::fabs(pr.windowBgAlpha - h.app->theme().style.Colors[ImGuiCol_WindowBg].w) < 1e-4f);

    // the live style outside the preview is the chrome style (square window corners), not the theme's
    CHECK(ImGui::GetStyle().WindowRounding == 0.0f);

    // theme edits show up in the preview scope, scaled by dpi * zoom and truncated like ScaleAllSizes
    h.app->mutableTheme().style.WindowRounding = 10.0f;
    h.app->mutableTheme().style.FramePadding.y = 7.0f;
    h.app->mutableTheme().refFontSize = 20.0f;
    h.app->Commit();
    h.Frames(3);
    CHECK(std::fabs(pr.windowRounding - std::trunc(10.0f * scale)) < 0.01f);
    CHECK(std::fabs(pr.framePaddingY - std::trunc(7.0f * scale)) < 0.01f);
    CHECK(std::fabs(pr.fontSize - 20.0f * scale) < 0.6f);
    CHECK(ImGui::GetStyle().WindowRounding == 0.0f);  // restored

    // a density change (display-size setting) rescales the preview on the next frame
    h.app->SetDpiScale(3.0f);
    h.Frames(3);
    CHECK(std::fabs(pr.fontSize - 20.0f * 3.0f) < 0.6f);
    h.app->SetDpiScale(NAN);  // hostile input must not poison the scale
    h.Frames(3);
    CHECK(std::isfinite(pr.fontSize) && pr.fontSize > 1.0f);

    // undo / redo
    CHECK(h.app->undoDepth() == 1);
    CHECK(h.app->Undo());
    CHECK(h.app->theme().style.WindowRounding != 10.0f);
    CHECK(h.app->redoDepth() == 1);
    CHECK(h.app->Redo());
    CHECK(h.app->theme().style.WindowRounding == 10.0f);
    CHECK(!h.app->Redo());
    // undo keeps the typed name
    h.app->mutableTheme().name = "Renamed";
    CHECK(h.app->Undo());
    CHECK(h.app->theme().name == "Renamed");

    // palette is a single undo step
    const size_t depth = h.app->undoDepth();
    design::Palette pal;
    h.app->ApplyPaletteAsEdit(pal);
    CHECK(h.app->undoDepth() == depth + 1);

    // presets replace metrics and colors, and are undoable
    const design::Theme beforePreset = h.app->theme();
    h.app->NewFromPreset(design::Preset::Light);
    CHECK(!design::Equal(h.app->theme(), beforePreset));
    CHECK(design::Equal(h.app->theme(), h.app->base()));
    CHECK(h.app->Undo());
    CHECK(design::Equal(h.app->theme(), beforePreset));

    // save / load
    h.app->mutableTheme().name = "Saved One";
    h.app->mutableTheme().style.FrameRounding = 11.0f;
    CHECK(h.app->SaveCurrent());
    CHECK(h.app->theme().name == "Saved_One");
    CHECK(access((h.app->themesDir() + "/Saved_One.imtheme").c_str(), F_OK) == 0);
    h.app->mutableTheme().style.FrameRounding = 2.0f;
    h.app->Commit();
    CHECK(h.app->LoadNamed("Saved_One"));
    CHECK(h.app->theme().style.FrameRounding == 11.0f);
    CHECK(!h.app->LoadNamed("DoesNotExist"));
    CHECK(h.app->theme().style.FrameRounding == 11.0f);  // a failed load changes nothing

    // import: garbage is rejected, a real theme is accepted
    const design::Theme keep = h.app->theme();
    CHECK(!h.app->ImportText("this is not a theme"));
    CHECK(design::Equal(h.app->theme(), keep));
    CHECK(h.app->ImportText(design::Serialize(MakeCheckTheme())));
    CHECK(h.app->theme().name == "Check");
    CHECK(h.app->theme().style.WindowRounding == 7.25f);

    // export text is cached and tracks the theme
    const std::string e1 = h.app->ExportText();
    CHECK(e1.find("ApplyTheme_Check") != std::string::npos);
    h.app->mutableTheme().style.WindowRounding = 3.0f;
    CHECK(h.app->ExportText().find("style.WindowRounding = 3.0f;") != std::string::npos);

    // session persists across App instances (what happens when the window is destroyed / app restarts)
    h.app->SaveSession();
    const design::Theme working = h.app->theme();
    h.Destroy();
    Harness h2;
    h2.Create(MakePlatform(dir, 2.6f, &clip, &shared), 1080.0f, 2400.0f);
    CHECK(design::Equal(h2.app->theme(), working));
    CHECK(h2.app->theme().name == working.name);
    h2.Frames(3);
    h2.Destroy();

    CHECK(std::system(("rm -rf '" + dir + "'").c_str()) == 0);
}

static void TestUiNoStorage()
{
    // empty data dir: everything still works, persistence is simply off
    Harness h;
    ui::Platform p;
    p.dpiScale = 1.0f;
    h.Create(p, 360.0f, 640.0f);
    h.Frames(5);
    CHECK(h.app->probe().valid);
    h.app->SaveSession();
    CHECK(!h.app->SaveCurrent());  // no storage: reports failure rather than crashing
    h.Destroy();
}

static void TestUiScrollGesture()
{
    const std::string dir = MakeTempDir();
    Harness h;
    h.Create(MakePlatform(dir, 2.6f, nullptr, nullptr), 1080.0f, 2400.0f);
    h.app->SelectTab(0);
    h.Frames(6);
    CHECK(h.app->probe().editorScrollY == 0.0f);

    // drag up inside the free strip at the right of the colors list
    h.Drag(1080.0f * 0.88f, 2300.0f, 1080.0f * 0.88f, 1700.0f, 12);
    const float afterDrag = h.app->probe().editorScrollY;
    CHECK(afterDrag > 300.0f);
    h.Frames(10);  // fling keeps going after release
    CHECK(h.app->probe().editorScrollY >= afterDrag);
    h.Frames(240);  // and eventually settles
    const float settled = h.app->probe().editorScrollY;
    h.Frames(10);
    CHECK(h.app->probe().editorScrollY == settled);

    // drag back down
    h.Drag(1080.0f * 0.88f, 1700.0f, 1080.0f * 0.88f, 2300.0f, 12);
    CHECK(h.app->probe().editorScrollY < settled);

    // a tap (no movement) must not scroll
    h.Frames(240);
    const float rest = h.app->probe().editorScrollY;
    h.Touch(1080.0f * 0.88f, 2000.0f);
    CHECK(h.app->probe().editorScrollY == rest);

    // tapping a color row selects it
    h.Frames(2);
    h.Destroy();
    CHECK(std::system(("rm -rf '" + dir + "'").c_str()) == 0);
}

// Random touches, drags, text and layout changes across every screen and both orientations.
// ImGui's own asserts (Begin/End mismatch, ID conflicts, stack errors) abort the process, which fails the test.
static void TestUiFuzz()
{
    const std::string dir = MakeTempDir();
    Harness h;
    h.Create(MakePlatform(dir, 2.6f, nullptr, nullptr), 1080.0f, 2400.0f);
    std::mt19937 rng(1234);
    auto U = [&](float lo, float hi) { return lo + (hi - lo) * (float)(rng() % 10001) / 10000.0f; };

    struct Size { float w, h, dpi; };
    const Size sizes[] = {{1080, 2400, 2.6f}, {2400, 1080, 2.6f}, {720, 1280, 2.0f}, {360, 640, 1.0f}, {1600, 2560, 3.5f}};
    int sizeIdx = 0;

    for (int iter = 0; iter < 2600; ++iter) {
        ImGuiIO& io = ImGui::GetIO();
        if (iter % 90 == 0) {
            const Size& s = sizes[sizeIdx++ % 5];
            io.DisplaySize = ImVec2(s.w, s.h);
            h.app->SetLayout((ui::Layout)(rng() % 3));
            h.app->SelectTab((int)(rng() % 4));
            h.app->SelectPreviewPage((int)(rng() % 2));
        }
        const ImVec2 d = io.DisplaySize;
        switch (rng() % 8) {
        case 0: case 1: case 2: h.Touch(U(0, d.x), U(0, d.y)); break;
        case 3: case 4: h.Drag(U(0, d.x), U(0, d.y), U(0, d.x), U(0, d.y), 4 + (int)(rng() % 10)); break;
        case 5:
            io.AddInputCharacter((unsigned)('a' + rng() % 26));
            io.AddKeyEvent(ImGuiKey_Backspace, (rng() & 1) != 0);
            h.Frames(2);
            io.AddKeyEvent(ImGuiKey_Backspace, false);
            break;
        case 6:
            io.AddMouseWheelEvent(0.0f, U(-3, 3));
            h.Frames(2);
            break;
        default: h.Frames(2); break;
        }
    }
    h.Destroy();
    CHECK(std::system(("rm -rf '" + dir + "'").c_str()) == 0);
}

static void TestUiExtremeThemes()
{
    // hostile-but-valid themes (all values at their range limits) must not break the preview
    const std::string dir = MakeTempDir();
    Harness h;
    h.Create(MakePlatform(dir, 2.0f, nullptr, nullptr), 800.0f, 1280.0f);
    int n = 0;
    const design::VarDesc* vars = design::Vars(&n);
    for (int pass = 0; pass < 2; ++pass) {
        design::Theme t = h.app->theme();
        for (int i = 0; i < n; ++i) {
            float* p = design::VarPtr(t.style, vars[i]);
            for (int c = 0; c < design::VarComponents(vars[i]); ++c)
                p[c] = pass ? vars[i].maxV : vars[i].minV;
        }
        t.refFontSize = pass ? design::kMaxRefFont : design::kMinRefFont;
        for (int i = 0; i < ImGuiCol_COUNT; ++i)
            t.style.Colors[i] = pass ? ImVec4(1, 1, 1, 1) : ImVec4(0, 0, 0, 0);
        h.app->SetTheme(t, true);
        for (int page = 0; page < 2; ++page) {
            h.app->SelectPreviewPage(page);
            h.app->SetLayout(ui::Layout::Preview);
            h.Frames(4);
            CHECK(h.app->probe().valid);
            h.app->SetLayout(ui::Layout::Split);
            h.Frames(4);
        }
    }
    h.Destroy();
    CHECK(std::system(("rm -rf '" + dir + "'").c_str()) == 0);
}

int main(int argc, char** argv)
{
    if (argc == 3 && std::strcmp(argv[1], "--emit") == 0)
        return Emit(argv[2]);

    TestRoundTrip();
    TestParseRejects();
    TestParseFuzz();
    TestNames();
    TestExport();
    TestPalette();
    TestFiles();
    TestUiBasics();
    TestUiNoStorage();
    TestUiScrollGesture();
    TestUiExtremeThemes();
    TestUiFuzz();

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
