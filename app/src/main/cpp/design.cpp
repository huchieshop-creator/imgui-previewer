#include "design.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace design {

// ---------------------------------------------------------------------------
// metrics table
// ---------------------------------------------------------------------------

#define V1(m, lo, hi) { #m, VarKind::Float, offsetof(ImGuiStyle, m), (lo), (hi) }
#define V2(m, lo, hi) { #m, VarKind::Vec2,  offsetof(ImGuiStyle, m), (lo), (hi) }

static const VarDesc kVars[] = {
    V1(Alpha,                   0.20f, 1.0f),
    V1(DisabledAlpha,           0.00f, 1.0f),
    V2(WindowPadding,           0.0f, 32.0f),
    V1(WindowRounding,          0.0f, 24.0f),
    V1(WindowBorderSize,        0.0f,  4.0f),
    V2(WindowMinSize,          16.0f, 200.0f),
    V2(WindowTitleAlign,        0.0f,  1.0f),
    V1(ChildRounding,           0.0f, 24.0f),
    V1(ChildBorderSize,         0.0f,  4.0f),
    V1(PopupRounding,           0.0f, 24.0f),
    V1(PopupBorderSize,         0.0f,  4.0f),
    V2(FramePadding,            0.0f, 24.0f),
    V1(FrameRounding,           0.0f, 24.0f),
    V1(FrameBorderSize,         0.0f,  4.0f),
    V2(ItemSpacing,             0.0f, 32.0f),
    V2(ItemInnerSpacing,        0.0f, 32.0f),
    V2(CellPadding,             0.0f, 24.0f),
    V2(TouchExtraPadding,       0.0f, 16.0f),
    V1(IndentSpacing,           0.0f, 48.0f),
    V1(ColumnsMinSpacing,       0.0f, 32.0f),
    V1(ScrollbarSize,           4.0f, 32.0f),
    V1(ScrollbarRounding,       0.0f, 24.0f),
    V1(GrabMinSize,             4.0f, 32.0f),
    V1(GrabRounding,            0.0f, 24.0f),
    V1(TabRounding,             0.0f, 24.0f),
    V1(TabBorderSize,           0.0f,  4.0f),
    V2(ButtonTextAlign,         0.0f,  1.0f),
    V2(SelectableTextAlign,     0.0f,  1.0f),
    V1(SeparatorTextBorderSize, 0.0f,  8.0f),
    V2(SeparatorTextAlign,      0.0f,  1.0f),
    V2(SeparatorTextPadding,    0.0f, 32.0f),
};

#undef V1
#undef V2

static_assert(sizeof(ImVec2) == 2 * sizeof(float), "ImVec2 must be two packed floats");

const VarDesc* Vars(int* count)
{
    if (count)
        *count = (int)(sizeof(kVars) / sizeof(kVars[0]));
    return kVars;
}

float* VarPtr(ImGuiStyle& s, const VarDesc& v)
{
    return reinterpret_cast<float*>(reinterpret_cast<char*>(&s) + v.offset);
}

const float* VarPtr(const ImGuiStyle& s, const VarDesc& v)
{
    return reinterpret_cast<const float*>(reinterpret_cast<const char*>(&s) + v.offset);
}

// ---------------------------------------------------------------------------
// colors
// ---------------------------------------------------------------------------

const char* ColorName(int idx)
{
    if (idx < 0 || idx >= ImGuiCol_COUNT)
        return "Unknown";
    return ImGui::GetStyleColorName((ImGuiCol)idx);
}

int ColorIndexByName(const char* n)
{
    if (!n)
        return -1;
    for (int i = 0; i < ImGuiCol_COUNT; ++i)
        if (std::strcmp(ImGui::GetStyleColorName((ImGuiCol)i), n) == 0)
            return i;
    return -1;
}

// ---------------------------------------------------------------------------
// presets / comparison / names
// ---------------------------------------------------------------------------

