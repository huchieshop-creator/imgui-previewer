#include "ui.h"

#include "imgui_internal.h"  // RenderTextClipped

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

namespace ui {

namespace {

constexpr size_t kMaxUndo = 100;
const ImVec4     kAccent(0.40f, 0.70f, 1.00f, 1.00f);

float ClampF(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo;  // also maps NaN to lo
    return v > hi ? hi : v;
}

ImU32 Rgb(float r, float g, float b, float a = 1.0f)
{
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a));
}

ImVec4 Hex(unsigned rgb)
{
    return ImVec4(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, 1.0f);
}

std::mt19937& Rng()
{
    static std::mt19937 rng{std::random_device{}()};
    return rng;
}

float Rand01() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(Rng()); }

double Now() { return ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0; }

int NameFilter(ImGuiInputTextCallbackData* d)
{
    const ImWchar c = d->EventChar;
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    return ok ? 0 : 1;  // 1 = discard the character
}

struct QuickPalette {
    const char* name;
    unsigned    bg, accent, text;
};
const QuickPalette kQuick[] = {
    {"Midnight", 0x0F1115, 0x4296FA, 0xE8EAF0},
    {"Ember",    0x17110F, 0xF2641E, 0xF4E9E1},
    {"Forest",   0x0E1511, 0x3DBE7A, 0xE3EFE7},
    {"Violet",   0x130F1A, 0x9A6BFF, 0xEDE7F8},
    {"Rose",     0x181014, 0xF2527F, 0xF6E7EC},
    {"Paper",    0xF4F1EA, 0x2F6FDE, 0x1D1F24},
};

// Swaps Dear ImGui's live style for a theme's style (scaled for the preview) and restores it on Release().
// Font-related fields stay under the chrome's control, except FontScaleDpi (the preview ignores the UI zoom).
struct StyleSwap {
    ImGuiStyle saved;
    bool       active = false;

    void Enter(const design::Theme& t, float dpi, float zoom, ImVec2 maxMinWindow)
    {
        ImGuiStyle& live = ImGui::GetStyle();
        saved = live;
        ImGuiStyle tmp = t.style;
        tmp.ScaleAllSizes(dpi * zoom);
        tmp.WindowMinSize.x = std::min(tmp.WindowMinSize.x, maxMinWindow.x);
        tmp.WindowMinSize.y = std::min(tmp.WindowMinSize.y, maxMinWindow.y);
        tmp.FontSizeBase            = live.FontSizeBase;
        tmp.FontScaleMain           = live.FontScaleMain;
        tmp.FontScaleDpi            = dpi;
        tmp._NextFrameFontSizeBase  = live._NextFrameFontSizeBase;
        live   = tmp;
        active = true;
    }
    void Release()
    {
        if (active)
            ImGui::GetStyle() = saved;
        active = false;
    }
    ~StyleSwap() { Release(); }
};

}  // namespace

// ---------------------------------------------------------------------------
// construction / persistence
// ---------------------------------------------------------------------------

App::App(Platform p) : platform_(std::move(p))
{
    dpi_ = ClampF(platform_.dpiScale, 0.75f, 6.0f);
    if (!platform_.dataDir.empty()) {
        themesDir_   = platform_.dataDir + "/themes";
        sessionPath_ = platform_.dataDir + "/session.imtheme";
        prefsPath_   = platform_.dataDir + "/prefs.txt";
        std::string err;
        design::EnsureDir(themesDir_, &err);
    }
    design::ApplyPreset(theme_, design::Preset::Dark);
    for (int i = 0; i < 48; ++i)
        g_.plot[i] = std::sin((float)i * 0.35f) * 0.8f;

    LoadSession();
    LoadPrefs();
    base_ = committed_ = theme_;
    SyncNameBuffer();
    RefreshSaved();
}

void App::SetDpiScale(float s)
{
    const float c = ClampF(s, 0.75f, 6.0f);
    if (c != dpi_) {
        dpi_         = c;
        chromeDirty_ = true;
    }
}

void App::SyncNameBuffer()
{
    std::snprintf(nameBuf_, sizeof(nameBuf_), "%s", theme_.name.c_str());
}

void App::LoadSession()
{
    if (sessionPath_.empty())
        return;
    std::string text, err;
    if (!design::ReadFileBounded(sessionPath_, &text, &err))
        return;
    design::Theme t;
    if (design::Parse(text, t).ok)
        theme_ = t;
}

void App::WriteSession()
{
    if (sessionPath_.empty())
        return;
    std::string err;
    design::WriteFileAtomic(sessionPath_, design::Serialize(theme_), &err);
}

void App::LoadPrefs()
{
    if (prefsPath_.empty())
        return;
    std::string text, err;
    if (!design::ReadFileBounded(prefsPath_, &text, &err))
        return;
    size_t pos = 0;
    int    lines = 0;
    while (pos < text.size() && lines++ < 64) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        const std::string line = text.substr(pos, e - pos);
        pos = e + 1;
        const size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        const std::string key = line.substr(0, sp);
        const char*       val = line.c_str() + sp + 1;
        if (key == "uiZoom")            uiZoom_ = uiZoomEdit_ = ClampF(std::strtof(val, nullptr), 0.8f, 1.8f);
        else if (key == "previewZoom")  previewZoom_ = ClampF(std::strtof(val, nullptr), 0.5f, 2.5f);
        else if (key == "backdrop")     backdrop_ = (int)ClampF((float)std::strtol(val, nullptr, 10), 0.0f, 3.0f);
        else if (key == "layout")       layout_ = (Layout)(int)ClampF((float)std::strtol(val, nullptr, 10), 0.0f, 2.0f);
    }
}

