/*
 * The Falsebound Kingdom Toolkit: the design system (tk_ui.h has the tokens and the component list).
 */
#include "tk_ui.h"

#include <imgui_internal.h>
#include <aurora/imgui.h>
#ifdef IMGUI_ENABLE_FREETYPE
#include <misc/freetype/imgui_freetype.h>
#endif

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace tk::ui {

namespace {

/* the embedded fallback UI face (third_party/fonts, Noto Sans subset, OFL) */
#include "third_party/fonts/noto_sans_regular.inc"
#include "third_party/fonts/noto_sans_semibold.inc"

constexpr ImU32 hex(unsigned v)
{
    return IM_COL32((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF, 0xFF);
}

ImU32 mixc(ImU32 a, ImU32 b, float t)
{
    auto ch = [&](int s) {
        float x = (float)((a >> s) & 0xFF), y = (float)((b >> s) & 0xFF);
        return (ImU32)std::lround(x + (y - x) * t) << s;
    };
    return ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) | ch(IM_COL32_A_SHIFT);
}

Palette make_dark()
{
    Palette p{};
    p.bg = hex(0x1F1E1C);
    p.panel = hex(0x272624);
    p.well = hex(0x171615);
    p.line = hex(0x45423D);
    p.line2 = hex(0x34322F);
    p.text = hex(0xE9E7E3);
    p.dim = hex(0xA8A49D);
    p.link = hex(0x7DADFF);
    p.accent = hex(0x2F67D0);
    p.on_accent = hex(0xFFFFFF);
    p.on_accent_dim = hex(0xDCE6FA);
    p.warn = hex(0xEBB04F);
    p.err = hex(0xF27D73);
    p.ok = hex(0x6CC892);
    p.sel = hex(0x2C3D5C);
    p.change = hex(0x5CC2BD);
    p.warn_ground = mixc(p.panel, p.warn, 0.10f);
    p.err_ground = mixc(p.panel, p.err, 0.10f);
    p.change_tint = mixc(p.well, p.change, 0.20f);
    p.ref = hex(0xD4B48C);
    p.str = hex(0xC9C28F);
    p.comment = hex(0x8E8A83);
    p.cur_line = hex(0x2E2C29);
    p.cmd = hex(0xB4A7E8);
    p.flow = hex(0xE39CC8);
    p.directive = p.text;
    p.key = hex(0x8E9BB3);
    p.num = hex(0xDBAC98);
    p.named = hex(0x86C3E6);
    p.hover = mixc(p.well, p.text, 0.09f);
    p.press = mixc(p.well, p.text, 0.16f);
    p.accent_hover = mixc(p.accent, hex(0xFFFFFF), 0.10f);
    p.accent_press = mixc(p.accent, hex(0x000000), 0.15f);
    p.row_hover = mixc(p.well, p.sel, 0.55f);
    return p;
}

Palette make_light()
{
    Palette p{};
    p.bg = hex(0xE4E5E8);
    p.panel = hex(0xF2F3F5);
    p.well = hex(0xFFFFFF);
    p.line = hex(0xB4BAC2);
    p.line2 = hex(0xDFE2E6);
    p.text = hex(0x1B1D21);
    p.dim = hex(0x515862);
    p.link = hex(0x1F5BC2);
    p.accent = hex(0x2563C9);
    p.on_accent = hex(0xFFFFFF);
    p.on_accent_dim = hex(0xDCE6FA);
    p.warn = hex(0x855508);
    p.err = hex(0xAD2828);
    p.ok = hex(0x1D6E40);
    p.sel = hex(0xD3E2FA);
    p.change = hex(0x0F7A75);
    p.warn_ground = hex(0xFBF3E4);
    p.err_ground = hex(0xFBEAEA);
    p.change_tint = mixc(p.well, p.change, 0.13f);
    p.ref = hex(0x8B5B1F);
    p.str = hex(0x6B6420);
    p.comment = hex(0x6E7480);
    p.cur_line = hex(0xEEF0F3);
    p.cmd = hex(0x5B4BA8);
    p.flow = hex(0x9C2F78);
    p.directive = p.text;
    p.key = hex(0x5F5A55);
    p.num = hex(0x8C5A50);
    p.named = hex(0x0E6A8C);
    p.hover = mixc(p.well, p.text, 0.06f);
    p.press = mixc(p.well, p.text, 0.11f);
    p.accent_hover = mixc(p.accent, hex(0x000000), 0.08f);
    p.accent_press = mixc(p.accent, hex(0x000000), 0.18f);
    p.row_hover = mixc(p.well, p.sel, 0.55f);
    return p;
}

Theme g_theme = Theme::Dark;
Palette g_pal = make_dark();
float g_scale = 1.0f;
float g_density = 1.0f;
bool g_fonts_dirty = true;
bool g_inited = false;
bool g_atlas_uploaded = false;

/* font files */
struct Face {
    std::vector<uint8_t> data;
    const uint8_t* ptr = nullptr;
    size_t size = 0;
    float real_dim = 1.33f; /* (ascender - descender) / units per em: FreeType sizes a font by that height, CSS by the em */
    bool synth_bold = false;
};
Face g_regular, g_semibold, g_mono, g_mono_bold;
std::string g_ui_name = "Segoe UI", g_mono_name = "Cascadia Mono";
ImFont* g_fonts[(int)Font::Count] = {};

uint16_t be16(const uint8_t* p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}
uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* The factor FreeType's "real dimension" size request uses: hhea ascender - descender over head unitsPerEm. */
float real_dim_of(const uint8_t* f, size_t n)
{
    if (n < 12) {
        return 1.33f;
    }
    int tables = be16(f + 4);
    uint32_t head = 0, hhea = 0;

    for (int i = 0; i < tables && 12 + (size_t)i * 16 + 16 <= n; i++) {
        const uint8_t* r = f + 12 + i * 16;
        if (std::memcmp(r, "head", 4) == 0) {
            head = be32(r + 8);
        } else if (std::memcmp(r, "hhea", 4) == 0) {
            hhea = be32(r + 8);
        }
    }
    if (head == 0 || hhea == 0 || head + 20 > n || hhea + 8 > n) {
        return 1.33f;
    }
    float upem = (float)be16(f + head + 18);
    float asc = (float)(int16_t)be16(f + hhea + 4), desc = (float)(int16_t)be16(f + hhea + 6);

    return upem > 0 && asc - desc > 0 ? (asc - desc) / upem : 1.33f;
}

bool read_file(const std::filesystem::path& p, std::vector<uint8_t>& out)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return out.size() > 12;
}

bool load_face(Face& face, const std::vector<std::filesystem::path>& candidates)
{
    for (const auto& c : candidates) {
        if (read_file(c, face.data)) {
            face.ptr = face.data.data();
            face.size = face.data.size();
            face.real_dim = real_dim_of(face.ptr, face.size);
            return true;
        }
    }
    return false;
}

void embedded_face(Face& face, const unsigned char* d, size_t n)
{
    face.data.clear();
    face.ptr = d;
    face.size = n;
    face.real_dim = real_dim_of(d, n);
}

std::filesystem::path windows_fonts()
{
#ifdef _WIN32
    wchar_t w[MAX_PATH];
    UINT n = GetWindowsDirectoryW(w, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        return std::filesystem::path(w) / "Fonts";
    }
#endif
    return std::filesystem::path("C:/Windows/Fonts");
}

std::string g_exe_dir;

void load_faces()
{
    namespace fs = std::filesystem;
    fs::path win = windows_fonts();
    fs::path own = fs::path(std::u8string(g_exe_dir.begin(), g_exe_dir.end())) / "fonts";

    if (load_face(g_regular, { win / "segoeui.ttf" }) && load_face(g_semibold, { win / "seguisb.ttf", win / "segoeuib.ttf" })) {
        g_ui_name = "Segoe UI";
    } else {
        embedded_face(g_regular, tk_noto_sans_regular, sizeof(tk_noto_sans_regular));
        embedded_face(g_semibold, tk_noto_sans_semibold, sizeof(tk_noto_sans_semibold));
        g_ui_name = "Noto Sans (embedded)";
    }
    if (load_face(g_mono, { own / "CascadiaMono-Regular.ttf" })) {
        g_mono_name = "Cascadia Mono";
        if (!load_face(g_mono_bold, { own / "CascadiaMono-Bold.ttf" })) {
            g_mono_bold = g_mono;
            g_mono_bold.ptr = g_mono_bold.data.data();
            g_mono_bold.synth_bold = true;
        }
    } else if (load_face(g_mono, { win / "CascadiaMono.ttf" })) {
        g_mono_name = "Cascadia Mono (system copy)";
        g_mono_bold = g_mono;
        g_mono_bold.ptr = g_mono_bold.data.data();
        g_mono_bold.synth_bold = true;
    } else {
        g_mono = g_regular;
        g_mono.ptr = g_mono.data.empty() ? g_regular.ptr : g_mono.data.data();
        g_mono_bold = g_semibold;
        g_mono_bold.ptr = g_mono_bold.data.empty() ? g_semibold.ptr : g_mono_bold.data.data();
        g_mono_name = "missing (fonts/CascadiaMono-Regular.ttf next to the program)";
    }
}

/* Basic Latin, Latin-1, Latin Extended-A, general punctuation (dashes, quotes, ellipsis, middle dot is Latin-1), arrows, minus. */
const ImWchar k_ranges[] = { 0x0020, 0x00FF, 0x0100, 0x017F, 0x2010, 0x205E, 0x20AC, 0x20AC, 0x2122, 0x2122, 0x2190, 0x2193,
                             0x2212, 0x2212, 0xFFFD, 0xFFFD, 0 };

ImFont* add_font(const Face& face, float css)
{
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    cfg.RasterizerDensity = g_density;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = false;
#ifdef IMGUI_ENABLE_FREETYPE
    cfg.FontBuilderFlags = ImGuiFreeTypeBuilderFlags_LightHinting | (face.synth_bold ? ImGuiFreeTypeBuilderFlags_Bold : 0);
#endif
    float size = std::round(css * g_scale * face.real_dim * 4.0f) / 4.0f;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF((void*)face.ptr, (int)face.size, size, &cfg, k_ranges);
}

void apply_colors()
{
    const Palette& p = g_pal;
    ImVec4* c = ImGui::GetStyle().Colors;
    auto S = [&](ImGuiCol i, ImU32 v) { c[i] = ImGui::ColorConvertU32ToFloat4(v); };

    S(ImGuiCol_Text, p.text);
    S(ImGuiCol_TextDisabled, p.dim);
    S(ImGuiCol_WindowBg, p.panel);
    S(ImGuiCol_ChildBg, 0);
    S(ImGuiCol_PopupBg, g_theme == Theme::Dark ? mixc(p.panel, p.text, 0.04f) : p.well);
    S(ImGuiCol_Border, p.line);
    S(ImGuiCol_BorderShadow, 0);
    S(ImGuiCol_FrameBg, p.well);
    S(ImGuiCol_FrameBgHovered, p.hover);
    S(ImGuiCol_FrameBgActive, p.press);
    S(ImGuiCol_TitleBg, p.bg);
    S(ImGuiCol_TitleBgActive, p.bg);
    S(ImGuiCol_TitleBgCollapsed, p.bg);
    S(ImGuiCol_MenuBarBg, p.bg);
    S(ImGuiCol_ScrollbarBg, 0);
    S(ImGuiCol_ScrollbarGrab, p.line);
    S(ImGuiCol_ScrollbarGrabHovered, mixc(p.line, p.dim, 0.5f));
    S(ImGuiCol_ScrollbarGrabActive, p.dim);
    S(ImGuiCol_CheckMark, p.accent);
    S(ImGuiCol_SliderGrab, p.accent);
    S(ImGuiCol_SliderGrabActive, p.accent_press);
    S(ImGuiCol_Button, p.well);
    S(ImGuiCol_ButtonHovered, p.hover);
    S(ImGuiCol_ButtonActive, p.press);
    S(ImGuiCol_Header, p.sel);
    S(ImGuiCol_HeaderHovered, p.row_hover);
    S(ImGuiCol_HeaderActive, p.sel);
    S(ImGuiCol_Separator, p.line2);
    S(ImGuiCol_SeparatorHovered, p.accent);
    S(ImGuiCol_SeparatorActive, p.accent);
    S(ImGuiCol_ResizeGrip, 0);
    S(ImGuiCol_ResizeGripHovered, with_alpha(p.accent, 0.5f));
    S(ImGuiCol_ResizeGripActive, p.accent);
    S(ImGuiCol_TabHovered, p.hover);
    S(ImGuiCol_Tab, p.bg);
    S(ImGuiCol_TabSelected, p.panel);
    S(ImGuiCol_TabSelectedOverline, p.accent);
    S(ImGuiCol_TabDimmed, p.bg);
    S(ImGuiCol_TabDimmedSelected, p.panel);
    S(ImGuiCol_TabDimmedSelectedOverline, p.line);
    S(ImGuiCol_DockingPreview, with_alpha(p.accent, 0.6f));
    S(ImGuiCol_DockingEmptyBg, p.bg);
    S(ImGuiCol_PlotLines, p.dim);
    S(ImGuiCol_PlotLinesHovered, p.accent);
    S(ImGuiCol_PlotHistogram, p.accent);
    S(ImGuiCol_PlotHistogramHovered, p.accent_hover);
    S(ImGuiCol_TableHeaderBg, p.panel);
    S(ImGuiCol_TableBorderStrong, p.line);
    S(ImGuiCol_TableBorderLight, p.line2);
    S(ImGuiCol_TableRowBg, 0);
    S(ImGuiCol_TableRowBgAlt, with_alpha(p.text, 0.025f));
    S(ImGuiCol_TextLink, p.link);
    S(ImGuiCol_TextSelectedBg, g_theme == Theme::Dark ? mixc(p.sel, p.accent, 0.35f) : p.sel);
    S(ImGuiCol_DragDropTarget, p.accent);
    S(ImGuiCol_NavCursor, g_theme == Theme::Dark ? mixc(p.accent, p.link, 0.35f) : p.accent);
    S(ImGuiCol_NavWindowingHighlight, p.accent);
    S(ImGuiCol_NavWindowingDimBg, IM_COL32(0, 0, 0, 90));
    S(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, g_theme == Theme::Dark ? 120 : 70));
}