void ApplyPreset(Theme& t, Preset p)
{
    t.style = ImGuiStyle();  // library defaults for all metrics
    switch (p) {
    case Preset::Dark:    ImGui::StyleColorsDark(&t.style);    break;
    case Preset::Light:   ImGui::StyleColorsLight(&t.style);   break;
    case Preset::Classic: ImGui::StyleColorsClassic(&t.style); break;
    }
}

static bool SameFloats(const float* a, const float* b, int n)
{
    for (int i = 0; i < n; ++i)
        if (!(a[i] == b[i]))  // NaN compares unequal, which is the safe answer here
            return false;
    return true;
}

bool VarModified(const Theme& a, const Theme& b, const VarDesc& v)
{
    return !SameFloats(VarPtr(a.style, v), VarPtr(b.style, v), VarComponents(v));
}

bool ColorModified(const Theme& a, const Theme& b, int idx)
{
    if (idx < 0 || idx >= ImGuiCol_COUNT)
        return false;
    const ImVec4& x = a.style.Colors[idx];
    const ImVec4& y = b.style.Colors[idx];
    return !(x.x == y.x && x.y == y.y && x.z == y.z && x.w == y.w);
}

bool Equal(const Theme& a, const Theme& b)
{
    if (a.refFontSize != b.refFontSize)
        return false;
    int n = 0;
    const VarDesc* vars = Vars(&n);
    for (int i = 0; i < n; ++i)
        if (VarModified(a, b, vars[i]))
            return false;
    for (int i = 0; i < ImGuiCol_COUNT; ++i)
        if (ColorModified(a, b, i))
            return false;
    return true;
}

std::string SanitizeName(const std::string& in)
{
    std::string out;
    for (char ch : in) {
        if ((int)out.size() >= kMaxNameLen)
            break;
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
        out.push_back(ok ? ch : '_');
    }
    if (out.empty())
        return "Theme";
    const char c0 = out[0];
    if (!((c0 >= 'a' && c0 <= 'z') || (c0 >= 'A' && c0 <= 'Z'))) {
        out.insert(out.begin(), 'T');
        if ((int)out.size() > kMaxNameLen)
            out.resize(kMaxNameLen);
    }
    return out;
}

// ---------------------------------------------------------------------------
// number formatting / parsing
// ---------------------------------------------------------------------------

// Shortest "%g" text that parses back to exactly the same float.
static std::string FmtFloat(float v)
{
    char buf[48];
    for (int p = 1; p <= 9; ++p) {
        std::snprintf(buf, sizeof(buf), "%.*g", p, (double)v);
        if (std::strtof(buf, nullptr) == v)
            break;
    }
    return buf;
}

// C++ literal: always has '.' or exponent, always ends in 'f'.
static std::string FmtCppFloat(float v)
{
    std::string s = FmtFloat(v);
    if (s.find_first_of(".eEn") == std::string::npos)  // 'n' guards "nan"/"inf", which never appear for valid themes
        s += ".0";
    s += "f";
    return s;
}

static bool ParseFloatToken(const std::string& tok, float* out)
{
    if (tok.empty())
        return false;
    char* end = nullptr;
    errno = 0;
    const float v = std::strtof(tok.c_str(), &end);
    if (end == tok.c_str() || *end != '\0')
        return false;
    if (!std::isfinite(v))
        return false;
    *out = v;
    return true;
}

static float ClampCount(float v, float lo, float hi, int* clamped)
{
    if (v < lo) { ++*clamped; return lo; }
    if (v > hi) { ++*clamped; return hi; }
    return v;
}

// ---------------------------------------------------------------------------
// text format
// ---------------------------------------------------------------------------

