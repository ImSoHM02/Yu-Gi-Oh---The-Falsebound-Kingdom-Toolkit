/*
 * The 3D editor's asset browser (s3d_editor.h): the disc's models by group, the mod's own files, thumbnails rendered once and kept in
 * the user folder (thumbs/<game id>/), the meshes of the selected model and a preview that marks the chosen mesh.
 *
 * A thumbnail is drawn after the view's picture into the framebuffer's top-left corner, which the menu bar and the panels cover, and read
 * back from there (sc_readback.h: one read at a time); so the view keeps drawing while the thumbnails come in, one every few frames.
 */
#include "s3d_editor.h"

#include "sc_readback.h"
#include "tk_ui.h"

#include <aurora/imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "mv_texenc.h"

namespace tk::s3d {

namespace {

std::filesystem::path u8p(const std::string& s)
{
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

std::string lower(std::string s)
{
    for (char& c : s) {
        c = (char)std::tolower((unsigned char)c);
    }
    return s;
}

uint64_t fnv(const std::vector<uint8_t>& b)
{
    uint64_t h = 1469598103934665603ull;
    for (uint8_t c : b) {
        h = (h ^ c) * 1099511628211ull;
    }
    return h;
}

/* The base buildings (pieces 10 to 17 of every stage): one model per node type, and each type has one piece size in every stage. */
const char* building_name(uint32_t size)
{
    switch (size) {
    case 0xB7E0:
        return "Fortress";
    case 0xD0E0:
        return "Castle";
    case 0x9360:
        return "Base";
    case 0x4D80:
        return "Fort";
    case 0xE820:
        return "Capital";
    case 0xC520:
        return "Town";
    case 0xB2A0:
        return "Village";
    case 0x19A0:
        return "Machine core";
    case 0xC00:
        return "Terminal";
    default:
        return nullptr;
    }
}

const char* const k_cat_names[CatCount] = { "Arena", "Stage", "Buildings", "Cut-scene", "Monsters", "Mod" };

} // namespace

/* ---- the lists ----------------------------------------------------------------------------------------------------------------- */

void Editor::build_items(Context& ctx)
{
    const MvCatalog* c = ctx.has_disc() ? ctx.disc().cat : nullptr;
    std::map<uint32_t, int> building_sizes;
    for (int i = 0; c != nullptr && i < c->n; i++) {
        const MvEntry& e = c->e[i];
        if (e.kind != MV_KIND_MODEL) {
            continue;
        }
        AssetItem it;
        it.size = e.size;
        it.label = e.label;
        switch (e.group) {
        case 0: {
            it.asset.kind = Asset::Monster, it.asset.a = e.id;
            const char* nm = std::strstr(e.label, "  ");
            it.short_label = nm != nullptr ? nm + 2 : e.label;
            cats[CatMonsters].push_back(it);
            break;
        }
        case 1:
            it.asset.kind = Asset::Scene, it.asset.a = e.id;
            it.short_label = "Scene model " + std::to_string(e.id);
            cats[CatScene].push_back(it);
            break;
        case 2:
            it.asset.kind = Asset::Battle, it.asset.a = e.id / 100, it.asset.p = e.id % 100;
            it.short_label = "Arena " + std::to_string(it.asset.a) + ", " + std::to_string(it.asset.p);
            cats[CatArena].push_back(it);
            break;
        case 3: {
            it.asset.kind = Asset::Local, it.asset.a = e.id / 100, it.asset.p = e.id % 100;
            it.short_label = "Stage " + std::to_string(it.asset.a) + ", " + std::to_string(it.asset.p);
            if (it.asset.p >= 10 && it.asset.p <= 17) {
                /* one entry per building type: the first stage that has it */
                if (building_sizes.count(e.size) != 0) {
                    break;
                }
                building_sizes[e.size] = 1;
                const char* n = building_name(e.size);
                char b[96];
                std::snprintf(b, sizeof b, "%s (stage %02d piece %d)", n != nullptr ? n : "Base building", it.asset.a, it.asset.p);
                it.label = b;
                it.short_label = n != nullptr ? n : "Building";
                cats[CatBuildings].push_back(it);
            } else {
                cats[CatStage].push_back(it);
            }
            break;
        }
        default:
            break;
        }
    }
    std::stable_sort(cats[CatBuildings].begin(), cats[CatBuildings].end(), [](const AssetItem& a, const AssetItem& b) { return a.label < b.label; });
}

const std::vector<AssetItem>& Editor::items(int cat) const
{
    if (cat == CatMod) {
        return mod_assets;
    }
    return cats[std::clamp(cat, 0, CatCount - 1)];
}

int Editor::browser_selection_count() const
{
    return browse_sel;
}

bool Editor::browser_asset(Asset& a, int& part) const
{
    const std::vector<AssetItem>& list = items(browse_cat);
    if (browse_sel < 0 || browse_sel >= (int)list.size()) {
        return false;
    }
    a = list[(size_t)browse_sel].asset;
    part = browse_part;
    return true;
}

/* ---- thumbnails ---------------------------------------------------------------------------------------------------------------- */

std::string Editor::thumb_key(const Asset& a, int part) const
{
    std::string k;
    if (a.kind == Asset::File) {
        std::vector<uint8_t> b;
        if (host == nullptr || !host->asset_bytes(a, b)) {
            return std::string();
        }
        char h[40];
        std::snprintf(h, sizeof h, "file_%016llx", (unsigned long long)fnv(b));
        k = h;
    } else {
        k = a.key();
        for (char& c : k) {
            c = c == ':' ? '_' : c;
        }
        const MvEntry* e = ctx_ != nullptr ? entry(*ctx_, a) : nullptr;
        if (e != nullptr) {
            char s[24];
            std::snprintf(s, sizeof s, "_%x", e->size);
            k += s;
        }
    }
    if (part >= 0) {
        k += "_m" + std::to_string(part);
    }
    return k;
}

std::string Editor::thumb_path(Context& ctx, const std::string& key) const
{
    std::string id = ctx.disc().game_id.empty() ? std::string("disc") : ctx.disc().game_id;
    return ctx.user_dir() + "/thumbs/" + id + "/" + key + ".png";
}

void Editor::thumb_camera(Context& ctx, const Asset& a, int part, float out[7])
{
    const S3dMesh* m = mesh(ctx, a);
    V3 lo(-50, -50, -50), hi(50, 50, 50);
    if (m != nullptr && m->n_tris > 0) {
        if (part >= 0 && part < m->n_parts && m->pbox[part * 6] <= m->pbox[part * 6 + 3]) {
            lo = V3(&m->pbox[part * 6]), hi = V3(&m->pbox[part * 6 + 3]);
        } else {
            lo = V3(m->bmin), hi = V3(m->bmax);
        }
    }
    V3 c = (lo + hi) * 0.5f;
    float fov = 30.0f, tn = std::tan(fov * 0.5f * kDeg);
    Camera k;
    k.yaw = 0.65f, k.pitch = 0.5f;
    /* the nearest eye on that line that has every corner of the box in the picture */
    V3 b = k.back(), r = norm(cross(V3(0, 1, 0), b)), u = cross(b, r);
    float d = 1.0f;
    for (int i = 0; i < 8; i++) {
        V3 p = V3((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z) - c;
        float z = dot(p, b);
        d = std::max(d, z + std::fabs(dot(p, r)) / tn);
        d = std::max(d, z + std::fabs(dot(p, u)) / tn);
    }
    V3 eye = c + b * (d * 1.06f);
    eye.to(out);
    c.to(out + 3);
    out[6] = fov;
}

Editor::Thumb& Editor::thumb(Context& ctx, const Asset& a, int part)
{
    static Thumb none;
    std::string key = thumb_key(a, part);
    if (key.empty()) {
        none = Thumb();
        none.state = 3;
        return none;
    }
    Thumb& t = thumbs[key];
    if (t.state == 0) {
        std::vector<uint8_t> b;
        std::ifstream f(u8p(thumb_path(ctx, key)), std::ios::binary);
        if (f) {
            b.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        MvImage im{};
        char err[120];
        if (!b.empty() && mv_png_read_mem(b.data(), b.size(), &im, err, sizeof err)) {
            t.tex = aurora_imgui_add_texture((uint32_t)im.w, (uint32_t)im.h, im.rgba);
            mv_image_free(&im);
            t.state = 2;
        } else {
            t.state = 1;
            thumb_queue.push_back(key);
            thumb_req[key] = { a, part };
        }
    }
    return t;
}

void Editor::thumb_render(Context& ctx)
{
    while (thumb_busy.empty() && !thumb_queue.empty()) {
        std::string key = thumb_queue.front();
        auto rq = thumb_req.find(key);
        if (rq == thumb_req.end() || thumbs[key].state != 1) {
            thumb_queue.erase(thumb_queue.begin());
            continue;
        }
        const Asset a = rq->second.first;
        const int part = rq->second.second;
        bool kept = models.count(a.key()) != 0;
        MvModel* m = model(ctx, a);
        if (m == nullptr) {
            thumbs[key].state = 3;
            thumb_queue.erase(thumb_queue.begin());
            continue;
        }
        float cam7[7];
        thumb_camera(ctx, a, part, cam7);
        std::memcpy(thumbs[key].cam, cam7, sizeof cam7);
        int S = thumb_size;
        MvStageCam c{};
        std::memcpy(c.eye, cam7, sizeof c.eye);
        std::memcpy(c.target, cam7 + 3, sizeof c.target);
        float d = len(V3(cam7) - V3(cam7 + 3));
        c.fov_deg = cam7[6];
        c.near_z = std::max(0.1f, d * 0.02f);
        c.far_z = d * 4.0f + 100.0f;
        c.full_w = c.tile_w = c.full_h = c.tile_h = S;
        c.vp_x = c.vp_y = 0;
        if (!mv_stage_begin(&c)) {
            return;
        }
        static const float top[3] = { 0.30f, 0.32f, 0.36f }, bottom[3] = { 0.14f, 0.14f, 0.16f };
        mv_stage_bg_gradient(top, bottom);
        mv_stage_lights_viewer(1, 0.55f, 0.8f, 0.05f, 0.75f);
        const float z3[3] = { 0, 0, 0 }, o3[3] = { 1, 1, 1 };
        mv_model_set_transform(m, z3, z3, o3);
        int lens[MV_MAX_SETS];
        mv_model_anim_lengths(m, lens);
        mv_model_apply_pose(m, lens[0] > 0 ? 0 : -1, 0.0f, nullptr);
        s3d_draw(m, 0, part, 0);
        s3d_draw(m, 1, part, 0);
        mv_stage_end();
        std::string why;
        if (!readback_request(0, 0, S, S, why)) {
            if (!kept) {
                thumb_free_after = a.key();
            }
            return; /* a read is in flight (a capture): try again next frame */
        }
        thumb_busy = key;
        thumb_wait = 0;
        thumb_free_after = kept ? std::string() : a.key();
        thumb_queue.erase(thumb_queue.begin());
        return;
    }
}

void Editor::thumb_poll(Context& ctx)
{
    if (thumb_busy.empty()) {
        return;
    }
    std::vector<uint8_t> rgba;
    std::string why;
    int r = readback_poll(rgba, why);
    Thumb& t = thumbs[thumb_busy];
    if (r == 0 && ++thumb_wait < 600) {
        return;
    }
    int S = thumb_size;
    /* a picture of the background alone (the model drawn nowhere, or a read that caught another frame's picture) is drawn once more */
    int differ = 0;
    for (int y = 0; r == 1 && y < S && rgba.size() >= (size_t)S * S * 4; y++) {
        const uint8_t* row = &rgba[(size_t)y * S * 4];
        for (int x = 1; x < S; x++) {
            differ += std::abs(row[x * 4] - row[0]) + std::abs(row[x * 4 + 1] - row[1]) + std::abs(row[x * 4 + 2] - row[2]) > 12 ? 1 : 0;
        }
    }
    if (r == 1 && differ < 4 && thumb_retry[thumb_busy]++ < 1) {
        t.state = 1;
        thumb_queue.push_back(thumb_busy);
        thumb_busy.clear();
        return;
    }
    if (r == 1 && rgba.size() >= (size_t)S * S * 4) {
        for (size_t i = 0; i < (size_t)S * S; i++) {
            rgba[i * 4 + 3] = 255;
        }
        std::string path = thumb_path(ctx, thumb_busy);
        std::error_code ec;
        std::filesystem::create_directories(u8p(path).parent_path(), ec);
        mv_png_write(path.c_str(), rgba.data(), S, S);
        t.tex = aurora_imgui_add_texture((uint32_t)S, (uint32_t)S, rgba.data());
        t.state = 2;
        thumbs_made++;
    } else {
        t.state = 3;
    }
    thumb_busy.clear();
    /* a model loaded only for its thumbnail goes again (the view's own models stay) */
    if (!thumb_free_after.empty()) {
        bool used = false;
        for (const Object& o : objs) {
            used = used || o.asset.key() == thumb_free_after;
        }
        for (const Object& o : decor) {
            used = used || o.asset.key() == thumb_free_after;
        }
        bool browsing = browse_sel >= 0 && browse_sel < (int)items(browse_cat).size() && items(browse_cat)[(size_t)browse_sel].asset.key() == thumb_free_after;
        auto it = models.find(thumb_free_after);
        if (!used && !browsing && it != models.end()) {
            if (it->second.mesh != nullptr) {
                s3d_mesh_free(it->second.mesh);
            }
            if (it->second.m != nullptr) {
                mv_model_free(it->second.m);
            }
            models.erase(it);
        }
        thumb_free_after.clear();
    }
}

/* ---- the browser --------------------------------------------------------------------------------------------------------------- */

void Editor::browser(Context& ctx, ImVec2 size)
{
    ctx_ = &ctx;
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float W = size.x > 0 ? size.x : avail.x, H = size.y > 0 ? size.y : avail.y;
    int cat = browse_cat;
    if (ui::segmented("##s3dcat", &cat, k_cat_names, CatCount)) {
        browse_cat = cat;
        browse_sel = -1;
        browse_part = -1;
    }
    ImGui::SameLine();
    ui::input_filter("##s3dflt", "Filter", filter, sizeof filter, std::max(ui::px(80), ImGui::GetContentRegionAvail().x));
    float top = ImGui::GetCursorPosY();
    float body_h = std::max(ui::px(60), H - (top - ImGui::GetCursorStartPos().y) - ui::px(2));
    (void)top;
    body_h = std::max(ui::px(60), H - ImGui::GetFrameHeightWithSpacing());
    float right_w = std::round(std::min(ui::px(250), W * 0.42f));
    float grid_w = W - right_w - ui::px(8);

    const std::vector<AssetItem>& list = items(browse_cat);
    std::string f = lower(filter);
    std::vector<int> shown;
    for (int i = 0; i < (int)list.size(); i++) {
        if (f.empty() || lower(list[(size_t)i].label).find(f) != std::string::npos || list[(size_t)i].asset.key().find(f) != std::string::npos) {
            shown.push_back(i);
        }
    }
    float cell = std::round(ui::px(92)), img = std::round(ui::px(76));
    /* the Mod group: the host's own line over the grid (Add glTF…) */
    bool mod_row = browse_cat == CatMod && host != nullptr && host->has_mod_actions();
    ImGui::BeginGroup();
    if (mod_row) {
        host->mod_actions(*this, ctx);
    }
    float grid_h = mod_row ? std::max(ui::px(60), body_h - ImGui::GetFrameHeightWithSpacing()) : body_h;
    if (ui::begin_well("##s3dgrid", ImVec2(grid_w, grid_h))) {
        if (list.empty()) {
            ui::text_dim(browse_cat != CatMod ? "Nothing in this group on the disc."
                         : mod_row        ? "The mod has no model files of its own yet. Add glTF makes one from a model of yours."
                                          : "The mod has no model files of its own yet.");
        }
        int per_row = std::max(1, (int)((ImGui::GetContentRegionAvail().x + ui::px(4)) / cell));
        int rows = ((int)shown.size() + per_row - 1) / per_row;
        if (browse_scroll) { /* an entry picked from outside the grid (a test, a link): its row scrolled into view */
            browse_scroll = false;
            for (int n = 0; n < (int)shown.size(); n++) {
                if (shown[(size_t)n] == browse_sel) {
                    float row_h = cell + ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y;
                    ImGui::SetScrollY(std::max(0.0f, (n / per_row) * row_h - row_h));
                }
            }
        }
        ImGuiListClipper clip;
        clip.Begin(rows, cell + ImGui::GetTextLineHeight());
        while (clip.Step()) {
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
                for (int c = 0; c < per_row; c++) {
                    int n = r * per_row + c;
                    if (n >= (int)shown.size()) {
                        break;
                    }
                    int idx = shown[(size_t)n];
                    const AssetItem& it = list[(size_t)idx];
                    if (c > 0) {
                        ImGui::SameLine(0, ui::px(4));
                    }
                    ImGui::PushID(idx);
                    ImGui::BeginGroup();
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    bool selected = idx == browse_sel;
                    if (ImGui::InvisibleButton("##cell", ImVec2(cell - ui::px(4), img + ImGui::GetTextLineHeight() + ui::px(6)))) {
                        browse_sel = idx;
                        browse_part = -1;
                    }
                    bool hov = ImGui::IsItemHovered();
                    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && host != nullptr && !rules.read_only) {
                        std::string why = host->refuse_asset(it.asset, -1);
                        push_undo();
                        if (!why.empty() || !host->place_asset(*this, it.asset, -1, nullptr, why)) {
                            cancel_undo();
                            set_status(why);
                        }
                    }
                    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                        browse_sel = idx;
                        browse_part = -1;
                        ImGui::SetDragDropPayload("S3D_ASSET", &idx, sizeof idx);
                        ImGui::TextUnformatted(it.label.c_str());
                        ImGui::EndDragDropSource();
                    }
                    if (hov) {
                        ui::tooltip((it.label + "\n" + it.asset.key() + (it.size > 0 ? ", " + std::to_string(it.size) + " bytes" : std::string())).c_str());
                    }
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    float ix = std::round(p.x + (cell - ui::px(4) - img) * 0.5f);
                    if (selected || hov) {
                        dl->AddRectFilled(p, ImVec2(p.x + cell - ui::px(4), p.y + img + ImGui::GetTextLineHeight() + ui::px(6)),
                                          selected ? ui::pal().sel : ui::pal().row_hover, 4.0f);
                    }
                    Thumb& t = thumb(ctx, it.asset, -1);
                    if (t.state == 2) {
                        dl->AddImage(t.tex, ImVec2(ix, p.y + ui::px(2)), ImVec2(ix + img, p.y + ui::px(2) + img));
                    } else {
                        dl->AddRectFilled(ImVec2(ix, p.y + ui::px(2)), ImVec2(ix + img, p.y + ui::px(2) + img), ui::pal().panel, 3.0f);
                        if (t.state == 3) {
                            ui::draw_icon(dl, ui::Icon::Warning, ImVec2(ix + img * 0.5f - 7, p.y + img * 0.5f - 7), 14, ui::pal().dim);
                        }
                    }
                    dl->AddRect(ImVec2(ix, p.y + ui::px(2)), ImVec2(ix + img, p.y + ui::px(2) + img), ui::pal().line, 3.0f);
                    std::string lab = ui::fit(it.short_label.empty() ? it.label : it.short_label, cell - ui::px(8), ui::Font::Count);
                    ImVec2 ts = ImGui::CalcTextSize(lab.c_str());
                    dl->AddText(ImVec2(std::round(p.x + (cell - ui::px(4) - ts.x) * 0.5f), p.y + img + ui::px(4)), ui::pal().text, lab.c_str());
                    ImGui::EndGroup();
                    ImGui::PopID();
                }
            }
        }
    }
    ui::end_well();
    ImGui::EndGroup();
    ImGui::SameLine(0, ui::px(8));
    ImGui::BeginGroup();
    float right_y0 = ImGui::GetCursorPosY();
    if (browse_sel >= 0 && browse_sel < (int)list.size()) {
        const AssetItem& it = list[(size_t)browse_sel];
        const S3dMesh* m = mesh(ctx, it.asset);
        /* the preview: the whole model; the chosen mesh marked on it */
        float pv = std::min(right_w, std::max(ui::px(60), body_h * 0.5f));
        Thumb& t = thumb(ctx, it.asset, -1);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (t.state == 2) {
            dl->AddImage(t.tex, p, ImVec2(p.x + pv, p.y + pv));
        } else {
            dl->AddRectFilled(p, ImVec2(p.x + pv, p.y + pv), ui::pal().panel, 3.0f);
        }
        dl->AddRect(p, ImVec2(p.x + pv, p.y + pv), ui::pal().line, 3.0f);
        if (browse_part >= 0 && m != nullptr && browse_part < m->n_parts && t.state == 2 && m->pbox[browse_part * 6] <= m->pbox[browse_part * 6 + 3]) {
            ViewProj tv = ViewProj::make(V3(t.cam), V3(t.cam + 3), t.cam[6], p.x, p.y, pv, pv);
            V3 lo(&m->pbox[browse_part * 6]), hi(&m->pbox[browse_part * 6 + 3]);
            static const int e12[12][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 }, { 4, 5 }, { 5, 7 }, { 7, 6 }, { 6, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
            V3 cs[8];
            for (int i = 0; i < 8; i++) {
                cs[i] = V3((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z);
            }
            dl->PushClipRect(p, ImVec2(p.x + pv, p.y + pv), true);
            for (auto& e : e12) {
                float x0, y0, x1, y1;
                if (tv.project(cs[e[0]], x0, y0) && tv.project(cs[e[1]], x1, y1)) {
                    dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(255, 220, 60, 255), 1.5f);
                }
            }
            /* the mesh's own picture in the corner */
            Thumb& pt = thumb(ctx, it.asset, browse_part);
            if (pt.state == 2) {
                float s = std::round(pv * 0.38f);
                dl->AddImage(pt.tex, ImVec2(p.x + pv - s - 3, p.y + pv - s - 3), ImVec2(p.x + pv - 3, p.y + pv - 3));
                dl->AddRect(ImVec2(p.x + pv - s - 3, p.y + pv - s - 3), ImVec2(p.x + pv - 3, p.y + pv - 3), IM_COL32(255, 220, 60, 255));
            }
            dl->PopClipRect();
        }
        ImGui::Dummy(ImVec2(right_w, pv));
        ui::text_fit(it.label, right_w);
        {
            ui::FontScope fs(ui::Font::MonoCaption);
            char b[80];
            std::snprintf(b, sizeof b, "%s  %u bytes", it.asset.key().c_str(), it.asset.kind == Asset::Monster ? asset_size(ctx, it.asset) : it.size);
            ui::text_fit(b, right_w, ui::pal().dim);
        }
        std::string why = host != nullptr ? host->refuse_asset(it.asset, browse_part) : std::string("no place is open");
        if (ui::button(browse_part >= 0 ? "Place mesh" : "Place", ui::Button_Small, nullptr,
                       why.empty() ? "Put it into the scene (or drag it into the view, or double-click it)" : why.c_str(), why.empty() && !rules.read_only)) {
            push_undo();
            if (host == nullptr || !host->place_asset(*this, it.asset, browse_part, nullptr, why)) {
                cancel_undo();
                set_status(why);
            }
        }
        if (it.asset.kind == Asset::File && host != nullptr) {
            host->mod_item_actions(*this, ctx, it.asset); /* on the Place row (a glTF file's Re-import) */
        }
        float list_h = std::max(ui::px(40), body_h - (ImGui::GetCursorPosY() - right_y0) - (msg.empty() ? 0.0f : ImGui::GetFrameHeightWithSpacing()));
        if (ui::begin_well("##s3dparts", ImVec2(right_w, list_h))) {
            /* a file of the mod: the host's lines first (a glTF's source, its options, Re-import, the conversion report), the meshes under them */
            if (it.asset.kind == Asset::File && host != nullptr) {
                float y = ImGui::GetCursorPosY();
                host->mod_item(*this, ctx, it.asset, ImGui::GetContentRegionAvail().x);
                if (ImGui::GetCursorPosY() > y) {
                    ImGui::Separator();
                }
            }
            int np = m != nullptr ? m->n_parts : 0;
            const ArcInfo* ai = np > 0 ? arc_info(ctx, it.asset) : nullptr;
            if (ui::selectable_row("##pw", browse_part < 0)) {
                browse_part = -1;
            }
            ImGui::SameLine();
            ImGui::Text("Whole model (%d mesh%s)", np, np == 1 ? "" : "es");
            for (int i = 0; i < np; i++) {
                ImGui::PushID(i);
                if (ui::selectable_row("##p", browse_part == i)) {
                    browse_part = i;
                }
                /* a mesh that cannot stand alone (skinned, under an IK joint, on an instance joint) is greyed, with the reason */
                std::string pwhy;
                if (ai != nullptr && i < (int)ai->parts.size() && !ai->parts[(size_t)i].ok) {
                    pwhy = "Cannot stand alone as a prop: it " + ai->parts[(size_t)i].why + ".";
                } else if (ai != nullptr && i >= (int)ai->parts.size()) {
                    pwhy = "The archive's own numbering has no mesh " + std::to_string(i) + ".";
                }
                if (!pwhy.empty() && ImGui::IsItemHovered()) {
                    ui::tooltip(pwhy.c_str());
                }
                ImGui::SameLine();
                char b[96];
                std::snprintf(b, sizeof b, "Mesh %d   joint %d, %d polygon object%s", i, m->joint[i], m->pobjs[i], m->pobjs[i] == 1 ? "" : "s");
                ui::text_fit(b, 0, pwhy.empty() ? 0 : ui::pal().dim);
                ImGui::PopID();
            }
        }
        ui::end_well();
    } else {
        ui::empty_state("Pick an asset", "A click shows it here with its meshes; drag it into the view or double-click it to place it.");
    }
    if (!msg.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + right_w);
        ui::status(ui::Status::Info, msg.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::EndGroup();
}

} // namespace tk::s3d