void apply_sizes()
{
    ImGuiStyle& s = ImGui::GetStyle();
    ImGuiStyle d; /* defaults, then the system's sizes at 100 %, then scaled */
    float body = 13.0f * g_regular.real_dim;

    d.WindowPadding = ImVec2(12, 12);
    d.FramePadding = ImVec2(9, std::max(2.0f, std::floor((27.0f - body) * 0.5f)));
    d.ItemSpacing = ImVec2(8, 7);
    d.ItemInnerSpacing = ImVec2(6, 6);
    d.CellPadding = ImVec2(8, 3);
    d.IndentSpacing = 18;
    d.ScrollbarSize = 11;
    d.GrabMinSize = 10;
    d.WindowRounding = 4;
    d.ChildRounding = 4;
    d.FrameRounding = 4;
    d.PopupRounding = 4;
    d.ScrollbarRounding = 6;
    d.GrabRounding = 3;
    d.TabRounding = 4;
    d.WindowBorderSize = 1;
    d.ChildBorderSize = 1;
    d.PopupBorderSize = 1;
    d.FrameBorderSize = 1;
    d.TabBorderSize = 0;
    d.SeparatorTextBorderSize = 1;
    d.SeparatorTextPadding = ImVec2(0, 3);
    d.DisabledAlpha = 0.5f;
    d.WindowMenuButtonPosition = ImGuiDir_None;
    d.WindowTitleAlign = ImVec2(0.0f, 0.5f);
    d.ScaleAllSizes(g_scale);
    std::memcpy(d.Colors, s.Colors, sizeof(d.Colors));
    s = d;
    apply_colors();
}

void rebuild_fonts()
{
    ImGuiIO& io = ImGui::GetIO();

    io.Fonts->Clear();
    g_fonts[(int)Font::Body] = add_font(g_regular, 13.0f);
    g_fonts[(int)Font::BodyBold] = add_font(g_semibold, 13.0f);
    g_fonts[(int)Font::Caption] = add_font(g_regular, 12.0f);
    g_fonts[(int)Font::CaptionBold] = add_font(g_semibold, 12.0f);
    g_fonts[(int)Font::FrameTitle] = add_font(g_semibold, 12.5f);
    g_fonts[(int)Font::Title] = add_font(g_semibold, 18.0f);
    g_fonts[(int)Font::Mono] = add_font(g_mono, 12.5f);
    g_fonts[(int)Font::MonoBold] = add_font(g_mono_bold, 12.5f);
    g_fonts[(int)Font::MonoCaption] = add_font(g_mono, 12.0f);
    io.FontDefault = g_fonts[(int)Font::Body];
    if (g_atlas_uploaded) {
        /* A rebuild while the program runs: Aurora draws the previous frame on its render thread, so the backend's font texture must not
         * be recreated under it. The new atlas goes up as a texture of its own (the old one stays alive). */
        unsigned char* px8 = nullptr;
        int w = 0, h = 0, bpp = 0;
        io.Fonts->Build();
        io.Fonts->GetTexDataAsRGBA32(&px8, &w, &h, &bpp);
        io.Fonts->SetTexID(aurora_imgui_add_texture((uint32_t)w, (uint32_t)h, px8));
    }
    g_atlas_uploaded = true; /* the first atlas is uploaded by the backend at the first frame */
    apply_sizes();
    g_fonts_dirty = false;
}

/* ---- frames ---- */
struct FrameState {
    std::string title, sub;
    ImU32 sub_col = 0;
    ImVec2 p0;
    float w = 0, head_h = 0, border_y = 0, top_pad = 0, bottom = 0;
    float hdr_x0 = 0, hdr_x1 = 0;
    bool has_header = false, autosize = false;
    ImGuiWindow* parent = nullptr;
};
std::vector<FrameState> g_frames;

/* An item of the toolbar's left part that did not fit: it is listed in the "More" menu instead (the item's id answers a pick there on
 * the next frame). */
struct ToolbarOverflow {
    ImGuiID id = 0;
    std::string label, shortcut, tip, caption;
    bool enabled = true, check = false, checked = false;
};

/* The toolbar row degrades in steps when its left part and the right end (secondary actions and the primary) do not fit in one row:
 * level 0 everything, level 1 without the cluster captions and the shortcuts inside buttons, level 2 also the trailing items in a
 * "More" menu. The widths it decides on are natural widths (as at level 0), summed every frame whatever the level, so it never sticks. */
struct ToolbarState {
    bool active = false; /* between toolbar_begin and toolbar_end */
    bool first = true;
    bool right = false;
    ImGuiID right_id = 0;
    float right_x = 0;
    int level = 0;
    float limit = FLT_MAX;      /* level 2: screen x the left part's items must end before */
    float acc = 0, acc_cap = 0; /* this frame's natural width of the left part, and of its captions */
    bool overflowing = false;
    std::string caption;        /* the current cluster's caption (the More menu's headings) */
    std::vector<ToolbarOverflow> more;
    ImGuiID more_id = 0;
};
ToolbarState g_tb;
ImGuiID g_tb_pick = 0; /* an item picked in the More menu: its button returns true on the next frame */

struct PropsState {
    PropsLook look = PropsLook::Dim;
    bool open = false;
};
std::vector<PropsState> g_props;

/* rich text */
struct Run {
    Font f;
    ImU32 col;
    std::string s;
};

std::vector<Run> parse_rich(const std::string& m, Font base, ImU32 col)
{
    std::vector<Run> out;
    Font bold = base == Font::Caption ? Font::CaptionBold : Font::BodyBold;
    Font mono = base == Font::Caption ? Font::MonoCaption : Font::Mono;
    bool b = false, mo = false, di = false;
    std::string cur;
    auto flush = [&]() {
        if (!cur.empty()) {
            /* bold on a dim base (status bar, captions) takes the text colour: it is the part that matters */
            ImU32 c = di ? g_pal.dim : (b && !mo && col == g_pal.dim) ? g_pal.text : col;
            out.push_back({ mo ? mono : b ? bold : base, c, cur });
            cur.clear();
        }
    };
    for (size_t i = 0; i < m.size(); i++) {
        if (!mo && m.compare(i, 2, "**") == 0) {
            flush();
            b = !b;
            i++;
        } else if (!mo && m.compare(i, 2, "~~") == 0) {
            flush();
            di = !di;
            i++;
        } else if (m[i] == '`') {
            flush();
            mo = !mo;
        } else {
            cur += m[i];
        }
    }
    flush();
    return out;
}

/* Lays the runs out from `origin`; draws when dl != null. Returns the size. */
ImVec2 layout_rich(const std::vector<Run>& runs, Font base, float wrap_x, ImVec2 origin, ImDrawList* dl)
{
    ImFont* bf = font(base);
    float line_h = bf->FontSize;
    float x = origin.x, y = origin.y, max_x = origin.x;
    bool line_start = true;

    for (const Run& r : runs) {
        ImFont* f = font(r.f);
        float fs = f->FontSize;
        float dy = std::round(bf->Ascent - f->Ascent);
        size_t p = 0;

        while (p < r.s.size()) {
            if (r.s[p] == '\n') {
                x = origin.x;
                y += line_h;
                line_start = true;
                p++;
                continue;
            }
            /* a word and its trailing spaces */
            size_t q = p;
            while (q < r.s.size() && r.s[q] != ' ' && r.s[q] != '\n') {
                q++;
            }
            size_t word_end = q;
            while (q < r.s.size() && r.s[q] == ' ') {
                q++;
            }
            const char* a = r.s.c_str() + p;
            float ww = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, a, r.s.c_str() + word_end).x;
            float wt = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, a, r.s.c_str() + q).x;

            if (wrap_x > 0 && !line_start && x + ww > wrap_x) {
                x = origin.x;
                y += line_h;
                line_start = true;
                if (word_end == p) { /* only spaces: drop them at the line start */
                    p = q;
                    continue;
                }
            }
            if (dl != nullptr) {
                dl->AddText(f, fs, ImVec2(std::round(x), y + dy), r.col, a, r.s.c_str() + q);
            }
            max_x = std::max(max_x, x + ww);
            x += wt;
            line_start = false;
            p = q;
        }
    }
    return ImVec2(max_x - origin.x, y + line_h - origin.y);
}

void draw_check(ImDrawList* dl, ImVec2 o, float s, ImU32 col, float th)
{
    ImVec2 pts[3] = { ImVec2(o.x + 3.0f * s, o.y + 8.5f * s), ImVec2(o.x + 6.2f * s, o.y + 11.7f * s), ImVec2(o.x + 13.0f * s, o.y + 4.8f * s) };
    dl->AddPolyline(pts, 3, col, ImDrawFlags_None, th);
}

} // namespace

/* ---- tokens ---------------------------------------------------------------------------------------------------------------- */

const Palette& pal()
{
    return g_pal;
}

Theme theme()
{
    return g_theme;
}

void set_theme(Theme t)
{
    g_theme = t;
    g_pal = t == Theme::Dark ? make_dark() : make_light();
    if (g_inited) {
        apply_colors();
    }
}

ImVec4 v4(ImU32 c)
{
    return ImGui::ColorConvertU32ToFloat4(c);
}

ImU32 mix(ImU32 a, ImU32 b, float t)
{
    return mixc(a, b, t);
}

ImU32 with_alpha(ImU32 c, float a)
{
    return (c & ~IM_COL32_A_MASK) | ((ImU32)std::lround(255.0f * std::clamp(a, 0.0f, 1.0f)) << IM_COL32_A_SHIFT);
}

/* ---- scale and fonts ------------------------------------------------------------------------------------------------------- */

float px(float css)
{
    return css * g_scale;
}

float scale()
{
    return g_scale;
}

void set_scale(float s)
{
    s = std::clamp(s, 0.75f, 2.0f);
    if (s != g_scale) {
        g_scale = s;
        g_fonts_dirty = true;
    }
}

ImFont* font(Font f)
{
    ImFont* r = g_fonts[(int)f];
    return r != nullptr ? r : ImGui::GetFont();
}

void init(const std::string& exe_dir)
{
    g_exe_dir = exe_dir;
    load_faces();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigNavCursorVisibleAuto = true;
    g_inited = true;
    rebuild_fonts();
}

void before_frame()
{
    if (!g_inited) {
        return;
    }
    float d = ImGui::GetIO().DisplayFramebufferScale.x;
    d = d > 0.5f ? std::min(d, 4.0f) : 1.0f;
    if (std::fabs(d - g_density) > 0.01f) {
        g_density = d;
        g_fonts_dirty = true;
    }
    if (g_fonts_dirty) {
        rebuild_fonts();
    }
}

const char* ui_face_name()
{
    return g_ui_name.c_str();
}

const char* mono_face_name()
{
    return g_mono_name.c_str();
}

/* ---- icons ----------------------------------------------------------------------------------------------------------------- */