std::string Serialize(const Theme& t)
{
    std::string s;
    s.reserve(4096);
    s += "imtheme " + std::to_string(kFormatVersion) + "\n";
    s += "# ImGui Previewer theme. Values are 1x (unscaled) for the font size below.\n";
    s += "name " + SanitizeName(t.name) + "\n";
    s += "font " + FmtFloat(t.refFontSize) + "\n";

    int n = 0;
    const VarDesc* vars = Vars(&n);
    for (int i = 0; i < n; ++i) {
        const float* p = VarPtr(t.style, vars[i]);
        s += std::string("var ") + vars[i].name + " " + FmtFloat(p[0]);
        if (vars[i].kind == VarKind::Vec2)
            s += " " + FmtFloat(p[1]);
        s += "\n";
    }
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        const ImVec4& c = t.style.Colors[i];
        s += std::string("color ") + ColorName(i) + " " + FmtFloat(c.x) + " " + FmtFloat(c.y) + " " + FmtFloat(c.z) + " " + FmtFloat(c.w) + "\n";
    }
    return s;
}

static std::vector<std::string> Tokenize(const std::string& line)
{
    std::vector<std::string> tok;
    size_t i = 0;
    while (i < line.size() && tok.size() < 8) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
            ++i;
        if (i >= line.size())
            break;
        size_t j = i;
        while (j < line.size() && line[j] != ' ' && line[j] != '\t')
            ++j;
        tok.emplace_back(line, i, j - i);
        i = j;
    }
    return tok;
}

static void NoteUnknown(ParseResult& r, const std::string& line)
{
    ++r.unknown;
    if (r.unknownLines.size() < 16)
        r.unknownLines.push_back(line);
}

ParseResult Parse(const std::string& text, Theme& out)
{
    ParseResult r;
    if (text.size() > kMaxFileBytes) {
        r.error = "file too large";
        return r;
    }

    Theme t;
    ApplyPreset(t, Preset::Dark);

    int nvars = 0;
    const VarDesc* vars = Vars(&nvars);

    bool   sawHeader = false;
    int    lineNo = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos)
            e = text.size();
        std::string line = text.substr(pos, e - pos);
        pos = e + 1;

        if (++lineNo > kMaxLines) {
            r.error = "too many lines";
            return r;
        }
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        if (line.empty() || line[0] == '#')
            continue;
        if (line.size() > kMaxLineBytes) {
            ++r.bad;
            continue;
        }

        const std::vector<std::string> tok = Tokenize(line);
        if (tok.empty())
            continue;

        if (!sawHeader) {
            float ver = 0.0f;
            if (tok[0] != "imtheme" || tok.size() != 2 || !ParseFloatToken(tok[1], &ver) || ver != std::floor(ver)) {
                r.error = "missing 'imtheme <version>' header";
                return r;
            }
            if (ver < 1.0f) {
                r.error = "invalid format version";
                return r;
            }
            if (ver > (float)kFormatVersion) {
                r.error = "file was written by a newer previewer (format " + std::to_string((int)ver) + ")";
                return r;
            }
            sawHeader = true;
            continue;
        }

        const std::string& key = tok[0];
        if (key == "name") {
            if (tok.size() != 2) { ++r.bad; continue; }
            t.name = SanitizeName(tok[1]);
            ++r.applied;
        } else if (key == "font") {
            float v = 0.0f;
            if (tok.size() != 2 || !ParseFloatToken(tok[1], &v)) { ++r.bad; continue; }
            t.refFontSize = ClampCount(v, kMinRefFont, kMaxRefFont, &r.clamped);
            ++r.applied;
        } else if (key == "var") {
            if (tok.size() < 3) { ++r.bad; continue; }
            const VarDesc* vd = nullptr;
            for (int i = 0; i < nvars; ++i)
                if (tok[1] == vars[i].name) { vd = &vars[i]; break; }
            if (!vd) { NoteUnknown(r, line); continue; }
            const int comps = VarComponents(*vd);
            if ((int)tok.size() != 2 + comps) { ++r.bad; continue; }
            float vals[2] = {0.0f, 0.0f};
            bool good = true;
            for (int c = 0; c < comps; ++c)
                good = good && ParseFloatToken(tok[2 + c], &vals[c]);
            if (!good) { ++r.bad; continue; }
            float* dst = VarPtr(t.style, *vd);
            for (int c = 0; c < comps; ++c)
                dst[c] = ClampCount(vals[c], vd->minV, vd->maxV, &r.clamped);
            ++r.applied;
        } else if (key == "color") {
            if (tok.size() != 6) { ++r.bad; continue; }
            const int idx = ColorIndexByName(tok[1].c_str());
            if (idx < 0) { NoteUnknown(r, line); continue; }
            float v[4];
            bool good = true;
            for (int c = 0; c < 4; ++c)
                good = good && ParseFloatToken(tok[2 + c], &v[c]);
            if (!good) { ++r.bad; continue; }
            t.style.Colors[idx] = ImVec4(ClampCount(v[0], 0.0f, 1.0f, &r.clamped), ClampCount(v[1], 0.0f, 1.0f, &r.clamped),
                                         ClampCount(v[2], 0.0f, 1.0f, &r.clamped), ClampCount(v[3], 0.0f, 1.0f, &r.clamped));
            ++r.applied;
        } else {
            NoteUnknown(r, line);
        }
    }

    if (!sawHeader) {
        r.error = "missing 'imtheme <version>' header";
        return r;
    }
    out = t;
    r.ok = true;
    return r;
}