void App::SavePrefs()
{
    if (prefsPath_.empty())
        return;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "uiZoom %g\npreviewZoom %g\nbackdrop %d\nlayout %d\n", (double)uiZoom_, (double)previewZoom_,
                  backdrop_, (int)layout_);
    std::string err;
    design::WriteFileAtomic(prefsPath_, buf, &err);
}

void App::SaveSession()
{
    Commit();
    WriteSession();
    SavePrefs();
    sessionDirty_ = false;
    prefsDirty_   = false;
}

// ---------------------------------------------------------------------------
// theme state / undo
// ---------------------------------------------------------------------------

void App::PushUndo(const design::Theme& t)
{
    undo_.push_back(t);
    if (undo_.size() > kMaxUndo)
        undo_.erase(undo_.begin());
}

void App::Commit()
{
    if (design::Equal(theme_, committed_))
        return;
    PushUndo(committed_);
    redo_.clear();
    committed_    = theme_;
    sessionDirty_ = true;
    changedAt_    = Now();
}

void App::SetTheme(const design::Theme& t, bool resetBase)
{
    Commit();
    if (!design::Equal(t, theme_)) {
        PushUndo(theme_);
        redo_.clear();
    }
    theme_     = t;
    committed_ = t;
    if (resetBase)
        base_ = t;
    selColor_     = -1;
    sessionDirty_ = true;
    changedAt_    = Now();
    SyncNameBuffer();
}

void App::NewFromPreset(design::Preset p)
{
    design::Theme t = theme_;
    design::ApplyPreset(t, p);
    SetTheme(t, true);
}

bool App::Undo()
{
    Commit();
    if (undo_.empty())
        return false;
    redo_.push_back(theme_);
    design::Theme prev = undo_.back();
    undo_.pop_back();
    prev.name  = theme_.name;  // names are not part of the undo history
    theme_     = prev;
    committed_ = prev;
    sessionDirty_ = true;
    changedAt_    = Now();
    return true;
}

bool App::Redo()
{
    Commit();
    if (redo_.empty())
        return false;
    PushUndo(theme_);
    design::Theme next = redo_.back();
    redo_.pop_back();
    next.name  = theme_.name;
    theme_     = next;
    committed_ = next;
    sessionDirty_ = true;
    changedAt_    = Now();
    return true;
}

void App::ApplyPaletteAsEdit(const design::Palette& p)
{
    Commit();
    design::ApplyPalette(theme_, p);
    Commit();
}

void App::RefreshSaved()
{
    saved_ = design::ListThemeNames(themesDir_);
}

bool App::SaveCurrent()
{
    Commit();
    const std::string name = design::SanitizeName(theme_.name);  // the theme is the source of truth; nameBuf_ only mirrors it
    theme_.name = name;
    SyncNameBuffer();
    std::string err;
    if (!design::EnsureDir(themesDir_, &err) ||
        !design::WriteFileAtomic(design::ThemePath(themesDir_, name), design::Serialize(theme_), &err)) {
        Toast("Save failed: " + err);
        return false;
    }
    base_ = theme_;
    RefreshSaved();
    Toast("Saved " + name);
    return true;
}

bool App::LoadNamed(const std::string& name)
{
    std::string text, err;
    if (!design::ReadFileBounded(design::ThemePath(themesDir_, name), &text, &err)) {
        Toast("Load failed: " + err);
        return false;
    }
    design::Theme t;
    const design::ParseResult r = design::Parse(text, t);
    if (!r.ok) {
        Toast("Load failed: " + r.error);
        return false;
    }
    t.name = design::SanitizeName(name);
    SetTheme(t, true);
    Toast("Loaded " + t.name);
    return true;
}

bool App::ImportText(const std::string& text)
{
    design::Theme t;
    const design::ParseResult r = design::Parse(text, t);
    if (!r.ok) {
        Toast("Not a theme: " + r.error);
        return false;
    }
    SetTheme(t, true);
    std::string msg = "Imported " + t.name + " (" + std::to_string(r.applied) + " values";
    if (r.unknown) msg += ", " + std::to_string(r.unknown) + " unknown";
    if (r.clamped) msg += ", " + std::to_string(r.clamped) + " clamped";
    if (r.bad)     msg += ", " + std::to_string(r.bad) + " bad lines";
    Toast(msg + ")");
    return true;
}

const std::string& App::ExportText()
{
    if (!exportValid_ || exportFor_.name != theme_.name || !design::Equal(exportFor_, theme_)) {
        exportText_  = design::ExportCpp(theme_);
        exportFor_   = theme_;
        exportValid_ = true;
    }
    return exportText_;
}

void App::Toast(const std::string& msg)
{
    toast_      = msg;
    toastUntil_ = Now() + 2.6;
}

// ---------------------------------------------------------------------------
// chrome style / frame
// ---------------------------------------------------------------------------

void App::BeforeNewFrame()
{
    if (!chromeDirty_)
        return;
    BuildChromeStyle();
    chromeDirty_ = false;
}