void draw_icon(ImDrawList* dl, Icon ic, ImVec2 o, float size, ImU32 col)
{
    float s = size / 16.0f;
    float th = std::max(1.0f, 1.7f * s);
    auto P = [&](float x, float y) { return ImVec2(o.x + x * s, o.y + y * s); };
    auto dot = [&](float x, float y) { dl->AddCircleFilled(P(x, y), th * 0.62f, col, 8); };

    switch (ic) {
    case Icon::Check:
        draw_check(dl, o, s, col, std::max(1.0f, 1.8f * s));
        break;
    case Icon::Warning: {
        ImVec2 t[3] = { P(8, 2.2f), P(14.3f, 13.5f), P(1.7f, 13.5f) };
        dl->AddPolyline(t, 3, col, ImDrawFlags_Closed, th);
        dl->AddLine(P(8, 6.6f), P(8, 9.6f), col, th);
        dot(8, 11.8f);
        break;
    }
    case Icon::Info:
        dl->AddCircle(P(8, 8), 6.0f * s, col, 20, th);
        dl->AddLine(P(8, 7.4f), P(8, 11.2f), col, th);
        dot(8, 5.0f);
        break;
    case Icon::Error:
        dl->AddCircle(P(8, 8), 6.0f * s, col, 20, th);
        dl->AddLine(P(5.9f, 5.9f), P(10.1f, 10.1f), col, th);
        dl->AddLine(P(10.1f, 5.9f), P(5.9f, 10.1f), col, th);
        break;
    case Icon::Superseded:
        dl->AddCircle(P(8, 8), 6.0f * s, col, 20, th);
        dl->AddLine(P(5.2f, 8), P(10.8f, 8), col, th);
        break;
    case Icon::ChevronDown: {
        ImVec2 t[3] = { P(4, 6.2f), P(8, 10.2f), P(12, 6.2f) };
        dl->AddPolyline(t, 3, col, ImDrawFlags_None, std::max(1.0f, 1.8f * s));
        break;
    }
    case Icon::ChevronRight: {
        ImVec2 t[3] = { P(6.2f, 4), P(10.2f, 8), P(6.2f, 12) };
        dl->AddPolyline(t, 3, col, ImDrawFlags_None, std::max(1.0f, 1.8f * s));
        break;
    }
    case Icon::ChevronLeft: {
        ImVec2 t[3] = { P(9.8f, 4), P(5.8f, 8), P(9.8f, 12) };
        dl->AddPolyline(t, 3, col, ImDrawFlags_None, std::max(1.0f, 1.8f * s));
        break;
    }
    case Icon::ChevronUp: {
        ImVec2 t[3] = { P(4, 9.8f), P(8, 5.8f), P(12, 9.8f) };
        dl->AddPolyline(t, 3, col, ImDrawFlags_None, std::max(1.0f, 1.8f * s));
        break;
    }
    case Icon::Undo:
    case Icon::Redo: {
        bool r = ic == Icon::Redo;
        auto X = [&](float x) { return r ? 16.0f - x : x; };
        ImVec2 head[3] = { P(X(6), 3.5f), P(X(2.8f), 6.7f), P(X(6), 9.9f) };
        dl->AddPolyline(head, 3, col, ImDrawFlags_None, th);
        dl->PathLineTo(P(X(3), 6.7f));
        dl->PathLineTo(P(X(9.5f), 6.7f));
        if (!r) {
            dl->PathArcTo(P(9.5f, 10.3f), 3.6f * s, -IM_PI * 0.5f, IM_PI * 0.5f, 12);
        } else {
            dl->PathArcTo(P(6.5f, 10.3f), 3.6f * s, -IM_PI * 0.5f, -IM_PI * 1.5f, 12);
        }
        dl->PathLineTo(P(X(7.5f), 13.9f));
        dl->PathStroke(col, ImDrawFlags_None, th);
        break;
    }
    case Icon::Search:
        dl->AddCircle(P(7, 7), 4.6f * s, col, 18, th);
        dl->AddLine(P(10.4f, 10.4f), P(13.8f, 13.8f), col, th);
        break;
    case Icon::Close:
        dl->AddLine(P(4, 4), P(12, 12), col, th);
        dl->AddLine(P(12, 4), P(4, 12), col, th);
        break;
    }
}

void icon(Icon ic, ImU32 col, float size)
{
    float sz = size > 0 ? size : px(13);
    float lh = ImGui::GetTextLineHeight();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    float off = w->DC.CurrLineTextBaseOffset > 0 ? w->DC.CurrLineTextBaseOffset : 0.0f;

    ImGui::ItemSize(ImVec2(sz, lh), off);
    ImRect bb(p, ImVec2(p.x + sz, p.y + off + lh));
    if (!ImGui::ItemAdd(bb, 0)) {
        return;
    }
    draw_icon(w->DrawList, ic, ImVec2(p.x, std::round(p.y + off + (lh - sz) * 0.5f)), sz, col);
}

/* ---- text ------------------------------------------------------------------------------------------------------------------- */

void text_dim(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ImGui::PushStyleColor(ImGuiCol_Text, g_pal.dim);
    ImGui::TextV(fmt, ap);
    ImGui::PopStyleColor();
    va_end(ap);
}

void text_mono(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ImGui::PushFont(font(Font::Mono));
    ImGui::TextV(fmt, ap);
    ImGui::PopFont();
    va_end(ap);
}

void text_colored(ImU32 col, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextV(fmt, ap);
    ImGui::PopStyleColor();
    va_end(ap);
}

ImVec2 rich(const std::string& markup, float wrap_w, Font base, ImU32 col)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return ImVec2(0, 0);
    }
    std::vector<Run> runs = parse_rich(markup, base, col != 0 ? col : g_pal.text);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float off = w->DC.CurrLineTextBaseOffset;
    p.y += off;
    float wrap_x = wrap_w < 0 ? -1.0f : wrap_w > 0 ? p.x + wrap_w : p.x + std::max(1.0f, ImGui::GetContentRegionAvail().x);
    ImVec2 sz = layout_rich(runs, base, wrap_x, p, nullptr);

    ImGui::ItemSize(sz, 0.0f);
    ImRect bb(p, ImVec2(p.x + sz.x, p.y + sz.y));
    if (ImGui::ItemAdd(bb, 0)) {
        layout_rich(runs, base, wrap_x, p, w->DrawList);
    }
    return sz;
}

bool link(const char* label, const char* tip)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return false;
    }
    ImGuiID id = w->GetID(label);
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImVec2 ts = ImGui::CalcTextSize(label, end);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float off = w->DC.CurrLineTextBaseOffset;
    ImRect bb(ImVec2(p.x, p.y + off), ImVec2(p.x + ts.x, p.y + off + ts.y));

    ImGui::ItemSize(ts, off);
    if (!ImGui::ItemAdd(bb, id)) {
        return false;
    }
    bool hovered, held;
    bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
    bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    ImU32 col = disabled ? g_pal.dim : g_pal.link;

    w->DrawList->AddText(bb.Min, col, label, end);
    if (hovered && !disabled) {
        float y = std::floor(bb.Max.y - 1.0f) + 0.5f;
        w->DrawList->AddLine(ImVec2(bb.Min.x, y), ImVec2(bb.Max.x, y), col, 1.0f);
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    ImGui::RenderNavCursor(bb, id);
    if (tip != nullptr) {
        tooltip(tip);
    }
    return pressed;
}

ImU32 status_color(Status s)
{
    switch (s) {
    case Status::Ok:
        return g_pal.ok;
    case Status::Warn:
        return g_pal.warn;
    case Status::Error:
        return g_pal.err;
    case Status::Changed:
        return g_pal.change;
    default:
        return g_pal.dim;
    }
}

void status(Status s, const char* text)
{
    Icon ic = s == Status::Ok ? Icon::Check : s == Status::Warn ? Icon::Warning : s == Status::Error ? Icon::Error
            : s == Status::Superseded                          ? Icon::Superseded
            : s == Status::Changed                             ? Icon::Check
                                                               : Icon::Info;
    ImU32 col = status_color(s);
    bool strong = s == Status::Ok || s == Status::Warn || s == Status::Error || s == Status::Changed;

    ImGui::BeginGroup();
    icon(ic, col);
    ImGui::SameLine(0, px(5));
    ImGui::PushFont(font(strong ? Font::BodyBold : Font::Body));
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::EndGroup();
}

/* ---- controls --------------------------------------------------------------------------------------------------------------- */

namespace {

struct BtnLook {
    ImU32 bg, border, text, kb;
};

BtnLook button_look(ButtonFlags flags, bool hovered, bool held, bool disabled)
{
    const Palette& p = g_pal;
    BtnLook l{ p.well, p.line, p.text, p.dim };

    if (disabled) {
        /* as the boards' .dis: no fill, the outline and the dim text at 60 % (so a ghost button never reads as a disabled one) */
        l.bg = 0;
        l.border = with_alpha(p.line, 0.6f);
        l.text = with_alpha(p.dim, 0.6f);
        l.kb = l.text;
        return l;
    }
    if (flags & Button_Primary) {
        l.bg = held ? p.accent_press : hovered ? p.accent_hover : p.accent;
        l.border = l.bg;
        l.text = p.on_accent;
        l.kb = p.on_accent_dim;
    } else if (flags & Button_Danger) {
        l.bg = held ? with_alpha(p.err, 0.22f) : hovered ? with_alpha(p.err, 0.12f) : 0;
        l.border = p.err;
        l.text = p.err;
    } else if (flags & Button_Ghost) {
        /* an outline button: no fill until hovered, a firmer outline than a plain button's so it never reads as a grey block */
        l.bg = held ? p.press : hovered ? p.hover : 0;
        l.border = mixc(p.line, p.dim, hovered ? 0.6f : 0.35f);
    } else {
        l.bg = held ? p.press : hovered ? p.hover : p.well;
        if (hovered) {
            l.border = mixc(p.line, p.dim, 0.45f);
        }
    }
    return l;
}

ImVec2 button_padding(ButtonFlags flags)
{
    if (flags & Button_Large) {
        return ImVec2(px(14), px(6));
    }
    if (flags & Button_Small) {
        return ImVec2(px(7), px(1));
    }
    return ImVec2(px(9), ImGui::GetStyle().FramePadding.y);
}

void add_rect_px(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float rounding, ImDrawFlags fl = 0)
{
    /* 1 px borders on the pixel grid */
    dl->AddRect(ImVec2(std::floor(a.x) + 0.5f, std::floor(a.y) + 0.5f), ImVec2(std::floor(b.x) - 0.5f, std::floor(b.y) - 0.5f), col, rounding, fl, 1.0f);
}

} // namespace

namespace {
float g_next_button_w = 0;

/* ---- the toolbar's overflow (see ToolbarState) ---- */

/* A pick in the More menu on the last frame for this item: true once. */
bool tb_take_pick(ImGuiID id)
{
    if (g_tb_pick != 0 && g_tb_pick == id) {
        g_tb_pick = 0;
        return true;
    }
    return false;
}

void tb_more_button();

/* In the toolbar's left part: counts the item's natural width `w`; at level 2 decides whether it still fits. True: the item goes to
 * the More menu and the caller does not draw it. */
bool tb_overflow(float w)
{
    if (!g_tb.active || g_tb.right) {
        return false;
    }
    g_tb.acc += w + px(4);
    if (g_tb.level < 2) {
        return false;
    }
    if (!g_tb.overflowing && ImGui::GetCursorScreenPos().x + w > g_tb.limit) {
        g_tb.overflowing = true;
        tb_more_button();
    }
    return g_tb.overflowing;
}

void tb_more_add(ImGuiID id, const char* label, const char* shortcut, const char* tip, bool enabled, bool check = false, bool checked = false)
{
    ToolbarOverflow o;
    o.id = id;
    o.label.assign(label, ImGui::FindRenderedTextEnd(label));
    if (shortcut != nullptr) {
        o.shortcut = shortcut;
    }
    if (tip != nullptr) {
        o.tip = tip;
    }
    o.caption = g_tb.caption;
    o.enabled = enabled && (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) == 0;
    o.check = check;
    o.checked = checked;
    g_tb.more.push_back(std::move(o));
}

float tb_more_width()
{
    return button_width("More") + std::round(px(16));
}

ImRect g_tb_more_rect;

void tb_more_button()
{
    const bool was = g_tb.active;
    g_tb.active = false; /* the More button itself is not an item that can overflow */
    float bw = tb_more_width();
    set_next_button_width(bw);
    ImVec2 p = ImGui::GetCursorScreenPos();
    /* drawn from inside the first item that did not fit, which may be a disabled one: the More button itself never is */
    ImGui::PushItemFlag(ImGuiItemFlags_Disabled, false);
    if (button("More##tbmore", 0, nullptr, "The tools that do not fit in this row")) {
        ImGui::OpenPopupEx(g_tb.more_id);
    }
    ImGui::PopItemFlag();
    g_tb_more_rect = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    float is = px(12), h = ImGui::GetItemRectSize().y;
    draw_icon(ImGui::GetWindowDrawList(), Icon::ChevronDown, ImVec2(std::round(p.x + bw - is - px(8)), std::round(p.y + (h - is) * 0.5f)), is,
              ImGui::IsItemHovered() ? g_pal.text : g_pal.dim);
    ImGui::SameLine();
    g_tb.active = was;
}

/* The More menu: every item that did not fit, under its cluster's caption; a pick reaches the item on the next frame. */
void tb_more_menu()
{
    if (g_tb.more.empty()) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(g_tb_more_rect.Min.x, g_tb_more_rect.Max.y + px(2)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupEx(g_tb.more_id, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }
    /* the clusters' captions as headings only when the menu holds more than one cluster */
    bool several = false;
    for (const ToolbarOverflow& o : g_tb.more) {
        several = several || o.caption != g_tb.more.front().caption;
    }
    std::string cap = "\x01";
    for (const ToolbarOverflow& o : g_tb.more) {
        if (several && o.caption != cap) {
            if (cap != "\x01") {
                ImGui::Separator();
            }
            cap = o.caption;
            if (!cap.empty()) {
                ImGui::PushFont(font(Font::Caption));
                ImGui::TextColored(v4(g_pal.dim), "%s", cap.c_str());
                ImGui::PopFont();
            }
        }
        ImGui::PushID((int)o.id);
        if (ImGui::MenuItem(o.label.c_str(), o.shortcut.empty() ? nullptr : o.shortcut.c_str(), o.check && o.checked, o.enabled)) {
            g_tb_pick = o.id;
        }
        if (!o.tip.empty()) {
            tooltip(o.tip.c_str());
        }
        ImGui::PopID();
    }
    ImGui::EndPopup();
}

/* "Undo (Ctrl+Z)" -> "Undo" and "Ctrl+Z" (an icon button's name in the More menu). */
void split_tip(const char* tip, std::string& label, std::string& shortcut)
{
    label = tip != nullptr ? tip : "";
    shortcut.clear();
    size_t o = label.rfind(" (");
    if (o != std::string::npos && label.back() == ')' && label.find("Ctrl", o) != std::string::npos) {
        shortcut = label.substr(o + 2, label.size() - o - 3);
        label.erase(o);
    }
}
} // namespace

float toolbar_room()
{
    if (!g_tb.active || g_tb.right || g_tb.level < 2) {
        return FLT_MAX;
    }
    return g_tb.overflowing ? 0.0f : g_tb.limit - ImGui::GetCursorScreenPos().x;
}

void toolbar_natural(float w)
{
    if (g_tb.active && !g_tb.right) {
        g_tb.acc += w + px(4);
    }
}

int toolbar_level()
{
    return g_tb.active ? g_tb.level : 0;
}

void set_next_button_width(float w)
{
    g_next_button_w = w;
}

bool begin_combo(const char* id, const char* preview, float width)
{
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = ImGui::GetFrameHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList(); /* this window's, also when the popup opens */
    float is = px(12);
    /* the preview cut with an ellipsis before the chevron (a narrow column or a large text size), never under it */
    const std::string shown = fit(preview != nullptr ? preview : "", width - ImGui::GetStyle().FramePadding.x * 2.0f - is - px(9) - px(2));

    ImGui::SetNextItemWidth(width);
    bool open = ImGui::BeginCombo(id, shown.c_str(), ImGuiComboFlags_NoArrowButton);
    if (!open && shown != (preview != nullptr ? preview : "")) {
        tooltip(preview);
    }
    draw_icon(dl, Icon::ChevronDown, ImVec2(std::round(p.x + width - is - px(9)), std::round(p.y + (h - is) * 0.5f)), is, g_pal.dim);
    return open;
}

float button_width(const char* label, ButtonFlags flags, const char* shortcut)
{
    ImFont* f = font((flags & Button_Primary) ? Font::BodyBold : Font::Body);
    const char* end = ImGui::FindRenderedTextEnd(label);
    float w = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, label, end).x;