// ---------------------------------------------------------------------------
// C++ export
// ---------------------------------------------------------------------------

// Colors that do not exist in every Dear ImGui version. minVer is IMGUI_VERSION_NUM of the release that
// introduced the name (from imgui's docs/CHANGELOG.txt); oldName is the pre-rename spelling, if any.
namespace {
struct ColorCompat {
    const char* name;
    int         minVer;
    const char* oldName;
    bool        dockOnly;
};
const ColorCompat kCompat[] = {
    {"TextLink",                  19100, nullptr,              false},  // 1.91.0
    {"TabSelected",               19090, "TabActive",          false},  // 1.90.9 rename
    {"TabSelectedOverline",       19090, nullptr,              false},
    {"TabDimmed",                 19090, "TabUnfocused",       false},
    {"TabDimmedSelected",         19090, "TabUnfocusedActive", false},
    {"TabDimmedSelectedOverline", 19090, nullptr,              false},
    {"NavCursor",                 19140, "NavHighlight",       false},  // 1.91.4 rename
    {"InputTextCursor",           19200, nullptr,              false},  // 1.92.0
    {"TreeLines",                 19200, nullptr,              false},  // 1.92.0
    {"UnsavedMarker",             19240, nullptr,              false},  // 1.92.4
    {"DragDropTargetBg",          19250, nullptr,              false},  // 1.92.5
    {"CheckboxSelectedBg",        19280, nullptr,              false},  // 1.92.8
    {"DockingPreview",            0,     nullptr,              true},   // docking branch only
    {"DockingEmptyBg",            0,     nullptr,              true},
};
const ColorCompat* FindCompat(const std::string& n)
{
    for (const ColorCompat& c : kCompat)
        if (n == c.name)
            return &c;
    return nullptr;
}
}  // namespace