void App::BuildChromeStyle()
{
    const float s = dpi_ * uiZoom_;
    ImGuiStyle st;
    ImGui::StyleColorsDark(&st);
    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg]            = ImVec4(0.085f, 0.095f, 0.115f, 1.0f);
    c[ImGuiCol_ChildBg]             = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg]             = ImVec4(0.12f, 0.135f, 0.16f, 0.98f);
    c[ImGuiCol_Border]              = ImVec4(1, 1, 1, 0.10f);
    c[ImGuiCol_FrameBg]             = ImVec4(0.15f, 0.17f, 0.20f, 1.0f);
    c[ImGuiCol_FrameBgHovered]      = ImVec4(0.19f, 0.22f, 0.27f, 1.0f);
    c[ImGuiCol_FrameBgActive]       = ImVec4(0.22f, 0.27f, 0.34f, 1.0f);
    c[ImGuiCol_Button]              = ImVec4(0.18f, 0.22f, 0.29f, 1.0f);
    c[ImGuiCol_ButtonHovered]       = ImVec4(0.24f, 0.30f, 0.40f, 1.0f);
    c[ImGuiCol_ButtonActive]        = ImVec4(0.26f, 0.52f, 0.96f, 1.0f);
    c[ImGuiCol_Header]              = ImVec4(0.26f, 0.52f, 0.96f, 0.35f);
    c[ImGuiCol_HeaderHovered]       = ImVec4(0.26f, 0.52f, 0.96f, 0.50f);
    c[ImGuiCol_HeaderActive]        = ImVec4(0.26f, 0.52f, 0.96f, 0.70f);
    c[ImGuiCol_SliderGrab]          = ImVec4(0.40f, 0.70f, 1.0f, 1.0f);
    c[ImGuiCol_SliderGrabActive]    = ImVec4(0.60f, 0.82f, 1.0f, 1.0f);
    c[ImGuiCol_CheckMark]           = ImVec4(0.40f, 0.70f, 1.0f, 1.0f);
    c[ImGuiCol_ScrollbarGrab]       = ImVec4(1, 1, 1, 0.25f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1, 1, 1, 0.35f);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(1, 1, 1, 0.50f);
    st.WindowPadding      = ImVec2(12, 10);
    st.WindowRounding     = 0.0f;
    st.WindowBorderSize   = 0.0f;
    st.PopupRounding      = 10.0f;
    st.FramePadding       = ImVec2(12, 10);
    st.FrameRounding      = 8.0f;
    st.ItemSpacing        = ImVec2(10, 10);
    st.ItemInnerSpacing   = ImVec2(8, 8);
    st.ScrollbarSize      = 18.0f;
    st.ScrollbarRounding  = 9.0f;
    st.GrabMinSize        = 26.0f;
    st.GrabRounding       = 8.0f;
    st.TabRounding        = 8.0f;
    st.SelectableTextAlign = ImVec2(0.0f, 0.5f);
    st.ScaleAllSizes(s);
    st.FontScaleDpi = s;
    ImGui::GetStyle() = st;
    ImGui::GetIO().MouseDragThreshold = 8.0f * s;
}

void App::TouchScroll(Scroller& sc)
{
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsMouseClicked(0)) {
        sc.pressedOnEmpty = ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered();
        sc.dragging       = false;
        sc.vel            = 0.0f;
    }
    if (sc.pressedOnEmpty) {
        if (ImGui::IsMouseDown(0)) {
            if (!sc.dragging && ImGui::IsMouseDragging(0))
                sc.dragging = true;
            if (sc.dragging) {
                const float dy = io.MouseDelta.y;
                ImGui::SetScrollY(ImGui::GetScrollY() - dy);
                sc.vel = sc.vel * 0.6f + dy * 0.4f;
            }
        } else {
            sc.pressedOnEmpty = false;
            if (!sc.dragging)
                sc.vel = 0.0f;
            sc.dragging = false;
        }
    } else if (std::fabs(sc.vel) > 0.5f) {  // fling after release
        const float y = ImGui::GetScrollY();
        ImGui::SetScrollY(y - sc.vel * (io.DeltaTime * 60.0f));
        sc.vel *= std::pow(0.93f, io.DeltaTime * 60.0f);
        if (y <= 0.0f || y >= ImGui::GetScrollMaxY())
            sc.vel = 0.0f;
    } else {
        sc.vel = 0.0f;
    }
}

void App::Frame()
{
    ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x;
    const float H = io.DisplaySize.y;
    if (!(W > 1.0f) || !(H > 1.0f))
        return;

    probe_.chromeFontBefore = ImGui::GetFontSize();
    probe_.valid            = false;

    const float barH = ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
    DrawTopBar(W, barH);

    const float rh = H - barH;
    if (rh > 1.0f) {
        const bool landscape = W > H * 1.1f;
        ImVec2 pp(0, barH), ps(W, rh), ep(0, barH), es(W, rh);
        if (layout_ == Layout::Split) {
            if (landscape) {
                ps.x = std::floor(W * 0.5f);
                ep.x = ps.x;
                es.x = W - ps.x;
            } else {
                ps.y = std::floor(rh * 0.42f);
                ep.y = barH + ps.y;
                es.y = rh - ps.y;
            }
        }
        if (layout_ != Layout::Editor)
            DrawPreview(pp, ps);
        if (layout_ != Layout::Preview)
            DrawEditor(ep, es);
    }
    DrawModals();
    DrawToast();

    // Settle edits into the undo history only when no widget is being dragged or typed into.
    const bool editing = ImGui::IsAnyItemActive() || ImGui::IsMouseDown(0);
    if (!editing)
        Commit();
    const double now = Now();
    if (sessionDirty_ && !editing && now - changedAt_ > 1.5) {
        WriteSession();
        sessionDirty_ = false;
    }
    if (prefsDirty_ && !editing) {
        SavePrefs();
        prefsDirty_ = false;
    }
    probe_.chromeFontAfter = ImGui::GetFontSize();
}

// ---------------------------------------------------------------------------
// top bar
// ---------------------------------------------------------------------------