    if (shortcut != nullptr) {
        ImFont* c = font(Font::Caption);
        w += px(6) + c->CalcTextSizeA(c->FontSize, FLT_MAX, 0, shortcut).x;
    }
    return std::round(w + button_padding(flags).x * 2.0f + 2.0f);
}

bool button(const char* label, ButtonFlags flags, const char* shortcut, const char* tip, bool enabled)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return false;
    }
    if (!enabled) {
        ImGui::BeginDisabled();
    }
    ImGuiID id = w->GetID(label);
    if (g_tb.active && !g_tb.right) {
        if (tb_overflow(std::max(button_width(label, flags, shortcut), std::round(g_next_button_w)))) {
            g_next_button_w = 0;
            tb_more_add(id, label, shortcut, tip, enabled);
            if (!enabled) {
                ImGui::EndDisabled();
            }
            return tb_take_pick(id);
        }
        if (g_tb.level >= 1) {
            shortcut = nullptr; /* a narrow row: the shortcut stays in the tooltip */
        }
    }
    const bool picked = tb_take_pick(id);
    ImFont* f = font((flags & Button_Primary) ? Font::BodyBold : Font::Body);
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImVec2 pad = button_padding(flags);
    float lw = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, label, end).x;
    float h = std::round(font(Font::Body)->FontSize + pad.y * 2.0f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float bw = std::max(button_width(label, flags, shortcut), std::round(g_next_button_w));
    g_next_button_w = 0;
    ImRect bb(p, ImVec2(p.x + bw, p.y + h));

    ImGui::ItemSize(bb.GetSize(), pad.y);
    bool pressed = false;
    if (ImGui::ItemAdd(bb, id)) {
        bool hovered, held;
        bool disabled = !enabled || (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
        pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
        BtnLook l = button_look(flags, hovered, held, disabled);
        ImDrawList* dl = w->DrawList;
        float r = ImGui::GetStyle().FrameRounding;

        if (l.bg != 0) {
            dl->AddRectFilled(bb.Min, bb.Max, l.bg, r);
        }
        if (!(flags & Button_Primary) || disabled) {
            add_rect_px(dl, bb.Min, bb.Max, l.border, r);
        }
        float tx = bb.Min.x + pad.x + 1.0f, ty = std::round(bb.Min.y + (h - f->FontSize) * 0.5f);
        dl->AddText(f, f->FontSize, ImVec2(tx, ty), l.text, label, end);
        if (shortcut != nullptr) {
            ImFont* c = font(Font::Caption);
            float cy = ty + std::round(f->Ascent - c->Ascent);
            dl->AddText(c, c->FontSize, ImVec2(tx + lw + px(6), cy), l.kb, shortcut);
        }
        ImGui::RenderNavCursor(bb, id);
    }
    if (tip != nullptr) {
        tooltip(tip);
    }
    if (!enabled) {
        ImGui::EndDisabled();
    }
    return pressed || (picked && enabled);
}

bool icon_button(const char* id_str, Icon ic, const char* tip, bool enabled, ButtonFlags flags)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return false;
    }
    if (!enabled) {
        ImGui::BeginDisabled();
    }
    ImGuiID id = w->GetID(id_str);
    float h = ImGui::GetFrameHeight();
    if (g_tb.active && !g_tb.right && tb_overflow(std::round(h))) {
        std::string l, sc;
        split_tip(tip, l, sc);
        tb_more_add(id, l.c_str(), sc.empty() ? nullptr : sc.c_str(), nullptr, enabled);
        if (!enabled) {
            ImGui::EndDisabled();
        }
        return tb_take_pick(id);
    }
    const bool picked = tb_take_pick(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImRect bb(p, ImVec2(p.x + std::round(h), p.y + h));

    ImGui::ItemSize(bb.GetSize(), ImGui::GetStyle().FramePadding.y);
    bool pressed = false;
    if (ImGui::ItemAdd(bb, id)) {
        bool hovered, held;
        bool disabled = !enabled || (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
        pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
        BtnLook l = button_look(flags, hovered, held, disabled);
        float r = ImGui::GetStyle().FrameRounding;

        if (l.bg != 0) {
            w->DrawList->AddRectFilled(bb.Min, bb.Max, l.bg, r);
        }
        add_rect_px(w->DrawList, bb.Min, bb.Max, l.border, r);
        float is = px(14);
        draw_icon(w->DrawList, ic, ImVec2(std::round(bb.Min.x + (bb.GetWidth() - is) * 0.5f), std::round(bb.Min.y + (h - is) * 0.5f)), is, l.text);
        ImGui::RenderNavCursor(bb, id);
    }
    if (tip != nullptr) {
        tooltip(tip);
    }
    if (!enabled) {
        ImGui::EndDisabled();
    }
    return pressed || (picked && enabled);
}

int split_button(const char* label, const char* const* items, int n, const char* chevron_tip, bool enabled, const bool* dis_items,
                 const char* const* item_hints)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return -1;
    }
    int result = -1;
    if (!enabled) {
        ImGui::BeginDisabled();
    }
    ImGui::PushID(label);
    ImFont* f = font(Font::Body);
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImVec2 pad = button_padding(0);
    float h = std::round(f->FontSize + pad.y * 2.0f);
    float mw = button_width(label, 0, nullptr), cw = std::round(px(26));
    if (g_tb.active && !g_tb.right) {
        ImGuiID mid = w->GetID("##main");
        auto item_id = [&](int i) { return w->GetID(i); };
        if (tb_overflow(mw + cw)) {
            tb_more_add(mid, label, nullptr, nullptr, enabled);
            for (int i = 0; i < n; i++) {
                tb_more_add(item_id(i), items[i], nullptr, item_hints != nullptr ? item_hints[i] : nullptr, enabled && (dis_items == nullptr || !dis_items[i]));
            }
        } else {
            mid = 0;
        }
        if (tb_take_pick(w->GetID("##main"))) {
            result = 0;
        }
        for (int i = 0; i < n; i++) {
            if (tb_take_pick(item_id(i))) {
                result = i + 1;
            }
        }
        if (mid != 0) {
            ImGui::PopID();
            if (!enabled) {
                ImGui::EndDisabled();
            }
            return result;
        }
    }
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImRect a(p, ImVec2(p.x + mw, p.y + h)), b(ImVec2(p.x + mw, p.y), ImVec2(p.x + mw + cw, p.y + h));
    ImRect all(a.Min, b.Max);
    float r = ImGui::GetStyle().FrameRounding;
    ImDrawList* dl = w->DrawList;

    ImGui::ItemSize(all.GetSize(), pad.y);
    ImGuiID ida = w->GetID("##main"), idb = w->GetID("##more");
    if (ImGui::ItemAdd(a, ida)) {
        bool hv, hd;
        bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
        if (ImGui::ButtonBehavior(a, ida, &hv, &hd)) {
            result = 0;
        }
        BtnLook l = button_look(0, hv, hd, disabled);
        if (l.bg != 0) {
            dl->AddRectFilled(a.Min, a.Max, l.bg, r, ImDrawFlags_RoundCornersLeft);
        }
        dl->AddText(f, f->FontSize, ImVec2(a.Min.x + pad.x + 1.0f, std::round(a.Min.y + (h - f->FontSize) * 0.5f)), l.text, label, end);
        ImGui::RenderNavCursor(a, ida);
    }
    if (ImGui::ItemAdd(b, idb)) {
        bool hv, hd;
        bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
        if (ImGui::ButtonBehavior(b, idb, &hv, &hd)) {
            ImGui::OpenPopup("##splitmenu");
        }
        BtnLook l = button_look(0, hv, hd, disabled);
        if (l.bg != 0) {
            dl->AddRectFilled(b.Min, b.Max, l.bg, r, ImDrawFlags_RoundCornersRight);
        }
        float is = px(12);
        draw_icon(dl, Icon::ChevronDown, ImVec2(std::round(b.Min.x + (cw - is) * 0.5f), std::round(b.Min.y + (h - is) * 0.5f)), is, l.text);
        ImGui::RenderNavCursor(b, idb);
        if (chevron_tip != nullptr) {
            tooltip(chevron_tip);
        }
    }
    {
        bool disabled = !enabled;
        BtnLook l = button_look(0, false, false, disabled);
        add_rect_px(dl, all.Min, all.Max, l.border, r);
        float x = std::floor(b.Min.x) + 0.5f;
        dl->AddLine(ImVec2(x, all.Min.y + 1), ImVec2(x, all.Max.y - 1), l.border, 1.0f);
    }
    ImGui::SetNextWindowPos(ImVec2(a.Min.x, all.Max.y + px(2)));
    if (ImGui::BeginPopup("##splitmenu")) {
        for (int i = 0; i < n; i++) {
            bool en = dis_items == nullptr || !dis_items[i];
            if (ImGui::MenuItem(items[i], nullptr, false, en)) {
                result = i + 1;
            }
            if (item_hints != nullptr && item_hints[i] != nullptr) {
                tooltip(item_hints[i]);
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    if (!enabled) {
        ImGui::EndDisabled();
    }
    return result;
}

bool checkbox(const char* label, bool* v, const char* tip, bool enabled)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return false;
    }
    if (!enabled) {
        ImGui::BeginDisabled();
    }
    ImGuiID id = w->GetID(label);
    const char* end = ImGui::FindRenderedTextEnd(label);
    ImVec2 ts = ImGui::CalcTextSize(label, end);
    float h = ImGui::GetFrameHeight();
    float box = std::round(px(14));
    float gap = ts.x > 0 ? px(6) : 0.0f;
    bool changed = false;
    if (g_tb.active && !g_tb.right && tb_overflow(box + gap + ts.x)) {
        tb_more_add(id, label, nullptr, tip, enabled, true, *v);
        if (tb_take_pick(id) && enabled) {
            *v = !*v;
            changed = true;
        }
        if (!enabled) {
            ImGui::EndDisabled();
        }
        return changed;
    }
    if (tb_take_pick(id) && enabled) {
        *v = !*v;
        changed = true;
    }
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImRect bb(p, ImVec2(p.x + box + gap + ts.x, p.y + h));

    ImGui::ItemSize(bb.GetSize(), ImGui::GetStyle().FramePadding.y);
    if (ImGui::ItemAdd(bb, id)) {
        bool hovered, held;
        bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
        if (ImGui::ButtonBehavior(bb, id, &hovered, &held)) {
            *v = !*v;
            changed = true;
            ImGui::MarkItemEdited(id);
        }
        ImDrawList* dl = w->DrawList;
        ImVec2 b0(bb.Min.x, std::round(bb.Min.y + (h - box) * 0.5f)), b1(b0.x + box, b0.y + box);
        float r = px(3);
        if (*v) {
            ImU32 c = disabled ? g_pal.dim : held ? g_pal.accent_press : hovered ? g_pal.accent_hover : g_pal.accent;
            dl->AddRectFilled(b0, b1, c, r);
            float is = box * 0.8f;
            draw_check(dl, ImVec2(b0.x + (box - is) * 0.5f, b0.y + (box - is) * 0.5f), is / 16.0f, g_pal.on_accent, std::max(1.2f, 2.0f * is / 16.0f));
        } else {
            dl->AddRectFilled(b0, b1, held ? g_pal.press : hovered ? g_pal.hover : g_pal.well, r);
            add_rect_px(dl, b0, b1, hovered ? g_pal.dim : g_pal.line, r);
        }
        dl->AddText(ImVec2(b1.x + gap, std::round(bb.Min.y + (h - ts.y) * 0.5f)), disabled ? g_pal.dim : g_pal.text, label, end);
        ImGui::RenderNavCursor(bb, id);
    }
    if (tip != nullptr) {
        tooltip(tip);
    }
    if (!enabled) {
        ImGui::EndDisabled();
    }
    return changed;
}