std::string ExportCpp(const Theme& t)
{
    const std::string name = SanitizeName(t.name);
    std::string s;
    s.reserve(8192);
    s += "// Generated by ImGui Previewer against Dear ImGui " IMGUI_VERSION ".\n";
    s += "// Needs Dear ImGui >= 1.89.3. Colors added in later releases are wrapped in IMGUI_VERSION_NUM guards.\n";
    s += "// Theme: " + name + "\n";
    s += "// Metrics are 1x values authored for a " + FmtFloat(t.refFontSize) + " px font.\n";
    s += "// For a larger font or a high-DPI screen call style.ScaleAllSizes(scale) after applying.\n";
    s += "#pragma once\n";
    s += "#include \"imgui.h\"\n\n";
    s += "inline void ApplyTheme_" + name + "(ImGuiStyle* dst = nullptr)\n{\n";
    s += "    ImGuiStyle& style = dst ? *dst : ImGui::GetStyle();\n\n";

    int n = 0;
    const VarDesc* vars = Vars(&n);
    for (int i = 0; i < n; ++i) {
        const float* p = VarPtr(t.style, vars[i]);
        s += std::string("    style.") + vars[i].name + " = ";
        if (vars[i].kind == VarKind::Vec2)
            s += "ImVec2(" + FmtCppFloat(p[0]) + ", " + FmtCppFloat(p[1]) + ");\n";
        else
            s += FmtCppFloat(p[0]) + ";\n";
    }

    s += "\n    ImVec4* c = style.Colors;\n";
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        const ImVec4& v = t.style.Colors[i];
        const std::string nm = ColorName(i);
        const std::string value = "ImVec4(" + FmtCppFloat(v.x) + ", " + FmtCppFloat(v.y) + ", " + FmtCppFloat(v.z) + ", " + FmtCppFloat(v.w) + ");\n";
        const ColorCompat* cc = FindCompat(nm);
        if (!cc) {
            s += "    c[ImGuiCol_" + nm + "] = " + value;
        } else if (cc->dockOnly) {
            s += "#ifdef IMGUI_HAS_DOCK\n    c[ImGuiCol_" + nm + "] = " + value + "#endif\n";
        } else {
            s += "#if IMGUI_VERSION_NUM >= " + std::to_string(cc->minVer) + "\n    c[ImGuiCol_" + nm + "] = " + value;
            if (cc->oldName)
                s += std::string("#else\n    c[ImGuiCol_") + cc->oldName + "] = " + value;
            s += "#endif\n";
        }
    }
    s += "}\n";
    return s;
}

// ---------------------------------------------------------------------------
// palette
// ---------------------------------------------------------------------------

namespace {

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t, float alpha = 1.0f)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, alpha);
}

ImVec4 WithA(const ImVec4& c, float a) { return ImVec4(c.x, c.y, c.z, a); }

float Clamp01(float v)
{
    if (!(v >= 0.0f)) return 0.0f;  // also maps NaN to 0
    return v > 1.0f ? 1.0f : v;
}

ImVec4 Sanitized(const ImVec4& c, float a = 1.0f)
{
    return ImVec4(Clamp01(c.x), Clamp01(c.y), Clamp01(c.z), a);
}

}  // namespace

