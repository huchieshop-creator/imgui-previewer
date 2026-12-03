// design.h - theme model for the ImGui design previewer.
//
// Platform independent: depends only on imgui.h (no context needed) and POSIX file calls.
// A Theme stores an ImGuiStyle at 1x scale. Rendering scale is applied later, on a copy.
#pragma once

#include "imgui.h"

#include <cstddef>
#include <string>
#include <vector>

namespace design {

constexpr int    kFormatVersion = 1;
constexpr size_t kMaxFileBytes  = 64 * 1024;  // hard cap for reading theme files
constexpr size_t kMaxLineBytes  = 256;
constexpr int    kMaxLines      = 4096;
constexpr int    kMaxNameLen    = 32;
constexpr int    kMaxThemeFiles = 200;
constexpr float  kMinRefFont    = 8.0f;
constexpr float  kMaxRefFont    = 40.0f;

struct Theme {
    std::string name        = "MyTheme";
    float       refFontSize = 13.0f;  // font size in px that the metrics are authored for
    ImGuiStyle  style;                // 1x values; the font-scale fields of ImGuiStyle are unused
};

enum class Preset { Dark, Light, Classic };

// Replaces colors and metrics with the library preset. Keeps name and refFontSize.
void ApplyPreset(Theme& t, Preset p);

// ---- metrics table ---------------------------------------------------------
// Only long-standing ImGuiStyle members are listed, so the table compiles against many imgui versions.
enum class VarKind { Float, Vec2 };

struct VarDesc {
    const char* name;    // key used in theme files and in exported code (== ImGuiStyle member name)
    VarKind     kind;
    size_t      offset;  // offsetof(ImGuiStyle, member)
    float       minV;
    float       maxV;
};

const VarDesc* Vars(int* count);
float*         VarPtr(ImGuiStyle& s, const VarDesc& v);
const float*   VarPtr(const ImGuiStyle& s, const VarDesc& v);
inline int     VarComponents(const VarDesc& v) { return v.kind == VarKind::Vec2 ? 2 : 1; }

// ---- colors ----------------------------------------------------------------
const char* ColorName(int idx);              // "Unknown" for out-of-range
int         ColorIndexByName(const char* n); // -1 if this imgui build has no such color

// ---- comparison ------------------------------------------------------------
bool VarModified(const Theme& a, const Theme& b, const VarDesc& v);
bool ColorModified(const Theme& a, const Theme& b, int colorIdx);
bool Equal(const Theme& a, const Theme& b);  // refFontSize + all table vars + all colors (name ignored)

// ---- names -----------------------------------------------------------------
// Keeps [A-Za-z0-9_], maps everything else to '_', forces a leading letter, caps the length.
std::string SanitizeName(const std::string& in);

// ---- text format -----------------------------------------------------------
std::string Serialize(const Theme& t);

struct ParseResult {
    bool        ok      = false;
    std::string error;
    int         applied = 0;  // recognised keys applied
    int         clamped = 0;  // values pulled into range
    int         unknown = 0;  // unrecognised keys or color/var names
    int         bad     = 0;  // malformed lines (skipped)
    std::vector<std::string> unknownLines;  // first few unrecognised lines, for callers (capped)
};

// Starts from the Dark preset, applies the file on top, and writes `out` only when the header is valid.
ParseResult Parse(const std::string& text, Theme& out);

// ---- C++ export ------------------------------------------------------------
// Emits a header with `inline void ApplyTheme_<Name>(ImGuiStyle* dst = nullptr)`.
// ImGuiCol_ names come from the imgui build this app was compiled with.
std::string ExportCpp(const Theme& t);

// ---- palette ---------------------------------------------------------------
struct Palette {
    ImVec4 bg     = ImVec4(0.08f, 0.09f, 0.11f, 1.0f);
    ImVec4 accent = ImVec4(0.26f, 0.59f, 0.98f, 1.0f);
    ImVec4 text   = ImVec4(0.93f, 0.94f, 0.96f, 1.0f);
};

// Derives every color from three inputs. Metrics are untouched.
void ApplyPalette(Theme& t, const Palette& p);

// ---- files (POSIX) ---------------------------------------------------------
bool EnsureDir(const std::string& path, std::string* err);
bool WriteFileAtomic(const std::string& path, const std::string& data, std::string* err);
bool ReadFileBounded(const std::string& path, std::string* out, std::string* err);

std::string              ThemePath(const std::string& dir, const std::string& name);
std::vector<std::string> ListThemeNames(const std::string& dir);  // sorted, valid names only, capped
bool                     DeleteTheme(const std::string& dir, const std::string& name, std::string* err);

}  // namespace design