bool segmented(const char* id_str, int* current, const char* const* labels, int n, float width)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return false;
    }
    ImGui::PushID(id_str);
    ImFont* fb = font(Font::BodyBold);
    float h = std::round(ImGui::GetFrameHeight() - px(2));
    float padx = px(11);
    std::vector<float> ws((size_t)n);
    float total = 0;
    for (int i = 0; i < n; i++) {
        ws[(size_t)i] = std::round(fb->CalcTextSizeA(fb->FontSize, FLT_MAX, 0, labels[i]).x + padx * 2.0f);
        total += ws[(size_t)i];
    }
    if (width > total && n > 0) { /* the extra width shared out, the segments' edges on whole pixels */
        float extra = std::round(width - total), acc = 0;
        for (int i = 0; i < n; i++) {
            float add = std::round(extra * (float)(i + 1) / (float)n) - acc;
            ws[(size_t)i] += add;
            acc += add;
        }
        total += extra;
    }
    ImVec2 p = ImGui::GetCursorScreenPos();
    p.y += std::round((ImGui::GetFrameHeight() - h) * 0.5f);
    ImRect all(p, ImVec2(p.x + total, p.y + h));
    ImDrawList* dl = w->DrawList;
    float r = ImGui::GetStyle().FrameRounding;
    bool changed = false;

    ImGui::ItemSize(ImVec2(total, ImGui::GetFrameHeight()), ImGui::GetStyle().FramePadding.y);
    dl->AddRectFilled(all.Min, all.Max, g_pal.well, r);
    float x = p.x;
    for (int i = 0; i < n; i++) {
        ImRect sb(ImVec2(x, p.y), ImVec2(x + ws[(size_t)i], p.y + h));
        ImGuiID sid = w->GetID(labels[i]);
        if (ImGui::ItemAdd(sb, sid)) {
            bool hv, hd;
            if (ImGui::ButtonBehavior(sb, sid, &hv, &hd) && *current != i) {
                *current = i;
                changed = true;
            }
            bool on = *current == i;
            ImDrawFlags corners = i == 0 ? ImDrawFlags_RoundCornersLeft : i == n - 1 ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersNone;
            if (on || hv) {
                dl->AddRectFilled(ImVec2(sb.Min.x + 1, sb.Min.y + 1), ImVec2(sb.Max.x - 1, sb.Max.y - 1), on ? g_pal.sel : g_pal.hover, r - 1, corners);
            }
            ImFont* f = font(on ? Font::BodyBold : Font::Body);
            float tw = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, labels[i]).x;
            dl->AddText(f, f->FontSize, ImVec2(std::round(sb.Min.x + (sb.GetWidth() - tw) * 0.5f), std::round(sb.Min.y + (h - f->FontSize) * 0.5f)),
                        on || hv ? g_pal.text : g_pal.dim, labels[i]);
            ImGui::RenderNavCursor(sb, sid);
        }
        if (i > 0) {
            float lx = std::floor(x) + 0.5f;
            dl->AddLine(ImVec2(lx, p.y + 1), ImVec2(lx, p.y + h - 1), g_pal.line, 1.0f);
        }
        x += ws[(size_t)i];
    }
    add_rect_px(dl, all.Min, all.Max, g_pal.line, r);
    ImGui::PopID();
    return changed;
}

float segmented_width(const char* const* labels, int n)
{
    ImFont* fb = font(Font::BodyBold);
    float total = 0;
    for (int i = 0; i < n; i++) {
        total += std::round(fb->CalcTextSizeA(fb->FontSize, FLT_MAX, 0, labels[i]).x + px(11) * 2.0f);
    }
    return total;
}

bool segmented_fit(const char* id, int* current, const char* const* labels, int n)
{
    float avail = ImGui::GetContentRegionAvail().x;
    if (segmented_width(labels, n) <= avail || n <= 0) {
        return segmented(id, current, labels, n);
    }
    bool changed = false;
    std::string cid = std::string(id) + "_c";
    if (begin_combo(cid.c_str(), labels[std::clamp(*current, 0, n - 1)], avail)) {
        for (int i = 0; i < n; i++) {
            if (ImGui::Selectable(labels[i], *current == i) && *current != i) {
                *current = i;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

float checkbox_width(const char* label)
{
    ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    return std::round(px(14)) + (ts.x > 0 ? px(6) : 0.0f) + ts.x;
}

bool input_filter(const char* id, const char* hint, char* buf, size_t n, float width, bool search_icon)
{
    ImGuiStyle& st = ImGui::GetStyle();
    float icon_w = search_icon ? px(22) : 0.0f;
    ImVec2 p = ImGui::GetCursorScreenPos();

    ImGui::SetNextItemWidth(width);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(st.FramePadding.x - px(1) + icon_w, st.FramePadding.y));
    bool r = ImGui::InputTextWithHint(id, hint, buf, n);
    ImGui::PopStyleVar();
    if (search_icon) {
        float h = ImGui::GetFrameHeight(), is = px(13);
        draw_icon(ImGui::GetWindowDrawList(), Icon::Search, ImVec2(std::round(p.x + px(8)), std::round(p.y + (h - is) * 0.5f)), is, g_pal.dim);
    }
    return r;
}

/* ---- toolbar ------------------------------------------------------------------------------------------------------------------ */

void toolbar_begin()
{
    g_tb = ToolbarState();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(4), px(4)));
    ImGui::PushID("##toolbar");
    g_tb.active = true;
    g_tb.more_id = ImGui::GetID("##tbmore");
    /* the level from the last frame's natural widths (ToolbarState) */
    ImGuiStorage* st = ImGui::GetStateStorage();
    float nat = st->GetFloat(ImGui::GetID("##natw"), 0.0f), cap = st->GetFloat(ImGui::GetID("##natcap"), 0.0f);
    float wd = st->GetFloat(ImGui::GetID("##rightw"), 0.0f);
    float avail = ImGui::GetContentRegionAvail().x;
    float need = nat + px(12) + wd;
    g_tb.level = need <= avail ? 0 : need - cap <= avail ? 1 : 2;
    if (g_tb.level == 2) {
        float right_edge = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
        g_tb.limit = right_edge - wd - px(12) - tb_more_width() - px(4);
    }
}

void toolbar_cluster(const char* caption)
{
    const bool skip_caption = g_tb.level >= 1;
    if (caption != nullptr && caption[0] != '\0') {
        ImFont* c = font(Font::Caption);
        float cw = c->CalcTextSizeA(c->FontSize, FLT_MAX, 0, caption).x + px(6);
        g_tb.acc += cw;
        g_tb.acc_cap += cw;
    }
    g_tb.caption = caption != nullptr ? caption : "";
    if (!g_tb.first) {
        g_tb.acc += px(19) + 1;
    }
    if (g_tb.overflowing) { /* the rest of the row is in the More menu */
        g_tb.first = false;
        return;
    }
    if (!g_tb.first) {
        ImGui::SameLine(0, px(9));
        ImVec2 p = ImGui::GetCursorScreenPos();
        float h = ImGui::GetFrameHeight(), lh = px(22);
        float x = std::floor(p.x) + 0.5f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(x, std::round(p.y + (h - lh) * 0.5f)), ImVec2(x, std::round(p.y + (h + lh) * 0.5f)), g_pal.line, 1.0f);
        ImGui::Dummy(ImVec2(1, h));
        ImGui::SameLine(0, px(9));
    } else if (ImGui::GetCursorPosX() > ImGui::GetStyle().WindowPadding.x + 1.0f) {
        ImGui::SameLine();
    }
    g_tb.first = false;
    if (caption != nullptr && caption[0] != '\0' && !skip_caption) {
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(font(Font::Caption));
        ImGui::PushStyleColor(ImGuiCol_Text, g_pal.dim);
        ImGui::TextUnformatted(caption);
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::SameLine(0, px(6));
    }
}

void toolbar_gap()
{
    g_tb.acc += px(6);
    if (!g_tb.overflowing) {
        ImGui::SameLine(0, px(10));
    }
}

void toolbar_right()
{
    if (g_tb.right) {
        return;
    }
    ImGuiStorage* st = ImGui::GetStateStorage();
    g_tb.right_id = ImGui::GetID("##rightw");
    float wd = st->GetFloat(g_tb.right_id, 0.0f);
    float right_edge = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;

    if (!g_tb.first || ImGui::GetCursorPosX() > ImGui::GetStyle().WindowPadding.x + 1.0f) {
        ImGui::SameLine();
    }
    float x = std::max(ImGui::GetCursorScreenPos().x + px(12), right_edge - wd);
    ImGui::SetCursorScreenPos(ImVec2(x, ImGui::GetCursorScreenPos().y));
    ImGui::BeginGroup();
    g_tb.right = true;
    g_tb.first = false;
}

void toolbar_end()
{
    if (g_tb.right) {
        ImGui::EndGroup();
        ImGui::GetStateStorage()->SetFloat(g_tb.right_id, ImGui::GetItemRectSize().x);
    }
    g_tb.active = false;
    ImGuiStorage* st = ImGui::GetStateStorage();
    st->SetFloat(ImGui::GetID("##natw"), g_tb.acc);
    st->SetFloat(ImGui::GetID("##natcap"), g_tb.acc_cap);
    g_tb_pick = 0; /* a pick reaches its item on the frame after it; an item that is gone by then drops it */
    tb_more_menu();
    ImGui::PopID();
    ImGui::PopStyleVar();
    g_tb = ToolbarState();
}

bool primary_slot(PatchSlot s, const char* tip, bool enabled, const char* add_label, const char* update_label, const char* in_label)
{
    switch (s) {
    case PatchSlot::Add:
        return button(add_label, Button_Primary, nullptr, tip, enabled);
    case PatchSlot::Update:
        return button(update_label, Button_Primary, nullptr, tip, enabled);
    case PatchSlot::InPatch:
    default:
        ImGui::AlignTextToFramePadding();
        status(Status::Ok, in_label);
        ImGui::SameLine(0, px(10));
        button(add_label, 0, nullptr, tip != nullptr ? tip : "Already in the patch: nothing changed since it was added", false);
        return false;
    }
}

/* ---- frames ------------------------------------------------------------------------------------------------------------------ */

bool begin_frame(const char* title_id, const FrameOpts& o)
{
    FrameState fs;
    const char* end = ImGui::FindRenderedTextEnd(title_id);
    ImFont* tf = font(Font::FrameTitle);

    fs.title.assign(title_id, end);
    fs.sub = o.sub != nullptr ? o.sub : "";
    fs.sub_col = o.sub_color != 0 ? o.sub_color : g_pal.dim;
    fs.parent = ImGui::GetCurrentWindow();
    ImGui::PushID(title_id);
    fs.p0 = ImGui::GetCursorScreenPos();
    fs.bottom = fs.p0.y + ImGui::GetContentRegionAvail().y; /* the column's bottom edge (fill heights) */
    fs.w = std::round(o.width > 0 ? o.width : ImGui::GetContentRegionAvail().x);
    fs.head_h = tf->FontSize;
    if (o.header) {
        ImGuiStorage* st = ImGui::GetStateStorage();
        ImGuiID sid = ImGui::GetID("##hdr");
        float hw = st->GetFloat(sid, 0.0f), hh = st->GetFloat(sid + 1, ImGui::GetFrameHeight());

        fs.head_h = std::max(fs.head_h, hh);
        float x = fs.p0.x + fs.w - px(9) - px(6) - hw;
        ImGui::SetCursorScreenPos(ImVec2(x, fs.p0.y + (fs.head_h - hh) * 0.5f));
        ImGui::BeginGroup();
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(px(10), px(4)));
        o.header();
        ImGui::PopStyleVar();
        ImGui::EndGroup();
        ImVec2 sz = ImGui::GetItemRectSize();
        st->SetFloat(sid, sz.x);
        st->SetFloat(sid + 1, sz.y);
        fs.hdr_x0 = x - px(6);
        fs.hdr_x1 = x + sz.x + px(6);
        fs.has_header = true;
    }
    fs.head_h = std::round(fs.head_h);
    fs.border_y = std::round(fs.p0.y + fs.head_h * 0.5f);
    fs.top_pad = std::max(px(5), std::round(px(18) - fs.head_h * 0.5f));
    float child_y = fs.p0.y + fs.head_h;
    float h = 0;
    fs.autosize = o.height == 0;
    if (o.height > 0) {
        h = std::max(px(20), o.height - fs.head_h);
    } else if (o.height < 0) {
        h = std::max(px(40), fs.bottom + o.height + 1.0f - child_y);
    }
    ImGui::SetCursorScreenPos(ImVec2(fs.p0.x, child_y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(12), fs.top_pad));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGuiChildFlags cf = ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened | (fs.autosize ? ImGuiChildFlags_AutoResizeY : 0);
    ImGuiWindowFlags wf = o.scroll ? 0 : (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    bool vis = ImGui::BeginChild("##frame", ImVec2(fs.w, h), cf, wf);
    ImGui::PopStyleVar(2);
    g_frames.push_back(fs);
    return vis;
}