void ApplyPalette(Theme& t, const Palette& pal)
{
    const ImVec4 B = Sanitized(pal.bg);
    const ImVec4 A = Sanitized(pal.accent);
    const ImVec4 T = Sanitized(pal.text);
    const ImVec4 black(0.0f, 0.0f, 0.0f, 1.0f);
    const ImVec4 clear(0.0f, 0.0f, 0.0f, 0.0f);

    struct Entry { const char* name; ImVec4 color; };
    const Entry entries[] = {
        {"Text",                       T},
        {"TextDisabled",               Mix(B, T, 0.50f)},
        {"WindowBg",                   WithA(B, 0.96f)},
        {"ChildBg",                    WithA(B, 0.0f)},
        {"PopupBg",                    Mix(B, T, 0.05f, 0.97f)},
        {"Border",                     Mix(B, T, 0.20f, 0.55f)},
        {"BorderShadow",               clear},
        {"FrameBg",                    Mix(B, T, 0.09f)},
        {"FrameBgHovered",             Mix(B, A, 0.35f)},
        {"FrameBgActive",              Mix(B, A, 0.55f)},
        {"TitleBg",                    Mix(B, black, 0.25f)},
        {"TitleBgActive",              Mix(B, A, 0.30f)},
        {"TitleBgCollapsed",           Mix(B, black, 0.25f, 0.60f)},
        {"MenuBarBg",                  Mix(B, T, 0.06f)},
        {"ScrollbarBg",                WithA(B, 0.55f)},
        {"ScrollbarGrab",              Mix(B, T, 0.28f)},
        {"ScrollbarGrabHovered",       Mix(B, T, 0.38f)},
        {"ScrollbarGrabActive",        Mix(B, T, 0.50f)},
        {"CheckMark",                  A},
        {"SliderGrab",                 A},
        {"SliderGrabActive",           Mix(A, T, 0.30f)},
        {"Button",                     Mix(B, A, 0.55f)},
        {"ButtonHovered",              A},
        {"ButtonActive",               Mix(A, T, 0.25f)},
        {"Header",                     Mix(B, A, 0.45f)},
        {"HeaderHovered",              Mix(B, A, 0.70f)},
        {"HeaderActive",               A},
        {"Separator",                  Mix(B, T, 0.20f, 0.55f)},
        {"SeparatorHovered",           Mix(B, A, 0.70f)},
        {"SeparatorActive",            A},
        {"ResizeGrip",                 WithA(A, 0.25f)},
        {"ResizeGripHovered",          WithA(A, 0.65f)},
        {"ResizeGripActive",           WithA(A, 0.95f)},
        {"InputTextCursor",            T},
        {"Tab",                        Mix(B, A, 0.30f)},
        {"TabHovered",                 WithA(A, 0.90f)},
        {"TabSelected",                Mix(B, A, 0.60f)},
        {"TabSelectedOverline",        A},
        {"TabDimmed",                  Mix(B, A, 0.15f)},
        {"TabDimmedSelected",          Mix(B, A, 0.35f)},
        {"TabDimmedSelectedOverline",  Mix(B, A, 0.60f)},
        {"TabActive",                  Mix(B, A, 0.60f)},          // pre-1.90.9 names; skipped when this build lacks them
        {"TabUnfocused",               Mix(B, A, 0.15f)},
        {"TabUnfocusedActive",         Mix(B, A, 0.35f)},
        {"DockingPreview",             WithA(A, 0.70f)},
        {"DockingEmptyBg",             Mix(B, T, 0.10f)},
        {"PlotLines",                  Mix(B, T, 0.65f)},
        {"PlotLinesHovered",           A},
        {"PlotHistogram",              A},
        {"PlotHistogramHovered",       Mix(A, T, 0.30f)},
        {"TableHeaderBg",              Mix(B, T, 0.10f)},
        {"TableBorderStrong",          Mix(B, T, 0.25f)},
        {"TableBorderLight",           Mix(B, T, 0.14f)},
        {"TableRowBg",                 clear},
        {"TableRowBgAlt",              WithA(T, 0.05f)},
        {"TextLink",                   A},
        {"TextSelectedBg",             WithA(A, 0.35f)},
        {"DragDropTarget",             WithA(A, 0.90f)},
        {"NavCursor",                  A},
        {"NavHighlight",               A},
        {"NavWindowingHighlight",      WithA(T, 0.70f)},
        {"NavWindowingDimBg",          Mix(B, T, 0.50f, 0.20f)},
        {"ModalWindowDimBg",           Mix(B, black, 0.70f, 0.40f)},
    };

    for (const Entry& e : entries) {
        const int idx = ColorIndexByName(e.name);
        if (idx >= 0)
            t.style.Colors[idx] = e.color;
    }
}

// ---------------------------------------------------------------------------
// files
// ---------------------------------------------------------------------------

static std::string ErrnoText(const char* what)
{
    return std::string(what) + ": " + std::strerror(errno);
}

