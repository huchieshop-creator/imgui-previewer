// Software-rasterises Dear ImGui draw data to PPM files so the layout can be inspected without a GPU.
// Not part of the app; a visual check only. Usage: shot OUTDIR
#include "design.h"
#include "ui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include <sys/stat.h>

struct Image {
    int w = 0, h = 0;
    std::vector<float> rgb;  // 3 floats per pixel
    void Init(int W, int H, float r, float g, float b)
    {
        w = W; h = H;
        rgb.assign((size_t)W * H * 3, 0.0f);
        for (size_t i = 0; i < (size_t)W * H; ++i) { rgb[i * 3] = r; rgb[i * 3 + 1] = g; rgb[i * 3 + 2] = b; }
    }
    void WritePPM(const std::string& path) const
    {
        std::ofstream f(path, std::ios::binary);
        f << "P6\n" << w << " " << h << "\n255\n";
        for (size_t i = 0; i < (size_t)w * h * 3; ++i) {
            const float v = std::min(1.0f, std::max(0.0f, rgb[i]));
            const unsigned char c = (unsigned char)(v * 255.0f + 0.5f);
            f.write((const char*)&c, 1);
        }
    }
};

static float Edge(float ax, float ay, float bx, float by, float px, float py) { return (bx - ax) * (py - ay) - (by - ay) * (px - ax); }

static void Raster(Image& img, const ImDrawVert* v0, const ImDrawVert* v1, const ImDrawVert* v2, const ImVec4& clip, const ImTextureData* tex)
{
    float area = Edge(v0->pos.x, v0->pos.y, v1->pos.x, v1->pos.y, v2->pos.x, v2->pos.y);
    if (area == 0.0f) return;
    const ImDrawVert *a = v0, *b = v1, *c = v2;
    if (area < 0.0f) { std::swap(b, c); area = -area; }
    const float minx = std::max(clip.x, std::min({a->pos.x, b->pos.x, c->pos.x}));
    const float maxx = std::min(clip.z, std::max({a->pos.x, b->pos.x, c->pos.x}));
    const float miny = std::max(clip.y, std::min({a->pos.y, b->pos.y, c->pos.y}));
    const float maxy = std::min(clip.w, std::max({a->pos.y, b->pos.y, c->pos.y}));
    const int x0 = std::max(0, (int)std::floor(minx)), x1 = std::min(img.w - 1, (int)std::ceil(maxx));
    const int y0 = std::max(0, (int)std::floor(miny)), y1 = std::min(img.h - 1, (int)std::ceil(maxy));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const float px = (float)x + 0.5f, py = (float)y + 0.5f;
            if (px < clip.x || px >= clip.z || py < clip.y || py >= clip.w) continue;
            const float w0 = Edge(b->pos.x, b->pos.y, c->pos.x, c->pos.y, px, py);
            const float w1 = Edge(c->pos.x, c->pos.y, a->pos.x, a->pos.y, px, py);
            const float w2 = Edge(a->pos.x, a->pos.y, b->pos.x, b->pos.y, px, py);
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            const float l0 = w0 / area, l1 = w1 / area, l2 = w2 / area;
            float r = 1, g = 1, bl = 1, al = 1;
            const float u = l0 * a->uv.x + l1 * b->uv.x + l2 * c->uv.x;
            const float vv = l0 * a->uv.y + l1 * b->uv.y + l2 * c->uv.y;
            if (tex && tex->Pixels) {
                const int tx = std::min(tex->Width - 1, std::max(0, (int)(u * (float)tex->Width)));
                const int ty = std::min(tex->Height - 1, std::max(0, (int)(vv * (float)tex->Height)));
                const unsigned char* p = (const unsigned char*)tex->Pixels + ((size_t)ty * tex->Width + tx) * tex->BytesPerPixel;
                if (tex->BytesPerPixel == 4) { r = p[0] / 255.f; g = p[1] / 255.f; bl = p[2] / 255.f; al = p[3] / 255.f; }
                else { al = p[0] / 255.f; }
            }
            auto ch = [&](int shift) {
                const float ca = (float)((a->col >> shift) & 0xFF), cb = (float)((b->col >> shift) & 0xFF), cc = (float)((c->col >> shift) & 0xFF);
                return (l0 * ca + l1 * cb + l2 * cc) / 255.0f;
            };
            r *= ch(IM_COL32_R_SHIFT); g *= ch(IM_COL32_G_SHIFT); bl *= ch(IM_COL32_B_SHIFT);
            al *= ch(IM_COL32_A_SHIFT);
            float* d = &img.rgb[((size_t)y * img.w + x) * 3];
            d[0] = r * al + d[0] * (1 - al);
            d[1] = g * al + d[1] * (1 - al);
            d[2] = bl * al + d[2] * (1 - al);
        }
    }
}