void end_frame()
{
    if (g_frames.empty()) {
        return;
    }
    FrameState fs = g_frames.back();
    g_frames.pop_back();
    if (fs.autosize) {
        float extra = px(12) - fs.top_pad - ImGui::GetStyle().ItemSpacing.y;
        if (extra > 0.5f) {
            ImGui::Dummy(ImVec2(1, extra));
        }
    }
    ImGui::EndChild();
    ImRect cr(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImDrawList* dl = fs.parent->DrawList;
    ImFont* tf = font(Font::FrameTitle);
    float r = px(5);
    float x0 = std::floor(fs.p0.x) + 0.5f, x1 = std::floor(fs.p0.x + fs.w) - 0.5f;
    float y0 = std::floor(fs.border_y) + 0.5f, y1 = std::floor(cr.Max.y) - 0.5f;
    ImU32 lc = g_pal.line;

    /* the border without its top edge, then the top edge with gaps for the title and the header controls */
    dl->PathArcTo(ImVec2(x1 - r, y0 + r), r, -IM_PI * 0.5f, 0.0f, 6);
    dl->PathArcTo(ImVec2(x1 - r, y1 - r), r, 0.0f, IM_PI * 0.5f, 6);
    dl->PathArcTo(ImVec2(x0 + r, y1 - r), r, IM_PI * 0.5f, IM_PI, 6);
    dl->PathArcTo(ImVec2(x0 + r, y0 + r), r, IM_PI, IM_PI * 1.5f, 6);
    dl->PathStroke(lc, ImDrawFlags_None, 1.0f);
    float tx = fs.p0.x + px(9) + px(6);
    float tw = tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0, fs.title.c_str()).x;
    float sub_w = 0;
    ImFont* sf = font(Font::Caption);
    if (!fs.sub.empty()) {
        sub_w = px(8) + layout_rich(parse_rich(fs.sub, Font::Caption, fs.sub_col), Font::Caption, -1.0f, ImVec2(0, 0), nullptr).x;
    }
    float g0 = fs.title.empty() ? x0 + r : tx - px(6), g1 = fs.title.empty() ? x0 + r : tx + tw + sub_w + px(6);
    struct Seg {
        float a, b;
    };
    std::vector<Seg> segs = { { x0 + r, g0 }, { g1, fs.has_header ? fs.hdr_x0 : x1 - r } };
    if (fs.has_header) {
        segs.push_back({ fs.hdr_x1, x1 - r });
    }
    for (const Seg& s : segs) {
        if (s.b > s.a) {
            dl->AddLine(ImVec2(s.a, y0), ImVec2(s.b, y0), lc, 1.0f);
        }
    }
    if (!fs.title.empty()) {
        float ty = std::round(fs.border_y - tf->FontSize * 0.5f);
        dl->AddText(tf, tf->FontSize, ImVec2(tx, ty), g_pal.text, fs.title.c_str());
        if (!fs.sub.empty()) {
            std::vector<Run> runs = parse_rich(fs.sub, Font::Caption, fs.sub_col);
            layout_rich(runs, Font::Caption, -1.0f, ImVec2(tx + tw + px(8), ty + std::round(tf->Ascent - sf->Ascent)), dl);
        }
    }
    ImGui::PopID();
}

/* ---- wells and tables --------------------------------------------------------------------------------------------------------- */

bool begin_well(const char* id, ImVec2 size, ImGuiWindowFlags flags)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, g_pal.well);
    ImGui::PushStyleColor(ImGuiCol_Border, g_pal.line);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, px(4));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(1, 1));
    bool vis = ImGui::BeginChild(id, size, ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened, flags);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    return vis;
}

void end_well()
{
    ImGui::EndChild();
}

bool begin_table(const char* id, int columns, ImGuiTableFlags extra, ImVec2 size)
{
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(px(8), px(3)));
    ImGuiTableFlags fl = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX | extra;
    if (size.y != 0) {
        fl |= ImGuiTableFlags_ScrollY;
    }
    bool open = ImGui::BeginTable(id, columns, fl, size);
    if (!open) {
        ImGui::PopStyleVar();
    } else if (fl & ImGuiTableFlags_ScrollY) {
        ImGui::TableSetupScrollFreeze(0, 1);
    }
    return open;
}

void end_table()
{
    ImGui::EndTable();
    ImGui::PopStyleVar();
}

void table_headers(const char* const* names, int n, const bool* right, const char* const* tips)
{
    ImFont* f = font(Font::CaptionBold);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers, std::round(f->FontSize + px(10)));
    for (int i = 0; i < n; i++) {
        if (!ImGui::TableSetColumnIndex(i)) {
            continue;
        }
        ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, g_pal.panel);
        ImGui::PushFont(f);
        ImGui::PushStyleColor(ImGuiCol_Text, g_pal.dim);
        float y = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY(y + px(2));
        if (right != nullptr && right[i]) {
            float tw = ImGui::CalcTextSize(names[i]).x;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - tw));
        }
        ImGui::TextUnformatted(names[i]);
        if (tips != nullptr && tips[i] != nullptr) {
            tooltip(tips[i]);
        }
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
}

bool selectable_row(const char* id, bool selected, float height)
{
    bool r = ImGui::Selectable(id, selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0, height));
    ImGui::SameLine(0, 0);
    return r;
}

void cell_right(const char* text, Font f, ImU32 col)
{
    ImGui::PushFont(font(f));
    float tw = ImGui::CalcTextSize(text).x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - tw));
    if (col != 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, col);
    }
    ImGui::TextUnformatted(text);
    if (col != 0) {
        ImGui::PopStyleColor();
    }
    ImGui::PopFont();
}

/* ---- property sheets --------------------------------------------------------------------------------------------------------- */

bool begin_props(const char* id, float label_w, PropsLook look)
{
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(px(5), px(2.5f)));
    bool open = ImGui::BeginTable(id, 2, ImGuiTableFlags_NoClip | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoPadOuterX);
    if (!open) {
        ImGui::PopStyleVar();
        return false;
    }
    ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, px(label_w));
    ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
    g_props.push_back({ look, true });
    return true;
}

void end_props()
{
    ImGui::EndTable();
    ImGui::PopStyleVar();
    if (!g_props.empty()) {
        g_props.pop_back();
    }
}

void prop_label(const char* label, Font lf)
{
    PropsLook look = g_props.empty() ? PropsLook::Dim : g_props.back().look;
    Font f = lf != Font::Count ? lf : look == PropsLook::Dim ? Font::Caption : Font::BodyBold;
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImFont* ff = font(f);
    ImFont* body = font(Font::Body);
    float tw = ff->CalcTextSizeA(ff->FontSize, FLT_MAX, 0, label).x;
    ImVec2 p = ImGui::GetCursorScreenPos();
    float cw = ImGui::GetContentRegionAvail().x;
    float dy = std::round(body->Ascent - ff->Ascent);
    ImGui::GetWindowDrawList()->AddText(ff, ff->FontSize, ImVec2(p.x + std::max(0.0f, cw - tw), p.y + dy), look == PropsLook::Dim ? g_pal.dim : g_pal.text, label);
    ImGui::Dummy(ImVec2(1, body->FontSize));
    ImGui::TableSetColumnIndex(1);
}

void prop(const char* label, const char* fmt, ...)
{
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    prop_label(label);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(b);
    ImGui::PopTextWrapPos();
}

void prop_rich(const char* label, const std::string& markup)
{
    prop_label(label);
    rich(markup);
}

void prop_heading(const char* title)
{
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGuiTable* t = ImGui::GetCurrentTable();
    ImGui::Dummy(ImVec2(1, px(4)));
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImFont* f = font(Font::BodyBold);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(f, f->FontSize, p, g_pal.text, title);
    float y = std::floor(p.y + f->FontSize + px(2)) + 0.5f;
    if (t != nullptr) {
        dl->AddLine(ImVec2(t->OuterRect.Min.x, y), ImVec2(t->OuterRect.Max.x, y), g_pal.line2, 1.0f);
    }
    ImGui::Dummy(ImVec2(1, f->FontSize + px(3)));
}

/* ---- edited markers, banner, empty state, splitter ---------------------------------------------------------------------------- */

void edited_bar(ImDrawList* dl, float x, float y0, float y1)
{
    dl->AddRectFilled(ImVec2(x, y0 + px(3)), ImVec2(x + px(3), y1 - px(3)), g_pal.change, px(1));
}

void edited_cell()
{
    ImGuiTable* t = ImGui::GetCurrentTable();
    if (t == nullptr) {
        return;
    }
    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, g_pal.change_tint);
    ImRect r = ImGui::TableGetCellBgRect(t, t->CurrentColumn);
    float m = px(6);
    ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(r.Max.x - m, r.Min.y), ImVec2(r.Max.x, r.Min.y), ImVec2(r.Max.x, r.Min.y + m), g_pal.change);
}

void was(const char* fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    ImGui::SameLine(0, px(5));
    ImGui::PushFont(font(Font::Caption));
    ImGui::PushStyleColor(ImGuiCol_Text, g_pal.dim);
    ImGui::Text("was %s", b);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void banner(Status kind, const char* title, const std::string& markup)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return;
    }
    ImU32 col = status_color(kind);
    ImU32 ground = kind == Status::Error ? g_pal.err_ground : kind == Status::Warn ? g_pal.warn_ground : g_pal.well;
    ImFont* tf = font(Font::BodyBold);
    float padx = px(10), pady = px(8), is = px(13), gap = px(10);
    float avail = ImGui::GetContentRegionAvail().x;
    float tw = tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0, title).x;
    float head_w = is + px(5) + tw;
    ImVec2 p = ImGui::GetCursorScreenPos();
    std::vector<Run> runs = parse_rich(markup, Font::Body, g_pal.text);
    float text_x = p.x + padx + head_w + gap;
    float wrap_x = p.x + avail - padx;
    bool below = wrap_x - text_x < px(160); /* too narrow: the sentence goes under the title */
    if (below) {
        text_x = p.x + padx;
    }
    ImVec2 ts = layout_rich(runs, Font::Body, wrap_x, ImVec2(text_x, 0), nullptr);
    float line_h = font(Font::Body)->FontSize;
    float h = pady * 2.0f + (below ? line_h + ts.y : std::max(line_h, ts.y));
    ImRect bb(p, ImVec2(p.x + avail, p.y + h));

    ImGui::ItemSize(bb.GetSize(), 0.0f);
    if (!ImGui::ItemAdd(bb, 0)) {
        return;
    }
    ImDrawList* dl = w->DrawList;
    dl->AddRectFilled(bb.Min, bb.Max, ground, px(4));
    add_rect_px(dl, bb.Min, bb.Max, col, px(4));
    float y = p.y + pady;
    draw_icon(dl, kind == Status::Error ? Icon::Error : kind == Status::Warn ? Icon::Warning : Icon::Info,
              ImVec2(p.x + padx, std::round(y + (line_h - is) * 0.5f)), is, col);
    dl->AddText(tf, tf->FontSize, ImVec2(p.x + padx + is + px(5), y), col, title);
    layout_rich(runs, Font::Body, wrap_x, ImVec2(text_x, below ? y + line_h : y), dl);
}

void empty_state(const char* title, const std::string& markup)
{
    ImGui::Dummy(ImVec2(1, px(4)));
    ImGui::Indent(px(10));
    ImGui::PushFont(font(Font::BodyBold));
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    rich(markup, ImGui::GetContentRegionAvail().x - px(10), Font::Caption, g_pal.dim);
    ImGui::Unindent(px(10));
}