static bool MkdirP(const std::string& p, int depth, std::string* err)
{
    struct stat st;
    if (stat(p.c_str(), &st) == 0) {
        if (S_ISDIR(st.st_mode))
            return true;
        if (err) *err = p + " exists and is not a directory";
        return false;
    }
    if (depth > 32) {
        if (err) *err = "path too deep";
        return false;
    }
    const size_t slash = p.find_last_of('/');
    if (slash != std::string::npos && slash > 0)
        if (!MkdirP(p.substr(0, slash), depth + 1, err))
            return false;
    if (mkdir(p.c_str(), 0775) != 0 && errno != EEXIST) {
        if (err) *err = ErrnoText(("mkdir " + p).c_str());
        return false;
    }
    return true;
}

bool EnsureDir(const std::string& path, std::string* err)
{
    if (path.empty()) {
        if (err) *err = "no data directory available";
        return false;
    }
    return MkdirP(path, 0, err);
}

bool WriteFileAtomic(const std::string& path, const std::string& data, std::string* err)
{
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) {
        if (err) *err = ErrnoText(("open " + tmp).c_str());
        return false;
    }
    bool ok = data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = ok && std::fflush(f) == 0;
    ok = ok && fsync(fileno(f)) == 0;
    const int werr = errno;
    const bool closed = std::fclose(f) == 0;
    if (!ok || !closed) {
        errno = ok ? errno : werr;
        if (err) *err = ErrnoText(("write " + tmp).c_str());
        std::remove(tmp.c_str());
        return false;
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        if (err) *err = ErrnoText(("rename to " + path).c_str());
        std::remove(tmp.c_str());
        return false;
    }
    return true;
}

bool ReadFileBounded(const std::string& path, std::string* out, std::string* err)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        if (err) *err = ErrnoText(("stat " + path).c_str());
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        if (err) *err = path + " is not a regular file";
        return false;
    }
    if (st.st_size < 0 || (unsigned long long)st.st_size > kMaxFileBytes) {
        if (err) *err = "file too large";
        return false;
    }
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (err) *err = ErrnoText(("open " + path).c_str());
        return false;
    }
    std::string buf;
    char chunk[4096];
    for (;;) {
        const size_t n = std::fread(chunk, 1, sizeof(chunk), f);
        if (n == 0)
            break;
        buf.append(chunk, n);
        if (buf.size() > kMaxFileBytes) {  // file grew after stat()
            std::fclose(f);
            if (err) *err = "file too large";
            return false;
        }
    }
    const bool bad = std::ferror(f) != 0;
    std::fclose(f);
    if (bad) {
        if (err) *err = ErrnoText(("read " + path).c_str());
        return false;
    }
    *out = std::move(buf);
    return true;
}

static const char kExt[] = ".imtheme";

std::string ThemePath(const std::string& dir, const std::string& name)
{
    return dir + "/" + SanitizeName(name) + kExt;
}

std::vector<std::string> ListThemeNames(const std::string& dir)
{
    std::vector<std::string> names;
    if (dir.empty())
        return names;
    DIR* d = opendir(dir.c_str());
    if (!d)
        return names;
    const size_t extLen = sizeof(kExt) - 1;
    while (dirent* ent = readdir(d)) {
        const std::string fn = ent->d_name;
        if (fn.size() <= extLen || fn.compare(fn.size() - extLen, extLen, kExt) != 0)
            continue;
        const std::string base = fn.substr(0, fn.size() - extLen);
        if (SanitizeName(base) != base)  // only names this app could have written
            continue;
        names.push_back(base);
        if ((int)names.size() >= kMaxThemeFiles)
            break;
    }
    closedir(d);
    std::sort(names.begin(), names.end());
    return names;
}

bool DeleteTheme(const std::string& dir, const std::string& name, std::string* err)
{
    if (SanitizeName(name) != name) {
        if (err) *err = "invalid theme name";
        return false;
    }
    const std::string path = ThemePath(dir, name);
    if (std::remove(path.c_str()) != 0) {
        if (err) *err = ErrnoText(("delete " + path).c_str());
        return false;
    }
    return true;
}

}  // namespace design
