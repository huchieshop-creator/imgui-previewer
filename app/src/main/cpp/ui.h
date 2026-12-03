// ui.h - the previewer application: chrome (top bar + editor) and the themed preview.
//
// Platform independent: only needs a live Dear ImGui context and a few callbacks supplied by the
// platform layer (Android main.cpp, or the host test). No renderer or windowing code in here.
#pragma once

#include "design.h"
#include "imgui.h"

#include <functional>
#include <string>
#include <vector>

namespace ui {

struct Platform {
    std::string dataDir;          // writable directory; the app creates "themes/" below it
    float       dpiScale = 1.0f;  // Android: densityDpi / 160.0
    std::function<void(const std::string&)>                     setClipboard;  // optional
    std::function<std::string()>                                getClipboard;  // optional
    std::function<void(const std::string&, const std::string&)> share;         // optional (title, text)
};

// Values recorded from inside the themed preview scope on the last frame (used by tests).
struct PreviewProbe {
    bool  valid             = false;
    float fontSize          = 0.0f;
    float windowRounding    = 0.0f;
    float framePaddingY     = 0.0f;
    float windowBgAlpha     = 0.0f;
    float chromeFontBefore  = 0.0f;  // ImGui::GetFontSize() at the start / end of Frame(); must match
    float chromeFontAfter   = 0.0f;
    float editorScrollY     = 0.0f;  // scroll offset of the editor's content child on the last frame
};

enum class Layout { Split, Preview, Editor };

class App {
public:
    explicit App(Platform p);

    // Call once per frame BEFORE ImGui::NewFrame(): applies pending chrome style changes.
    void BeforeNewFrame();
    // Call between ImGui::NewFrame() and ImGui::Render().
    void Frame();
    // Persist the working theme and preferences (call when the app goes to the background).
    void SaveSession();
    // Call after the ImGui context was destroyed and recreated (Android window lost/regained).
    void InvalidateGraphics() { chromeDirty_ = true; }
    // Display density changed (Android: densityDpi / 160). Takes effect on the next BeforeNewFrame().
    void SetDpiScale(float s);

    // ---- actions (used by the UI, public so they can be tested) ------------
    void SetTheme(const design::Theme& t, bool resetBase);
    void NewFromPreset(design::Preset p);
    bool Undo();
    bool Redo();
    bool SaveCurrent();
    bool LoadNamed(const std::string& name);
    bool ImportText(const std::string& text);
    void ApplyPaletteAsEdit(const design::Palette& p);
    void Commit();  // folds pending edits into the undo history

    // ---- state access ------------------------------------------------------
    const design::Theme& theme() const { return theme_; }
    design::Theme&       mutableTheme() { return theme_; }  // tests / scripted edits; call Commit() afterwards
    const design::Theme& base() const { return base_; }
    size_t               undoDepth() const { return undo_.size(); }
    size_t               redoDepth() const { return redo_.size(); }
    const PreviewProbe&  probe() const { return probe_; }
    const std::string&   themesDir() const { return themesDir_; }
    const std::string&   lastToast() const { return toast_; }
    Layout               layout() const { return layout_; }
    void                 SetLayout(Layout l) { layout_ = l; }
    const std::string&   ExportText();  // cached C++ export of the current theme
    void                 SelectTab(int i) { pendingTab_ = i; }          // 0 Colors, 1 Metrics, 2 Palette, 3 Theme
    void                 SelectPreviewPage(int i) { pendingPage_ = i; }  // 0 Widgets, 1 Overlay
    void                 SelectColor(int i) { selColor_ = i; }           // open the picker on color i (-1 closes)

private:
    // chrome
    void BuildChromeStyle();
    void DrawTopBar(float w, float h);
    void DrawEditor(ImVec2 pos, ImVec2 size);
    void DrawColorsTab();
    void DrawMetricsTab();
    void DrawPaletteTab();
    void DrawThemeTab();
    void DrawModals();
    void DrawToast();

    // preview
    void DrawBackdrop(ImVec2 pos, ImVec2 size);
    void DrawPreview(ImVec2 pos, ImVec2 size);
    void PreviewWidgetsPage();
    void PreviewOverlayPage();

    // helpers
    void Toast(const std::string& msg);
    void PushUndo(const design::Theme& t);
    void RefreshSaved();
    void LoadSession();
    void WriteSession();
    void LoadPrefs();
    void SavePrefs();
    void SyncNameBuffer();

    Platform platform_;
    float    dpi_ = 1.0f;
    std::string themesDir_;
    std::string sessionPath_;
    std::string prefsPath_;

    design::Theme theme_;
    design::Theme base_;       // last loaded / saved / preset theme: "modified" markers compare against it
    design::Theme committed_;  // last settled state (what the undo stack's top would restore)
    std::vector<design::Theme> undo_, redo_;

    // chrome state
    bool   chromeDirty_ = true;
    float  uiZoom_      = 1.15f;
    float  uiZoomEdit_  = 1.15f;
    Layout layout_      = Layout::Split;
    int    tab_         = 0;
    int    lastTab_     = -1;
    int    pendingTab_  = -1;
    int    pendingPage_ = -1;
    int    selColor_    = -1;
    bool   modifiedOnly_ = false;
    char   nameBuf_[design::kMaxNameLen + 1] = {};
    design::Palette palette_;
    std::vector<std::string> saved_;
    std::string deleteTarget_;
    bool        openDeletePopup_ = false;

    // preview state
    float previewZoom_ = 1.0f;
    int   backdrop_    = 2;
    ImVec2 previewCenter_ = ImVec2(0, 0);
    PreviewProbe probe_;

    // export cache
    std::string   exportText_;
    design::Theme exportFor_;
    bool          exportValid_ = false;

    // toast + autosave bookkeeping
    std::string toast_;
    double      toastUntil_   = 0.0;
    double      changedAt_    = 0.0;
    double      writtenAt_    = 0.0;
    bool        sessionDirty_ = false;
    bool        prefsDirty_   = false;

    // touch scrolling (one per scroll region: editor, preview, C++ viewer)
    struct Scroller {
        bool  pressedOnEmpty = false;
        bool  dragging       = false;
        float vel            = 0.0f;
    };
    Scroller scrollers_[3];
    void     TouchScroll(Scroller& s);

    // widget gallery state
    struct Gallery {
        bool  chkA = true, chkB = false, chkC = true;
        int   radio = 0, combo = 1, list = 1, sliderInt = 3, menuTab = 0, selRow = 1;
        float f1 = 0.35f, f2 = 12.0f, drag = 1.5f, progress = 0.65f;
        char  text[48] = "Hello, theme";
        float col[4]   = {0.26f, 0.59f, 0.98f, 1.0f};
        float plot[48] = {};
        bool  selectables[4] = {true, false, false, false};
        bool  overlayOn = true, showFps = true, showBoxes = false, showNames = true, smoothing = true;
        float opacity = 0.85f, lineWidth = 1.5f, fov = 90.0f, smooth = 0.4f;
        int   maxDist = 250, anchor = 1;
        float boxCol[4] = {0.95f, 0.35f, 0.25f, 1.0f};
        char  cfgName[32] = "default";
        int   cfgSel = 0;
        bool  bindWaiting = false;
    } g_;
};

}  // namespace ui