bool splitter(const char* id_str, float* size, float min_size, float max_size, float height)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImGuiID id = w->GetID(id_str);
    float th = std::round(px(8));
    float h = height > 0 ? height : ImGui::GetContentRegionAvail().y;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImRect bb(p, ImVec2(p.x + th, p.y + h));
    bool changed = false;

    ImGui::ItemSize(bb.GetSize(), 0.0f);
    if (!ImGui::ItemAdd(bb, id, nullptr, ImGuiItemFlags_NoNav)) {
        return false;
    }
    bool hovered, held;
    ImGui::ButtonBehavior(bb, id, &hovered, &held, ImGuiButtonFlags_FlattenChildren);
    if (hovered || held) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }
    if (held) {
        float d = ImGui::GetIO().MouseDelta.x;
        if (d != 0) {
            float ns = std::clamp(*size + d, min_size, std::max(min_size, max_size));
            changed = ns != *size;
            *size = ns;
        }
    }
    ImDrawList* dl = w->DrawList;
    ImU32 col = held || hovered ? g_pal.text : g_pal.dim;
    float cx = std::floor(bb.GetCenter().x), cy = bb.GetCenter().y, gh = px(28);
    for (float y = std::round(cy - gh * 0.5f); y < cy + gh * 0.5f; y += 3.0f) {
        dl->AddRectFilled(ImVec2(cx - 2, y), ImVec2(cx - 1, y + 1), col);
        dl->AddRectFilled(ImVec2(cx + 1, y), ImVec2(cx + 2, y + 1), col);
    }
    if (hovered && !held) {
        ImGui::SetItemTooltip("Drag to resize");
    }
    return changed;
}

bool splitter_h(const char* id_str, float* size, float min_size, float max_size, float width)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImGuiID id = w->GetID(id_str);
    float th = std::round(px(8));
    float wd = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImRect bb(p, ImVec2(p.x + wd, p.y + th));
    bool changed = false;

    ImGui::ItemSize(bb.GetSize(), 0.0f);
    if (!ImGui::ItemAdd(bb, id, nullptr, ImGuiItemFlags_NoNav)) {
        return false;
    }
    bool hovered, held;
    ImGui::ButtonBehavior(bb, id, &hovered, &held, ImGuiButtonFlags_FlattenChildren);
    if (hovered || held) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    }
    if (held) {
        float d = -ImGui::GetIO().MouseDelta.y; /* up: the panel below grows */
        if (d != 0) {
            float ns = std::clamp(*size + d, min_size, std::max(min_size, max_size));
            changed = ns != *size;
            *size = ns;
        }
    }
    ImDrawList* dl = w->DrawList;
    ImU32 col = held || hovered ? g_pal.text : g_pal.dim;
    float cy = std::floor(bb.GetCenter().y), cx = bb.GetCenter().x, gw = px(28);
    for (float x = std::round(cx - gw * 0.5f); x < cx + gw * 0.5f; x += 3.0f) {
        dl->AddRectFilled(ImVec2(x, cy - 2), ImVec2(x + 1, cy - 1), col);
        dl->AddRectFilled(ImVec2(x, cy + 1), ImVec2(x + 1, cy + 2), col);
    }
    if (hovered && !held) {
        ImGui::SetItemTooltip("Drag to resize");
    }
    return changed;
}

float badge_width(const char* text)
{
    ImFont* f = font(Font::CaptionBold);
    return std::round(f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, text).x + px(10));
}

void badge(const char* text)
{
    ImFont* f = font(Font::CaptionBold);
    float bw = badge_width(text), bh = std::round(f->FontSize + px(2));
    ImVec2 p = ImGui::GetCursorScreenPos();
    float lh = ImGui::GetTextLineHeight();
    float by = std::round(p.y + (lh - bh) * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(p.x, by), ImVec2(p.x + bw, by + bh), g_pal.well, px(3));
    dl->AddRect(ImVec2(p.x + 0.5f, by + 0.5f), ImVec2(p.x + bw - 0.5f, by + bh - 0.5f), g_pal.line, px(3), 0, 1.0f);
    dl->AddText(f, f->FontSize, ImVec2(p.x + px(5), by + std::round((bh - f->FontSize) * 0.5f)), g_pal.text, text);
    ImGui::Dummy(ImVec2(bw, lh));
}

/* ---- the gallery ------------------------------------------------------------------------------------------------------------------ */

void gallery(bool* open)
{
    if (!*open) {
        return;
    }
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x - px(40), px(1180)), std::min(io.DisplaySize.y - px(40), px(800))), ImGuiCond_Appearing);
    if (!ImGui::Begin("Components", open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    static bool ck1 = true, ck2 = false, ck3 = true;
    static int seg = 0;
    static float split = 260;
    static char filt[64] = "";
    static int combo = 0;
    static int sel_row = 1;

    /* toolbar */
    toolbar_begin();
    toolbar_cluster("Script");
    button("Open text" TK_ELLIPSIS);
    ImGui::SameLine();
    button("Save .lsc" TK_ELLIPSIS);
    toolbar_cluster("Edit");
    icon_button("##undo", Icon::Undo, "Undo (Ctrl+Z)");
    ImGui::SameLine();
    icon_button("##redo", Icon::Redo, "Redo (Ctrl+Y)", false);
    ImGui::SameLine();
    button("Duplicate");
    toolbar_gap();
    button("Delete line");
    toolbar_cluster("Find");
    button("Find", 0, "Ctrl+F");
    ImGui::SameLine();
    static const char* const items[] = { "Apply to the list", "Apply to a new ISO" TK_ELLIPSIS };
    split_button("Apply a .fkp patch" TK_ELLIPSIS, items, 2, "More ways");
    toolbar_right();
    button("Build");
    ImGui::SameLine();
    primary_slot(PatchSlot::Update);
    toolbar_end();
    ImGui::Dummy(ImVec2(1, px(4)));

    ImGui::BeginChild("##gl", ImVec2(split, 0), ImGuiChildFlags_NavFlattened);
    {
        FrameOpts fo;
        fo.sub = "3 states";
        if (begin_frame("Primary slot", fo)) {
            primary_slot(PatchSlot::Add);
            primary_slot(PatchSlot::Update);
            primary_slot(PatchSlot::InPatch);
        }
        end_frame();
        if (begin_frame("Status texts")) {
            status(Status::Ok, "Fits in place");
            status(Status::Warn, "Out of date");
            status(Status::Error, "Does not fit");
            status(Status::Info, "Moves to free space");
            status(Status::Superseded, "Superseded");
            status(Status::Changed, "Changed");
        }
        end_frame();
        if (begin_frame("Icons")) {
            const Icon all[] = { Icon::Check, Icon::Warning, Icon::Info, Icon::Error, Icon::Superseded, Icon::ChevronDown, Icon::ChevronRight,
                                 Icon::ChevronLeft, Icon::ChevronUp, Icon::Undo, Icon::Redo, Icon::Search, Icon::Close };
            for (Icon i : all) {
                icon(i, g_pal.text, px(16));
                ImGui::SameLine(0, px(10));
            }
            ImGui::NewLine();
        }
        end_frame();
        FrameOpts lf;
        lf.height = -1;
        if (begin_frame("Empty list", lf)) {
            if (begin_well("##ew", ImVec2(0, -1))) {
                empty_state("Nothing pending yet", "Use **Add to patch** in a tab; everything you add is listed here.");
            }
            end_well();
        }
        end_frame();
    }
    ImGui::EndChild();
    ImGui::SameLine(0, 0);
    splitter("##gsplit", &split, px(200), px(500));
    ImGui::SameLine(0, 0);
    ImGui::BeginChild("##gr", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
    {
        FrameOpts fo;
        fo.sub = "y01.lsc \xC2\xB7 ~~11 lines changed~~";
        fo.header = [&] {
            static const char* const v[] = { "Text", "Bytes", "Both" };
            segmented("##view", &seg, v, 3);
            ImGui::SameLine();
            checkbox("Original bytes", &ck2);
            ImGui::SameLine();
            checkbox("Autocomplete", &ck3);
        };
        if (begin_frame("Frame with controls on the border", fo)) {
            input_filter("##gf", "Filter scripts", filt, sizeof(filt), px(260));
            ImGui::SameLine(0, px(6));
            static const char* const st[] = { "All stories", "Yugi", "Seto", "Joey" };
            if (begin_combo("##gc", st[combo], px(140))) {
                for (int i = 0; i < 4; i++) {
                    if (ImGui::Selectable(st[i], combo == i)) {
                        combo = i;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0, px(10));
            checkbox("Edited rows only", &ck1);
            {
                static float g_speed = 1.0f;
                static int g_arena = 6;
                slider_float("##gspeed", &g_speed, 0.1f, 2.0f, "%.1fx", px(260));
                ImGui::SameLine(0, px(10));
                slider_int("##garena", &g_arena, 0, 19, "%d", px(200));
            }
            if (begin_well("##gt", ImVec2(0, px(150)))) {
                if (begin_table("##t", 4, ImGuiTableFlags_SizingStretchProp, ImVec2(0, -1))) {
                    ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, px(60));
                    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("Speed", ImGuiTableColumnFlags_WidthFixed, px(60));
                    ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, px(70));
                    static const char* const n[] = { "Id", "Name", "Speed", "Size" };
                    static const bool r[] = { false, false, true, true };
                    table_headers(n, 4, r);
                    static const char* const names[] = { "Blue-Eyes White Dragon", "Seiyaryu", "Kaiser Dragon", "Curse of Dragon" };
                    for (int i = 0; i < 4; i++) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::PushID(i);
                        if (selectable_row("##r", sel_row == i)) {
                            sel_row = i;
                        }
                        ImGui::PushFont(font(Font::Mono));
                        ImGui::Text("0x%02X", i);
                        ImGui::PopFont();
                        ImGui::TableSetColumnIndex(1);
                        ImGui::TextUnformatted(names[i]);
                        ImGui::TableSetColumnIndex(2);
                        if (i == 0) {
                            edited_cell();
                        }
                        cell_right(i == 0 ? "2" : "1");
                        ImGui::TableSetColumnIndex(3);
                        cell_right("112");
                        ImGui::PopID();
                    }
                    end_table();
                }
            }
            end_well();
        }
        end_frame();
        FrameOpts cf;
        cf.sub = "9 classes";
        if (begin_frame("Code colours", cf)) {
            /* the editors' syntax classes (script/code_edit.h sted::Cls), with the gutter's change bar */
            enum { T, C, F, D, K, N, M, S, L, X };
            struct Run {
                int k;
                const char* t;
            };
            const ImU32 col[] = { g_pal.text, g_pal.cmd, g_pal.flow, g_pal.directive, g_pal.key, g_pal.num, g_pal.named, g_pal.str, g_pal.link, g_pal.comment };
            const bool bold[] = { false, false, true, true, false, false, false, false, false, false };
            static const Run l0[] = { { D, ".node" }, { T, " " }, { N, "0" }, { T, " " }, { K, "owner=" }, { M, "enemy" }, { T, " " }, { K, "shop=" },
                                      { N, "0x11" }, { K, "," }, { N, "0x13" }, { -1, nullptr } };
            static const Run l1[] = { { L, "MOD_WELCOME:" }, { -1, nullptr } };
            static const Run l2[] = { { T, "    " }, { C, "dialogue" }, { T, "  " }, { K, "msg=" }, { N, "0x0A78" }, { T, " " }, { K, "kind=" },
                                      { M, "marshal" }, { T, " " }, { K, "face=" }, { N, "8" }, { -1, nullptr } };
            static const Run l3[] = { { T, "    " }, { C, "give" }, { T, "      " }, { K, "mode=" }, { M, "monster" }, { T, " " }, { K, "id=" },
                                      { M, "\"Silver Fang\"" }, { T, " " }, { X, "; a gift" }, { -1, nullptr } };
            static const Run l4[] = { { T, "    " }, { F, "if_flag" }, { T, "   " }, { K, "flag=" }, { N, "3" }, { T, " " }, { K, "taken=" },
                                      { L, "MOD_WELCOME" }, { T, " " }, { K, "not_taken=" }, { M, "next" }, { -1, nullptr } };
            static const Run l5[] = { { T, "    " }, { C, "talk" }, { T, "      " }, { K, "win=" }, { N, "1" }, { T, " " }, { K, "msg=" },
                                      { N, "0x09CD" }, { S, "   \"Those who claim to control the gods...\"" }, { -1, nullptr } };
            static const Run* const lines[] = { l0, l1, l2, l3, l4, l5 };
            ImFont* mono = font(Font::Mono);
            ImFont* monob = font(Font::MonoBold);
            const float fs = mono->FontSize, lh = fs + 4;
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float pad = px(4);
            float maxx = 0;

            /* on a well, as in the editors (each colour is checked against the well) */
            dl->AddRectFilled(p, ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + lh * 6 + pad * 2), g_pal.well, px(4));
            dl->AddRect(p, ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + lh * 6 + pad * 2), g_pal.line, px(4));
            for (int i = 0; i < 6; i++) {
                const float y = p.y + pad + lh * (float)i;
                float x = p.x + px(44);
                char nb[8];

                if (i == 3) {
                    edited_bar(dl, p.x + px(4), y, y + lh);
                }
                std::snprintf(nb, sizeof(nb), "%2d", 12 + i);
                dl->AddText(mono, fs, ImVec2(p.x + px(14), y + 2), g_pal.comment, nb);
                for (const Run* r = lines[i]; r->t != nullptr; r++) {
                    dl->AddText(bold[r->k] ? monob : mono, fs, ImVec2(x, y + 2), col[r->k], r->t);
                    x += mono->CalcTextSizeA(fs, FLT_MAX, 0.0f, r->t).x;
                }
                maxx = std::max(maxx, x - p.x);
            }
            ImGui::Dummy(ImVec2(maxx, lh * 6 + pad * 2));
            /* the key: a swatch per class */
            static const char* const names[] = { "plain", "command", "flow control", "directive", "key", "number", "named value", "string", "label", "comment" };
            for (int k = 1; k < 10; k++) {
                ImVec2 c = ImGui::GetCursorScreenPos();
                const float sw = px(10);

                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(c.x, c.y + px(3)), ImVec2(c.x + sw, c.y + px(3) + sw), col[k], px(2));
                ImGui::Dummy(ImVec2(sw, sw));
                ImGui::SameLine(0, px(5));
                {
                    FontScope fsc(bold[k] ? Font::CaptionBold : Font::Caption);
                    ImGui::TextUnformatted(names[k]); /* the swatch carries the colour (the labels sit on the panel, not on a well) */
                }
                if (k < 9) {
                    ImGui::SameLine(0, px(14));
                }
            }
        }
        end_frame();
        if (begin_frame("Property sheet")) {
            if (begin_props("##p", 96)) {
                prop_heading("Stats");
                prop_label("Speed");
                ImGui::TextUnformatted("2");
                was("1");
                prop_rich("File offset", "`0x0590`");
                prop_label("Fits");
                status(Status::Ok, "In place");
                prop_heading("Raw bytes");
                prop_rich("Record", "`00 02 04 02 00 02 70 05`");
                end_props();
            }
            button("Revert row");
            ImGui::SameLine();
            button("Revert all", Button_Danger);
            ImGui::SameLine();
            if (link("Go to line")) {
            }
        }
        end_frame();
        if (begin_frame("Banners")) {
            banner(Status::Warn, "1 entry is out of date", "`y01.lsc` has 2 newer changed lines in Scripts. Writing now uses the older build.");
            banner(Status::Error, "Cannot open the disc", "this is disc GALE01, not Yu-Gi-Oh! The Falsebound Kingdom.");
        }
        end_frame();
    }
    ImGui::EndChild();
    ImGui::End();
}

