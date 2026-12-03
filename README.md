# ImGui Previewer

An Android app for designing Dear ImGui themes on a phone or tablet. The top half shows a live preview of the
theme (a widget gallery and an overlay-style menu) rendered by real Dear ImGui; the bottom half edits it. When you
are done, export the theme as a C++ header you can drop into your own ImGui project.

Native `NativeActivity` app: C++17, Dear ImGui 1.93.1, OpenGL ES 3, plus a ~100-line Java shim for the soft
keyboard, clipboard and share sheet.

## Build the APK

You need an Android SDK, so this is built outside the sandbox it was written in. Pick one:

**GitHub Actions (no local setup).** Push this folder to a GitHub repository. `.github/workflows/android.yml` runs the
host tests and builds a debug APK; download it from the run's *Artifacts* (`imgui-previewer-debug-apk`).

**Android Studio.** Open this folder. It needs JDK 17, SDK Platform 34, NDK `26.1.10909125` and CMake `3.22.1`
(Studio offers to install them). Run the `app` configuration.

**Command line.** Set `ANDROID_HOME` to your SDK, then `./gradlew assembleDebug`. The APK lands in
`app/build/outputs/apk/debug/`. Install with `adb install -r <apk>` (the debug APK is signed with the debug key).

Pinned versions: Android Gradle Plugin 8.5.2, Gradle 8.9, compileSdk/targetSdk 34, minSdk 24, ABIs arm64-v8a,
armeabi-v7a, x86_64. If the pinned NDK cannot be installed, delete the `ndkVersion` line in `app/build.gradle`.

## Using it

* **Layout** (top right): *Split* shows preview and editor, *View* the preview only, *Edit* the editor only.
  Portrait stacks them, landscape puts them side by side. Undo / Redo are at the top left.
* **Colors**: tap a color to open its picker; `R`/*Reset color* returns it to the base theme (the one last loaded,
  saved or started from a preset). Modified colors carry a dot.
* **Metrics**: every `ImGuiStyle` size as a slider (double-tap a slider to type a value). The reference font size is
  the font size the metrics are authored for.
* **Palette**: derive every color from background / accent / text, or pick a quick palette, or randomize.
  *Start over from a preset* loads Dark, Light or Classic.
* **Theme**: name, save, saved themes, import from clipboard, copy or share the theme text, copy or share the C++
  header, preview zoom and backdrop (dark, light, fake game scene, checkerboard), UI size.
* Scroll lists by dragging on empty space (the margin to the right of sliders and rows, or the labels); dragging
  starting on a slider or button operates that widget. There is a fling after release.
* Your work is restored when you reopen the app, including after the OS drops the window.

The preview applies the theme to a copy of the live style only around the preview window, so a theme that is
unreadable (white on white) can never lock you out of the editor.

## Exported header

```cpp
#include "ApplyTheme_MyTheme.h"
ApplyTheme_MyTheme();                    // ImGui::GetStyle()
ApplyTheme_MyTheme(&someStyle);          // or any ImGuiStyle
ImGui::GetStyle().ScaleAllSizes(scale);  // after applying, for a bigger font or a high-DPI screen
```

Values are stored at 1x for the theme's reference font size. The header needs Dear ImGui 1.89.3 or newer. Colors that
older versions lack are wrapped in `IMGUI_VERSION_NUM` guards (and the pre-1.90.9 tab / pre-1.91.4 nav names are used
as fallbacks); `DockingPreview` / `DockingEmptyBg` are wrapped in `IMGUI_HAS_DOCK`.

Theme files (`.imtheme`) are plain text: `imtheme 1`, then `name`, `font`, `var <ImGuiStyle member> <values>` and
`color <ImGuiCol name> r g b a` lines. Unknown keys are skipped and reported, values are clamped to the editor's
ranges, files over 64 KB are rejected.

## Tests (host, no Android needed)

```
cmake -S tests -B build-tests -DCMAKE_BUILD_TYPE=Debug
cmake --build build-tests -j
ctest --test-dir build-tests --output-on-failure
```

Runs the real UI against real Dear ImGui without a renderer, under ASan + UBSan: round-trips, a parser fuzzer,
export-to-C++ then compile-and-compare (`export_check`), file handling, undo/redo, persistence, touch drag-scroll, and
a random touch/keyboard fuzzer over five screen sizes in both orientations with ImGui's own assertions enabled.

`tests/shot.cpp` is a small software rasterizer that renders the UI to image files for a visual check without a GPU.

## Layout

```
app/src/main/cpp/design.*   theme model, text format, C++ export, palette, atomic file IO   (no UI, no platform code)
app/src/main/cpp/ui.*       chrome + themed preview                                       (needs only an ImGui context)
app/src/main/cpp/main.cpp   Android entry: EGL/GLES3, ImGui backends, JNI bridge
app/src/main/java/...       MainActivity.java: soft keyboard, key characters, clipboard, share
third_party/imgui/          Dear ImGui 1.93.1, vendored (see below)
tests/                      host tests, export check, software-rasterizer screenshots
```

## Vendored Dear ImGui

`third_party/imgui` is Dear ImGui **1.93.1** taken from the `imgui-bundle` 1.93.101 source distribution on PyPI, because
GitHub was not reachable from the environment this was written in. That copy is the *docking-branch* flavour and
includes imgui-bundle's `imgui_stacklayout` module, which `imgui.cpp` calls into; `CMakeLists.txt` compiles it when it
is present. The app code only uses long-standing `ImGuiStyle` members and looks colors up by name at runtime, so it
should also build against upstream 1.93.x: pass `-DIMGUI_DIR=/path/to/imgui` (CMake) and skip the stack-layout file.
The upstream license is in `third_party/imgui/LICENSE.txt`.