void App::DrawTopBar(float w, float h)
{
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.06f, 0.07f, 0.085f, 1.0f));
    if (ImGui::Begin("##top", nullptr, flags)) {
        // tighter buttons here, so the theme name keeps some room even on a narrow portrait screen
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x * 0.55f, ImGui::GetStyle().FramePadding.y));
        const ImGuiStyle& st = ImGui::GetStyle();
        auto btnW = [&](const char* s) { return ImGui::CalcTextSize(s).x + st.FramePadding.x * 2.0f; };

        const bool canUndo = !undo_.empty() || !design::Equal(theme_, committed_);
        ImGui::BeginDisabled(!canUndo);
        if (ImGui::Button("Undo"))
            Undo();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(redo_.empty());
        if (ImGui::Button("Redo"))
            Redo();
        ImGui::EndDisabled();
        ImGui::SameLine();

        const char* names[3] = {"Split", "View", "Edit"};
        float rightW = 0.0f;
        for (int i = 0; i < 3; ++i)
            rightW += btnW(names[i]) + (i ? st.ItemSpacing.x : 0.0f);
        const float rightX = w - st.WindowPadding.x - rightW;

        // theme name, clipped to the space between the buttons
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 lo(p.x + st.ItemSpacing.x * 0.5f, p.y);
        const ImVec2 hi(ImGui::GetWindowPos().x + rightX - st.ItemSpacing.x, p.y + ImGui::GetFrameHeight());
        if (hi.x > lo.x) {
            const std::string label = theme_.name + (design::Equal(theme_, base_) ? "" : " *");
            ImGui::RenderTextClipped(lo, hi, label.c_str(), nullptr, nullptr, ImVec2(0.0f, 0.5f));
        }

        ImGui::SameLine(rightX);
        for (int i = 0; i < 3; ++i) {
            if (i)
                ImGui::SameLine();
            const bool on = (int)layout_ == i;
            if (on)
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.26f, 0.52f, 0.96f, 1.0f));
            if (ImGui::Button(names[i])) {
                layout_    = (Layout)i;
                prefsDirty_ = true;
            }
            if (on)
                ImGui::PopStyleColor();
        }
        ImGui::PopStyleVar();
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

// ---------------------------------------------------------------------------
// editor
// ---------------------------------------------------------------------------