/* ---- helpers ------------------------------------------------------------------------------------------------------------------- */

void tooltip(const char* text)
{
    if (text != nullptr && text[0] != '\0' && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(8), px(6)));
        if (ImGui::BeginTooltip()) {
            ImGui::PushTextWrapPos(px(420));
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        ImGui::PopStyleVar();
    }
}

void focus_ring_last()
{
    ImGuiContext& g = *GImGui;
    ImGui::RenderNavCursor(g.LastItemData.Rect, g.LastItemData.ID);
}

std::string thousands(unsigned long long n)
{
    std::string s = std::to_string(n), o;
    int c = 0;
    for (size_t i = s.size(); i-- > 0;) {
        o.insert(o.begin(), s[i]);
        if (++c % 3 == 0 && i > 0) {
            o.insert(o.begin(), ',');
        }
    }
    return o;
}

std::string human_size(unsigned long long n)
{
    char b[64];
    auto sig3 = [&](double v, const char* unit) {
        if (v < 10.0) {
            std::snprintf(b, sizeof(b), "%.2f %s", v, unit);
        } else if (v < 100.0) {
            std::snprintf(b, sizeof(b), "%.1f %s", v, unit);
        } else {
            std::snprintf(b, sizeof(b), "%.0f %s", v, unit);
        }
    };
    if (n < 10000ull) {
        return thousands(n) + " B";
    }
    if (n < 1000000ull) {
        sig3((double)n / 1e3, "KB");
    } else if (n < 1000000000ull) {
        sig3((double)n / 1e6, "MB");
    } else {
        sig3((double)n / 1e9, "GB");
    }
    return b;
}

/* ---- text that fits, sliders and drags ----------------------------------------------------------------------------------------- */

std::string fit(const std::string& text, float width, Font f, bool words)
{
    ImFont* fo = f == Font::Count ? ImGui::GetFont() : font(f);
    float fs = f == Font::Count ? ImGui::GetFontSize() : fo->FontSize;
    auto tw = [&](const char* a, const char* b) { return fo->CalcTextSizeA(fs, FLT_MAX, 0.0f, a, b).x; };
    size_t nl = text.find('\n');
    std::string line = nl == std::string::npos ? text : text.substr(0, nl);

    if (nl == std::string::npos && tw(line.c_str(), nullptr) <= width) {
        return line;
    }
    const float ew = tw(TK_ELLIPSIS, nullptr);
    size_t n = line.size();
    while (n > 0 && tw(line.c_str(), line.c_str() + n) + ew > width) {
        n--;
        while (n > 0 && ((unsigned char)line[n] & 0xC0) == 0x80) {
            n--; /* never half a UTF-8 character */
        }
    }
    if (words && n < line.size()) {
        size_t sp = line.rfind(' ', n);
        if (sp != std::string::npos && sp >= n / 2) {
            n = sp;
        }
    }
    std::string t = line.substr(0, n);
    while (!t.empty() && (t.back() == ' ' || (words && (t.back() == ',' || t.back() == ';' || t.back() == ':' || t.back() == '(')))) {
        t.pop_back();
    }
    return t + TK_ELLIPSIS;
}

bool text_fit(const std::string& text, float width, ImU32 col, bool tip)
{
    float w = width > 0 ? width : ImGui::GetContentRegionAvail().x;
    std::string t = fit(text, std::max(1.0f, w));
    bool cut = t != text;

    if (col != 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, col);
    }
    ImGui::TextUnformatted(t.c_str());
    if (col != 0) {
        ImGui::PopStyleColor();
    }
    if (cut && tip) {
        tooltip(text.c_str());
    }
    return cut;
}

namespace {

bool slider_scalar(const char* id_str, ImGuiDataType dt, void* v, const void* lo, const void* hi, const char* fmt, float width)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) {
        return false;
    }
    ImGuiContext& g = *GImGui;
    const ImGuiID id = w->GetID(id_str);
    const float h = ImGui::GetFrameHeight();
    const float total = std::round(width > 0 ? width : std::max(px(90), ImGui::GetContentRegionAvail().x + width));
    ImFont* f = font(Font::Body);
    char a[64], b[64], cur[64];

    ImGui::DataTypeFormatString(a, sizeof(a), dt, lo, fmt);
    ImGui::DataTypeFormatString(b, sizeof(b), dt, hi, fmt);
    float vw = std::max(f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, a).x, f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, b).x);
    vw = std::round(std::min(total * 0.45f, std::max(px(46), vw + px(18))));
    const float gap = std::round(px(8));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImRect frame(p, ImVec2(p.x + total, p.y + h));
    const ImRect track(p, ImVec2(p.x + total - vw - gap, p.y + h));
    const ImRect field(ImVec2(track.Max.x + gap, p.y), frame.Max);

    ImGui::ItemSize(frame.GetSize(), ImGui::GetStyle().FramePadding.y);
    if (!ImGui::ItemAdd(frame, id, &frame, ImGuiItemFlags_Inputable)) {
        return false;
    }
    const bool hovered = ImGui::ItemHoverable(frame, id, g.LastItemData.ItemFlags);
    const bool disabled = (g.LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0;
    bool typing = ImGui::TempInputIsActive(id);
    if (!typing) {
        const bool clicked = hovered && ImGui::IsMouseClicked(0, ImGuiInputFlags_None, id);
        const bool on_field = clicked && field.Contains(g.IO.MousePos);
        const bool make_active = clicked || g.NavActivateId == id;
        if (make_active && clicked) {
            ImGui::SetKeyOwner(ImGuiKey_MouseLeft, id);
        }
        if (make_active &&
            ((clicked && (g.IO.KeyCtrl || on_field)) || (g.NavActivateId == id && (g.NavActivateFlags & ImGuiActivateFlags_PreferInput)))) {
            typing = true;
        }
        if (make_active) {
            std::memcpy(&g.ActiveIdValueOnActivation, v, ImGui::DataTypeGetInfo(dt)->Size);
        }
        if (make_active && !typing) {
            ImGui::SetActiveID(id, w);
            ImGui::SetFocusID(id, w);
            ImGui::FocusWindow(w);
            g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right);
        }
    }
    if (typing) {
        /* the whole control becomes a text field (kept within lo..hi) */
        ImGui::PushStyleColor(ImGuiCol_FrameBg, g_pal.well);
        bool r = ImGui::TempInputScalar(frame, id, id_str, dt, v, fmt, lo, hi);
        ImGui::PopStyleColor();
        return r;
    }

    /* the behaviour on the track only: a grab as wide as the round grab drawn */
    const float rad = std::round(px(6));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, rad * 2.0f);
    ImRect grab;
    const ImRect beh(ImVec2(track.Min.x - 2.0f, track.Min.y), ImVec2(track.Max.x + 2.0f, track.Max.y)); /* SliderBehavior pads by 2 */
    bool changed = ImGui::SliderBehavior(beh, id, dt, v, lo, hi, fmt, ImGuiSliderFlags_None, &grab);
    ImGui::PopStyleVar();
    if (changed) {
        ImGui::MarkItemEdited(id);
    }
    const bool held = g.ActiveId == id;
    ImDrawList* dl = w->DrawList;
    const float cy = std::round(frame.GetCenter().y);
    const float th = std::max(2.0f, std::round(px(4)));
    float gx = grab.Max.x > grab.Min.x ? std::round(grab.GetCenter().x) : track.Min.x + rad;
    gx = std::clamp(gx, track.Min.x + rad, track.Max.x - rad);
    const ImU32 rest = g_pal.line;
    const ImU32 fill = disabled ? g_pal.line : g_pal.dim;
    dl->AddRectFilled(ImVec2(track.Min.x + rad, cy - th * 0.5f), ImVec2(track.Max.x - rad, cy + th * 0.5f), rest, th * 0.5f);
    dl->AddRectFilled(ImVec2(track.Min.x + rad, cy - th * 0.5f), ImVec2(gx, cy + th * 0.5f), fill, th * 0.5f);
    const ImU32 knob = disabled ? g_pal.line : held ? g_pal.text : hovered ? mixc(g_pal.dim, g_pal.text, 0.55f) : mixc(g_pal.dim, g_pal.text, 0.25f);
    dl->AddCircleFilled(ImVec2(gx, cy), rad + 1.0f, g_pal.panel, 20);
    dl->AddCircleFilled(ImVec2(gx, cy), rad, knob, 20);

    /* the value, in a field of its own beside the track */
    const bool field_hot = hovered && field.Contains(g.IO.MousePos) && !held;
    const float r = ImGui::GetStyle().FrameRounding;
    dl->AddRectFilled(field.Min, field.Max, field_hot ? g_pal.hover : g_pal.well, r);
    add_rect_px(dl, field.Min, field.Max, field_hot ? mixc(g_pal.line, g_pal.dim, 0.45f) : g_pal.line, r);
    const int cur_n = ImGui::DataTypeFormatString(cur, sizeof(cur), dt, v, fmt);
    std::string shown = fit(std::string(cur, (size_t)std::max(0, cur_n)), field.GetWidth() - px(12), Font::Body);
    float tw = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, shown.c_str()).x;
    dl->AddText(f, f->FontSize, ImVec2(std::round(field.Max.x - px(7) - tw), std::round(field.Min.y + (h - f->FontSize) * 0.5f)),
                disabled ? g_pal.dim : g_pal.text, shown.c_str());
    if (field_hot) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    }
    ImGui::RenderNavCursor(frame, id);
    return changed;
}

} // namespace

bool slider_float(const char* id, float* v, float lo, float hi, const char* fmt, float width)
{
    return slider_scalar(id, ImGuiDataType_Float, v, &lo, &hi, fmt != nullptr ? fmt : "%.2f", width);
}

bool slider_int(const char* id, int* v, int lo, int hi, const char* fmt, float width)
{
    return slider_scalar(id, ImGuiDataType_S32, v, &lo, &hi, fmt != nullptr ? fmt : "%d", width);
}

bool drag_floatn(const char* id, float* v, int n, float speed, float lo, float hi, const char* fmt, float width)
{
    float wd = width > 0 ? width : ImGui::GetContentRegionAvail().x + width;
    ImGui::SetNextItemWidth(std::max(px(40), wd));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(px(4), ImGui::GetStyle().ItemInnerSpacing.y));
    bool r = ImGui::DragScalarN(id, ImGuiDataType_Float, v, std::clamp(n, 1, 4), speed, &lo, &hi, fmt);
    ImGui::PopStyleVar();
    return r;
}

bool drag_float(const char* id, float* v, float speed, float lo, float hi, const char* fmt, float width)
{
    return drag_floatn(id, v, 1, speed, lo, hi, fmt, width);
}

} // namespace tk::ui