static void Render(Image& img, ImDrawData* dd)
{
    for (int n = 0; n < dd->CmdListsCount; ++n) {
        const ImDrawList* dl = dd->CmdLists[n];
        for (const ImDrawCmd& cmd : dl->CmdBuffer) {
            if (cmd.UserCallback) continue;
            ImTextureData* tex = nullptr;
            if (dd->Textures) for (ImTextureData* t : *dd->Textures) if (t->TexID == cmd.GetTexID()) tex = t;
            for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
                const ImDrawIdx* idx = dl->IdxBuffer.Data + cmd.IdxOffset + i;
                const ImDrawVert* vb = dl->VtxBuffer.Data + cmd.VtxOffset;
                Raster(img, vb + idx[0], vb + idx[1], vb + idx[2], cmd.ClipRect, tex);
            }
        }
    }
}

struct Scenario {
    const char* name;
    float       w, h, dpi;
    int         layout;      // 0 split, 1 preview, 2 editor
    int         tab;         // editor tab
    int         page;        // preview page
    int         selColor;    // -1 none
    int         preset;      // -1 keep, 0 dark, 1 light, 2 classic
    int         palette;     // -1 none, else index into kPalettes
    int         backdrop;    // 0..3
    float       previewZoom;
};

struct Pal { unsigned bg, accent, text; };
static const Pal kPalettes[] = {{0x17110F, 0xF2641E, 0xF4E9E1}, {0xF4F1EA, 0x2F6FDE, 0x1D1F24}};

static ImVec4 Hex(unsigned v) { return ImVec4(((v >> 16) & 0xFF) / 255.f, ((v >> 8) & 0xFF) / 255.f, (v & 0xFF) / 255.f, 1.f); }

static void RunScenario(const std::string& outDir, const Scenario& s)
{
    char tmpl[] = "/tmp/previewer_shot_XXXXXX";
    const std::string dir = mkdtemp(tmpl);
    {
        std::ofstream f(dir + "/prefs.txt");
        f << "uiZoom 1.15\npreviewZoom " << s.previewZoom << "\nbackdrop " << s.backdrop << "\nlayout " << s.layout << "\n";
    }
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefaultVector();
    io.DisplaySize = ImVec2(s.w, s.h);

    ui::Platform p;
    p.dataDir  = dir;
    p.dpiScale = s.dpi;
    ui::App* app = new ui::App(p);
    if (s.preset >= 0)
        app->NewFromPreset(s.preset == 0 ? design::Preset::Dark : s.preset == 1 ? design::Preset::Light : design::Preset::Classic);
    if (s.palette >= 0) {
        design::Palette pal;
        pal.bg = Hex(kPalettes[s.palette].bg); pal.accent = Hex(kPalettes[s.palette].accent); pal.text = Hex(kPalettes[s.palette].text);
        app->ApplyPaletteAsEdit(pal);
    }
    app->SelectTab(s.tab);
    app->SelectPreviewPage(s.page);
    if (s.selColor >= 0) app->SelectColor(s.selColor);

    for (int i = 0; i < 10; ++i) {
        io.DeltaTime = 1.0f / 60.0f;
        app->BeforeNewFrame();
        ImGui::NewFrame();
        app->Frame();
        ImGui::Render();
        if (ImVector<ImTextureData*>* texs = ImGui::GetDrawData()->Textures)
            for (ImTextureData* tex : *texs) {
                if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantUpdates) { tex->SetTexID((ImTextureID)1); tex->SetStatus(ImTextureStatus_OK); }
                else if (tex->Status == ImTextureStatus_WantDestroy && tex->UnusedFrames > 0) { tex->SetTexID(ImTextureID_Invalid); tex->SetStatus(ImTextureStatus_Destroyed); }
            }
    }
    Image img;
    img.Init((int)s.w, (int)s.h, 0, 0, 0);
    Render(img, ImGui::GetDrawData());
    img.WritePPM(outDir + "/" + s.name + ".ppm");
    std::printf("wrote %s (%dx%d, %d draw lists)\n", s.name, img.w, img.h, ImGui::GetDrawData()->CmdListsCount);

    delete app;
    ImGui::DestroyContext(ctx);
    if (std::system(("rm -rf '" + dir + "'").c_str()) != 0) std::fprintf(stderr, "cleanup failed for %s\n", dir.c_str());
}

int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    const std::string out = argv[1];
    mkdir(out.c_str(), 0775);
    int colorButton = -1;
    for (int i = 0; i < ImGuiCol_COUNT; ++i)
        if (std::strcmp(design::ColorName(i), "Button") == 0) colorButton = i;

    const Scenario scenarios[] = {
        // name                 w     h     dpi  lay tab pg sel          preset pal bd zoom
        {"01_portrait_colors",  1080, 2400, 2.6f, 0, 0,  0, colorButton, -1,    -1, 2, 1.0f},
        {"02_portrait_metrics", 1080, 2400, 2.6f, 0, 1,  1, -1,          -1,    -1, 0, 1.0f},
        {"03_landscape_theme",  2400, 1080, 2.6f, 0, 3,  0, -1,          -1,    -1, 2, 0.8f},
        {"04_light_overlay",    1080, 2400, 2.6f, 1, 0,  1, -1,           1,    -1, 3, 1.0f},
        {"05_ember_palette",    1080, 2400, 2.6f, 0, 2,  0, -1,          -1,     0, 2, 0.85f},
    };
    for (const Scenario& s : scenarios)
        RunScenario(out, s);
    return 0;
}