void App::DrawEditor(ImVec2 pos, ImVec2 size)
{
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav;
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    if (ImGui::Begin("##editor", nullptr, flags)) {
        if (ImGui::BeginTabBar("##tabs")) {
            static const char* kTabs[4] = {"Colors", "Metrics", "Palette", "Theme"};
            for (int i = 0; i < 4; ++i) {
                if (!ImGui::BeginTabItem(kTabs[i], nullptr, pendingTab_ == i ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None))
                    continue;
                const bool changedTab = (i != lastTab_);
                tab_     = i;
                lastTab_ = i;
                if (ImGui::BeginChild("##sc", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_None)) {
                    if (changedTab) {
                        ImGui::SetScrollY(0.0f);
                        if (i == 3)
                            RefreshSaved();
                    }
                    switch (i) {
                    case 0: DrawColorsTab();  break;
                    case 1: DrawMetricsTab(); break;
                    case 2: DrawPaletteTab(); break;
                    default: DrawThemeTab();  break;
                    }
                    ImGui::Dummy(ImVec2(0, 24.0f * dpi_ * uiZoom_));
                    TouchScroll(scrollers_[0]);
                    probe_.editorScrollY = ImGui::GetScrollY();
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            pendingTab_ = -1;
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

void App::DrawColorsTab()
{
    const float u = dpi_ * uiZoom_;
    ImGui::Checkbox("Show modified only", &modifiedOnly_);

    if (selColor_ >= 0 && selColor_ < ImGuiCol_COUNT) {
        ImGui::SeparatorText(design::ColorName(selColor_));
        ImGui::BeginDisabled(!design::ColorModified(base_, theme_, selColor_));
        if (ImGui::Button("Reset color"))
            theme_.style.Colors[selColor_] = base_.style.Colors[selColor_];
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Close picker"))
            selColor_ = -1;
        if (selColor_ >= 0) {
            ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x * 0.85f, 320.0f * u));
            ImGui::ColorPicker4("##picker", &theme_.style.Colors[selColor_].x,
                                ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_PickerHueBar);
        }
    } else {
        ImGui::TextDisabled("Tap a color to edit it.");
    }

    ImGui::SeparatorText("All colors");
    const float rowH   = ImGui::GetFrameHeight() * 1.05f;
    const float listW  = ImGui::GetContentRegionAvail().x * 0.74f;  // right strip stays free for drag-scrolling
    ImDrawList* dl     = ImGui::GetWindowDrawList();
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        const bool mod = design::ColorModified(base_, theme_, i);
        if (modifiedOnly_ && !mod)
            continue;
        ImGui::PushID(i);
        if (ImGui::ColorButton("##sw", theme_.style.Colors[i], ImGuiColorEditFlags_AlphaPreview | ImGuiColorEditFlags_NoTooltip,
                               ImVec2(rowH, rowH)))
            selColor_ = i;
        ImGui::SameLine();
        if (ImGui::Selectable(design::ColorName(i), selColor_ == i, 0, ImVec2(listW - rowH - ImGui::GetStyle().ItemSpacing.x, rowH)))
            selColor_ = i;
        if (mod) {
            const ImVec2 mx = ImGui::GetItemRectMax();
            const ImVec2 mn = ImGui::GetItemRectMin();
            dl->AddCircleFilled(ImVec2(mx.x + rowH * 0.6f, (mn.y + mx.y) * 0.5f), rowH * 0.14f, ImGui::GetColorU32(kAccent));
        }
        ImGui::PopID();
    }
    if (modifiedOnly_)
        ImGui::TextDisabled("Compared with the last loaded, saved or preset theme.");
}

void App::DrawMetricsTab()
{
    ImGui::TextWrapped("Sizes are stored at 1x for the reference font size below; the preview and exported code scale them.");
    ImGui::SeparatorText("Reference font size");
    const float w = ImGui::GetContentRegionAvail().x * 0.74f;
    ImGui::SetNextItemWidth(w);
    ImGui::SliderFloat("##reffont", &theme_.refFontSize, design::kMinRefFont, design::kMaxRefFont, "%.1f px");
    ImGui::SameLine();
    ImGui::BeginDisabled(theme_.refFontSize == base_.refFontSize);
    if (ImGui::Button("R##reffont"))
        theme_.refFontSize = base_.refFontSize;
    ImGui::EndDisabled();

    ImGui::SeparatorText("Style metrics");
    int n = 0;
    const design::VarDesc* vars = design::Vars(&n);
    for (int i = 0; i < n; ++i) {
        const design::VarDesc& v = vars[i];
        float* p = design::VarPtr(theme_.style, v);
        const bool mod = design::VarModified(base_, theme_, v);
        ImGui::PushID(i);
        if (mod)
            ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
        ImGui::TextUnformatted(v.name);
        if (mod)
            ImGui::PopStyleColor();
        ImGui::SetNextItemWidth(w);
        const char* fmt = v.maxV <= 1.0f ? "%.2f" : "%.1f";
        if (v.kind == design::VarKind::Vec2)
            ImGui::SliderFloat2("##v", p, v.minV, v.maxV, fmt);
        else
            ImGui::SliderFloat("##v", p, v.minV, v.maxV, fmt);
        ImGui::SameLine();
        ImGui::BeginDisabled(!mod);
        if (ImGui::Button("R")) {
            const float* src = design::VarPtr(base_.style, v);
            for (int c = 0; c < design::VarComponents(v); ++c)
                p[c] = src[c];
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::TextDisabled("Double-tap a slider to type a value.");
}

void App::DrawPaletteTab()
{
    ImGui::TextWrapped("Derive every color from three inputs. Metrics are not touched.");
    ImGui::ColorEdit3("Background", &palette_.bg.x, ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit3("Accent", &palette_.accent.x, ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit3("Text", &palette_.text.x, ImGuiColorEditFlags_NoInputs);

    if (ImGui::Button("Apply palette")) {
        ApplyPaletteAsEdit(palette_);
        Toast("Palette applied");
    }
    ImGui::SameLine();
    if (ImGui::Button("Randomize")) {
        const bool  light = (Rng()() & 3u) == 0u;
        const float h  = Rand01();
        const float h2 = std::fmod(h + 0.08f + Rand01() * 0.5f, 1.0f);
        float r, g, b;
        ImGui::ColorConvertHSVtoRGB(h, light ? 0.06f : 0.30f + Rand01() * 0.2f, light ? 0.96f : 0.10f, r, g, b);
        palette_.bg = ImVec4(r, g, b, 1.0f);
        ImGui::ColorConvertHSVtoRGB(h2, 0.60f + Rand01() * 0.3f, 0.88f + Rand01() * 0.1f, r, g, b);
        palette_.accent = ImVec4(r, g, b, 1.0f);
        ImGui::ColorConvertHSVtoRGB(h, light ? 0.20f : 0.06f, light ? 0.12f : 0.95f, r, g, b);
        palette_.text = ImVec4(r, g, b, 1.0f);
        ApplyPaletteAsEdit(palette_);
    }

    ImGui::SeparatorText("Quick palettes");
    int idx = 0;
    for (const QuickPalette& q : kQuick) {
        if (idx++ % 3)
            ImGui::SameLine();
        if (ImGui::Button(q.name)) {
            palette_.bg     = Hex(q.bg);
            palette_.accent = Hex(q.accent);
            palette_.text   = Hex(q.text);
            ApplyPaletteAsEdit(palette_);
        }
    }

    ImGui::SeparatorText("Start over from a preset");
    ImGui::TextWrapped("Replaces colors and metrics. Undo brings the previous theme back.");
    if (ImGui::Button("Dark"))    NewFromPreset(design::Preset::Dark);
    ImGui::SameLine();
    if (ImGui::Button("Light"))   NewFromPreset(design::Preset::Light);
    ImGui::SameLine();
    if (ImGui::Button("Classic")) NewFromPreset(design::Preset::Classic);
}

void App::DrawThemeTab()
{
    const float u = dpi_ * uiZoom_;
    const float w = ImGui::GetContentRegionAvail().x * 0.74f;

    ImGui::SeparatorText("Theme");
    ImGui::SetNextItemWidth(w);
    if (ImGui::InputText("Name", nameBuf_, sizeof(nameBuf_), ImGuiInputTextFlags_CallbackCharFilter, NameFilter)) {
        theme_.name  = nameBuf_;
        sessionDirty_ = true;
        changedAt_    = Now();
    }
    if (ImGui::Button("Save"))
        SaveCurrent();

    ImGui::SeparatorText("Saved themes");
    if (saved_.empty())
        ImGui::TextDisabled("Nothing saved yet.");
    const float rowH = ImGui::GetFrameHeight();
    for (size_t i = 0; i < saved_.size(); ++i) {
        ImGui::PushID((int)i);
        if (ImGui::Selectable(saved_[i].c_str(), saved_[i] == theme_.name, 0, ImVec2(w * 0.8f, rowH)))
            LoadNamed(saved_[i]);
        ImGui::SameLine();
        if (ImGui::Button("Delete")) {
            deleteTarget_    = saved_[i];
            openDeletePopup_ = true;
        }
        ImGui::PopID();
    }

    ImGui::SeparatorText("Import / export");
    if (ImGui::Button("Paste theme")) {
        if (platform_.getClipboard)
            ImportText(platform_.getClipboard());
        else
            Toast("Clipboard is not available");
    }
    ImGui::SameLine();
    if (ImGui::Button("Copy theme")) {
        if (platform_.setClipboard) {
            platform_.setClipboard(design::Serialize(theme_));
            Toast("Theme text copied");
        } else {
            Toast("Clipboard is not available");
        }
    }
    if (ImGui::Button("Copy C++")) {
        if (platform_.setClipboard) {
            platform_.setClipboard(ExportText());
            Toast("C++ header copied");
        } else {
            Toast("Clipboard is not available");
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Share C++")) {
        if (platform_.share)
            platform_.share("ApplyTheme_" + design::SanitizeName(theme_.name) + ".h", ExportText());
        else
            Toast("Sharing is not available");
    }
    ImGui::SameLine();
    if (ImGui::Button("Share theme")) {
        if (platform_.share)
            platform_.share(design::SanitizeName(theme_.name) + ".imtheme", design::Serialize(theme_));
        else
            Toast("Sharing is not available");
    }

    if (ImGui::CollapsingHeader("C++ output")) {
        if (ImGui::BeginChild("##cpp", ImVec2(0, 260.0f * u), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGui::TextUnformatted(ExportText().c_str());
            TouchScroll(scrollers_[2]);
        }
        ImGui::EndChild();
    }

    ImGui::SeparatorText("Preview");
    ImGui::SetNextItemWidth(w);
    ImGui::SliderFloat("Zoom", &previewZoom_, 0.5f, 2.5f, "%.2fx");
    if (ImGui::IsItemDeactivatedAfterEdit())
        prefsDirty_ = true;
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Backdrop", &backdrop_, "Dark\0Light\0Scene\0Checker\0"))
        prefsDirty_ = true;

    ImGui::SeparatorText("App");
    ImGui::SetNextItemWidth(w);
    ImGui::SliderFloat("UI size", &uiZoomEdit_, 0.8f, 1.8f, "%.2fx");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        uiZoom_      = uiZoomEdit_;
        chromeDirty_ = true;
        prefsDirty_  = true;
    }
    ImGui::TextDisabled("Dear ImGui %s", IMGUI_VERSION);
}

void App::DrawModals()
{
    if (openDeletePopup_) {
        ImGui::OpenPopup("Delete theme?");
        openDeletePopup_ = false;
    }
    if (ImGui::BeginPopupModal("Delete theme?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Delete \"%s\"? This cannot be undone.", deleteTarget_.c_str());
        if (ImGui::Button("Delete")) {
            std::string err;
            if (design::DeleteTheme(themesDir_, deleteTarget_, &err))
                Toast("Deleted " + deleteTarget_);
            else
                Toast("Delete failed: " + err);
            RefreshSaved();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void App::DrawToast()
{
    const double now = Now();
    if (toast_.empty() || now > toastUntil_)
        return;
    const float alpha = ClampF((float)(toastUntil_ - now) * 2.0f, 0.0f, 1.0f);
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 ts   = ImGui::CalcTextSize(toast_.c_str(), nullptr, false, io.DisplaySize.x * 0.8f);
    const float  pad  = ImGui::GetStyle().FramePadding.x * 1.5f;
    const ImVec2 p0((io.DisplaySize.x - ts.x) * 0.5f - pad, io.DisplaySize.y - ts.y - pad * 4.0f);
    const ImVec2 p1(p0.x + ts.x + pad * 2.0f, p0.y + ts.y + pad * 1.5f);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(p0, p1, Rgb(0.05f, 0.06f, 0.08f, 0.92f * alpha), pad);
    dl->AddText(nullptr, 0.0f, ImVec2(p0.x + pad, p0.y + pad * 0.75f), Rgb(1, 1, 1, alpha), toast_.c_str(), nullptr, io.DisplaySize.x * 0.8f);
}

// ---------------------------------------------------------------------------
// preview
// ---------------------------------------------------------------------------

void App::DrawBackdrop(ImVec2 pos, ImVec2 size)
{
    ImDrawList*  dl = ImGui::GetBackgroundDrawList();
    const ImVec2 p1(pos.x + size.x, pos.y + size.y);
    dl->PushClipRect(pos, p1, true);
    switch (backdrop_) {
    case 0: {  // dark with a faint grid
        dl->AddRectFilledMultiColor(pos, p1, Rgb(0.07f, 0.09f, 0.14f), Rgb(0.07f, 0.09f, 0.14f), Rgb(0.02f, 0.02f, 0.03f), Rgb(0.02f, 0.02f, 0.03f));
        const float step = std::max(24.0f, 36.0f * dpi_);
        for (float x = pos.x; x < p1.x; x += step)
            dl->AddLine(ImVec2(x, pos.y), ImVec2(x, p1.y), Rgb(1, 1, 1, 0.05f));
        for (float y = pos.y; y < p1.y; y += step)
            dl->AddLine(ImVec2(pos.x, y), ImVec2(p1.x, y), Rgb(1, 1, 1, 0.05f));
        break;
    }
    case 1:  // light
        dl->AddRectFilledMultiColor(pos, p1, Rgb(0.94f, 0.95f, 0.97f), Rgb(0.94f, 0.95f, 0.97f), Rgb(0.78f, 0.80f, 0.85f), Rgb(0.78f, 0.80f, 0.85f));
        break;
    case 2: {  // a fake game scene: sky, sun, skyline, ground
        const float hz = pos.y + size.y * 0.62f;
        dl->AddRectFilledMultiColor(pos, ImVec2(p1.x, hz), Rgb(0.28f, 0.50f, 0.84f), Rgb(0.28f, 0.50f, 0.84f), Rgb(0.82f, 0.88f, 0.94f), Rgb(0.82f, 0.88f, 0.94f));
        dl->AddCircleFilled(ImVec2(pos.x + size.x * 0.78f, pos.y + size.y * 0.2f), std::min(size.x, size.y) * 0.08f, Rgb(1.0f, 0.93f, 0.65f));
        for (int i = 0; i < 9; ++i) {
            const float bw = size.x / 9.0f;
            const float bh = size.y * (0.10f + 0.16f * (float)((i * 37) % 5) / 5.0f);
            dl->AddRectFilled(ImVec2(pos.x + bw * (float)i + bw * 0.08f, hz - bh), ImVec2(pos.x + bw * (float)(i + 1) - bw * 0.08f, hz), Rgb(0.20f, 0.26f, 0.36f));
        }
        dl->AddRectFilledMultiColor(ImVec2(pos.x, hz), p1, Rgb(0.26f, 0.46f, 0.24f), Rgb(0.26f, 0.46f, 0.24f), Rgb(0.09f, 0.18f, 0.09f), Rgb(0.09f, 0.18f, 0.09f));
        break;
    }
    default: {  // checkerboard, shows transparency
        const float cell = std::max(12.0f, 16.0f * dpi_);
        dl->AddRectFilled(pos, p1, Rgb(0.20f, 0.20f, 0.22f));
        int count = 0;
        int row   = 0;
        for (float y = pos.y; y < p1.y && count < 6000; y += cell, ++row) {
            int col = 0;
            for (float x = pos.x; x < p1.x && count < 6000; x += cell, ++col, ++count)
                if ((row + col) & 1)
                    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cell, y + cell), Rgb(0.32f, 0.32f, 0.35f));
        }
        break;
    }
    }
    dl->PopClipRect();
}

void App::DrawPreview(ImVec2 pos, ImVec2 size)
{
    DrawBackdrop(pos, size);

    const float  m = 6.0f * dpi_;
    const ImVec2 wpos(pos.x + m, pos.y + m);
    const ImVec2 wsize(std::max(40.0f, size.x - 2.0f * m), std::max(40.0f, size.y - 2.0f * m));
    previewCenter_ = ImVec2(wpos.x + wsize.x * 0.5f, wpos.y + wsize.y * 0.5f);

    StyleSwap swap;
    swap.Enter(theme_, dpi_, previewZoom_, ImVec2(wsize.x * 0.9f, wsize.y * 0.9f));
    ImGui::PushFont(nullptr, theme_.refFontSize * previewZoom_);

    char title[96];
    std::snprintf(title, sizeof(title), "Preview - %s###preview", theme_.name.c_str());
    ImGui::SetNextWindowPos(wpos);
    ImGui::SetNextWindowSize(wsize);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_MenuBar;
    if (ImGui::Begin(title, nullptr, flags)) {
        const ImGuiStyle& st = ImGui::GetStyle();
        probe_.valid          = true;
        probe_.fontSize       = ImGui::GetFontSize();
        probe_.windowRounding = st.WindowRounding;
        probe_.framePaddingY  = st.FramePadding.y;
        probe_.windowBgAlpha  = st.Colors[ImGuiCol_WindowBg].w;

        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                ImGui::MenuItem("New");
                ImGui::MenuItem("Open...", "Ctrl+O");
                ImGui::MenuItem("Save", nullptr, &g_.chkC);
                ImGui::Separator();
                if (ImGui::BeginMenu("Recent")) {
                    ImGui::MenuItem("config_a.cfg");
                    ImGui::MenuItem("config_b.cfg");
                    ImGui::EndMenu();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("View")) {
                ImGui::MenuItem("Grid", nullptr, &g_.chkA);
                ImGui::MenuItem("Overlay", nullptr, &g_.overlayOn);
                ImGui::EndMenu();
            }
            ImGui::EndMenuBar();
        }

        if (ImGui::BeginTabBar("##pages")) {
            if (ImGui::BeginTabItem("Widgets", nullptr, pendingPage_ == 0 ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None)) {
                PreviewWidgetsPage();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Overlay", nullptr, pendingPage_ == 1 ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None)) {
                PreviewOverlayPage();
                ImGui::EndTabItem();
            }
            pendingPage_ = -1;
            ImGui::EndTabBar();
        }
        TouchScroll(scrollers_[1]);
    }
    ImGui::End();
    swap.Release();  // chrome style first, then the font stack is restored under it
    ImGui::PopFont();
}

void App::PreviewWidgetsPage()
{
    const float fs = ImGui::GetFontSize();

    ImGui::TextUnformatted("Heading text");
    ImGui::TextDisabled("Disabled text");
    ImGui::TextWrapped("Wrapped paragraph: the quick brown fox jumps over the lazy dog.");
#if IMGUI_VERSION_NUM >= 19100
    ImGui::TextLink("Text link");
#endif

    ImGui::SeparatorText("Buttons");
    ImGui::Button("Button");
    ImGui::SameLine();
    ImGui::SmallButton("Small");
    ImGui::SameLine();
    ImGui::BeginDisabled();
    ImGui::Button("Disabled");
    ImGui::EndDisabled();
    ImGui::ArrowButton("##left", ImGuiDir_Left);
    ImGui::SameLine();
    ImGui::ArrowButton("##right", ImGuiDir_Right);
    ImGui::SameLine();
    ImGui::Button("Hold for tooltip");
    ImGui::SetItemTooltip("This is a tooltip");

    ImGui::SeparatorText("Toggles");
    ImGui::Checkbox("Checkbox A", &g_.chkA);
    ImGui::Checkbox("Checkbox B", &g_.chkB);
    ImGui::RadioButton("One", &g_.radio, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Two", &g_.radio, 1);
    ImGui::SameLine();
    ImGui::RadioButton("Three", &g_.radio, 2);

    ImGui::SeparatorText("Inputs");
    ImGui::SliderFloat("Slider", &g_.f1, 0.0f, 1.0f);
    ImGui::SliderInt("Slider int", &g_.sliderInt, 0, 10);
    ImGui::DragFloat("Drag", &g_.drag, 0.05f, 0.0f, 10.0f);
    ImGui::InputText("Input", g_.text, sizeof(g_.text));
    ImGui::Combo("Combo", &g_.combo, "Alpha\0Beta\0Gamma\0");
    ImGui::ColorEdit4("Color", g_.col);

    ImGui::SeparatorText("Progress and plots");
    ImGui::ProgressBar(g_.progress, ImVec2(-FLT_MIN, 0.0f));
    ImGui::PlotLines("Lines", g_.plot, 48, 0, nullptr, -1.0f, 1.0f, ImVec2(0.0f, fs * 3.5f));
    ImGui::PlotHistogram("Bars", g_.plot, 24, 0, nullptr, -1.0f, 1.0f, ImVec2(0.0f, fs * 3.5f));

    ImGui::SeparatorText("Containers");
    if (ImGui::TreeNode("Tree node")) {
        ImGui::TextUnformatted("Child item");
        ImGui::TreePop();
    }
    if (ImGui::CollapsingHeader("Collapsing header"))
        ImGui::TextUnformatted("Header content");
    if (ImGui::BeginChild("##child", ImVec2(0.0f, fs * 7.0f), ImGuiChildFlags_Borders)) {
        for (int i = 0; i < 4; ++i) {
            char label[24];
            std::snprintf(label, sizeof(label), "Selectable %d", i + 1);
            ImGui::Selectable(label, &g_.selectables[i]);
        }
    }
    ImGui::EndChild();
    if (ImGui::BeginTabBar("##inner")) {
        if (ImGui::BeginTabItem("Tab 1")) { ImGui::TextUnformatted("First tab"); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Tab 2")) { ImGui::TextUnformatted("Second tab"); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Tab 3")) { ImGui::TextUnformatted("Third tab"); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    if (ImGui::BeginTable("##table", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Kind");
        ImGui::TableSetupColumn("Value");
        ImGui::TableHeadersRow();
        static const char* kNames[3] = {"alpha", "beta", "gamma"};
        static const char* kKinds[3] = {"float", "int", "bool"};
        for (int r = 0; r < 3; ++r) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(kNames[r]);
            ImGui::TableNextColumn(); ImGui::TextUnformatted(kKinds[r]);
            ImGui::TableNextColumn(); ImGui::Text("%d", (r + 1) * 11);
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Popups");
    if (ImGui::Button("Open popup"))
        ImGui::OpenPopup("preview_popup");
    if (ImGui::BeginPopup("preview_popup")) {
        ImGui::TextUnformatted("Popup content");
        ImGui::Separator();
        ImGui::Selectable("Item A");
        ImGui::Selectable("Item B");
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Open modal"))
        ImGui::OpenPopup("Preview modal");
    ImGui::SetNextWindowPos(previewCenter_, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Preview modal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("This is a modal window.");
        if (ImGui::Button("Close"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void App::PreviewOverlayPage()
{
    ImGui::TextUnformatted("Overlay settings");
    ImGui::Separator();
    if (!ImGui::BeginTabBar("##overlay"))
        return;
    if (ImGui::BeginTabItem("General")) {
        ImGui::Checkbox("Enable overlay", &g_.overlayOn);
        ImGui::Checkbox("Show FPS counter", &g_.showFps);
        ImGui::SliderFloat("Opacity", &g_.opacity, 0.2f, 1.0f, "%.2f");
        ImGui::Combo("Anchor", &g_.anchor, "Top left\0Top right\0Bottom left\0Bottom right\0");
        ImGui::Button("Reset position");
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Display")) {
        ImGui::Checkbox("Bounding boxes", &g_.showBoxes);
        ImGui::Checkbox("Names", &g_.showNames);
        ImGui::ColorEdit4("Box color", g_.boxCol);
        ImGui::SliderFloat("Line width", &g_.lineWidth, 0.5f, 4.0f, "%.1f");
        ImGui::SliderInt("Max distance", &g_.maxDist, 50, 1000, "%d m");
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Input")) {
        if (ImGui::Button(g_.bindWaiting ? "[ press a key ]" : "[ INSERT ]"))
            g_.bindWaiting = !g_.bindWaiting;
        ImGui::SameLine();
        ImGui::TextUnformatted("Toggle key");
        ImGui::SliderFloat("Field of view", &g_.fov, 30.0f, 150.0f, "%.0f deg");
        ImGui::Checkbox("Smoothing", &g_.smoothing);
        ImGui::BeginDisabled(!g_.smoothing);
        ImGui::SliderFloat("Amount", &g_.smooth, 0.0f, 1.0f, "%.2f");
        ImGui::EndDisabled();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Config")) {
        ImGui::InputText("Name", g_.cfgName, sizeof(g_.cfgName));
        ImGui::Button("Save");
        ImGui::SameLine();
        ImGui::Button("Load");
        if (ImGui::BeginTable("##cfgs", 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Config");
            ImGui::TableSetupColumn("Modified");
            ImGui::TableHeadersRow();
            static const char* kCfg[3]  = {"default", "legit", "demo"};
            static const char* kDate[3] = {"today", "yesterday", "last week"};
            for (int r = 0; r < 3; ++r) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ImGui::Selectable(kCfg[r], g_.cfgSel == r, ImGuiSelectableFlags_SpanAllColumns))
                    g_.cfgSel = r;
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(kDate[r]);
            }
            ImGui::EndTable();
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

}  // namespace ui
