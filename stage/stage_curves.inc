/*
 * The Stages tab's curves and smooth map (STAGES.md "Curves", "The map"): included by stage_tab.cpp.
 *
 *   - the Curves tool: roads, rivers and coasts drawn with clicks or a freehand drag (simplified to a smooth line), on the map or on the
 *     ground in 3D; a curve is selected by a click on its line, its points dragged, a point added by a double click on the line,
 *     removed with Delete; every edit is one undo step; the cells a curve takes tinted while it is edited;
 *   - the map's Ground view without squares: the sea up to the shoreline the pieces use, the river strips along their lines, the
 *     forests' canopy outline; the cell grid an overlay of its own;
 *   - the brush's size on Ctrl + the wheel.
 */

namespace stcurve {

/* the overlay colours on the picture (DESIGN.md, the Map Picture and Viewport exceptions): white lines over a dark one, the selected
 * curve and point yellow, the cells a curve takes a light white tint */
const ImU32 k_line = IM_COL32(255, 255, 255, 230);
const ImU32 k_shadow = IM_COL32(0, 0, 0, 150);
const ImU32 k_sel = IM_COL32(255, 220, 60, 255);
const ImU32 k_edge = IM_COL32(255, 255, 255, 120);
const ImU32 k_tint = IM_COL32(255, 255, 255, 56);

/* the step to sample a curve at for drawing: `fine` cells, or coarser for a curve so long its samples would not fit in `max` (a long
 * wandering coast drawn at the fine step was cut short, and its closing line drawn across the map) */
inline float draw_step(const FkstCurve& c, float fine, int max)
{
    float len = 0.0f;
    for (int k = 1; k < c.n; k++) {
        len += std::hypot(c.p[k][0] - c.p[k - 1][0], c.p[k][1] - c.p[k - 1][1]);
    }
    if (c.kind == FKST_CURVE_COAST && c.n >= 3) {
        len += std::hypot(c.p[0][0] - c.p[c.n - 1][0], c.p[0][1] - c.p[c.n - 1][1]);
    }
    return std::max(fine, len * 1.5f / (float)(max - 8)); /* the spline runs a little longer than its control polygon */
}

/* a curve's points as drawn: `fine` cells apart, coarser for a long curve (draw_step); the count, at most `max` */
inline int draw_sample(const FkstCurve& c, float fine, float* out, int max)
{
    return fkst_curve_sample(&c, draw_step(c, fine, max), out, max);
}
const ImU32 k_river = IM_COL32(111, 105, 95, 200);   /* the river's water, as the game's minimap paints it */
const ImU32 k_forest = IM_COL32(10, 30, 8, 110);     /* under the game's canopy */
const ImU32 k_foam = IM_COL32(235, 245, 240, 150);   /* the shoreline */

inline float cell_of_world(float w)
{
    return (w + 1440.0f) / 32.0f;
}

inline float world_of_cell(float c)
{
    return -1440.0f + 32.0f * c;
}

/* the part of a cell where the field is at least `level` (corners TL, TR, BR, BL; local 0..1), as a polygon */
int cell_poly(const float v[4], float level, float out[16])
{
    static const float k[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    int n = 0;
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        bool a = v[i] >= level, b = v[j] >= level;
        if (a) {
            out[2 * n] = k[i][0], out[2 * n + 1] = k[i][1];
            n++;
        }
        if (a != b) {
            float t = (level - v[i]) / (v[j] - v[i]);
            out[2 * n] = k[i][0] + (k[j][0] - k[i][0]) * t, out[2 * n + 1] = k[i][1] + (k[j][1] - k[i][1]) * t;
            n++;
        }
    }
    return n;
}

/* a convex polygon with a texture (16-bit indices: the renderer takes large meshes with vertex offsets) */
void tex_poly(ImDrawList* dl, ImTextureID t, const ImVec2* p, const ImVec2* uv, int n, ImU32 col)
{
    if (n < 3) {
        return;
    }
    dl->PushTextureID(t);
    dl->PrimReserve((n - 2) * 3, n);
    ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
    for (int i = 0; i < n; i++) {
        dl->PrimWriteVtx(p[i], uv[i], col);
    }
    for (int i = 1; i + 1 < n; i++) {
        dl->PrimWriteIdx(base);
        dl->PrimWriteIdx((ImDrawIdx)(base + i));
        dl->PrimWriteIdx((ImDrawIdx)(base + i + 1));
    }
    dl->PopTextureID();
}

} // namespace stcurve

/* ---- editing ----------------------------------------------------------------------------------------------------------------- */

void StagesTab::curve_select(int i, int point)
{
    sel_curve = i >= 0 && i < st->n_curves ? i : -1;
    sel_point = sel_curve >= 0 && point >= 0 && point < st->curve[sel_curve].n ? point : -1;
    if (sel_curve >= 0) {
        if (pick_kind != PICK_CURVE) {
            picks++; /* the Inspector shows Selected */
        }
        pick_kind = PICK_CURVE;
    } else if (pick_kind == PICK_CURVE) {
        pick_kind = PICK_NONE;
    }
}

void StagesTab::curve_cancel()
{
    cdraw = cpress = cfree = false;
    cpts.clear();
    cstroke.clear();
    cdrag = -1;
}

void StagesTab::curve_finish()
{
    int need = ckind == FKST_CURVE_COAST ? 3 : 2;
    int n = (int)cpts.size() / 2;
    cdraw = false;
    if (n < need) {
        if (ctx_ != nullptr && n > 0) {
            ctx_->log(Level::Info, "Stages: a %s needs at least %d points; nothing drawn.", fkst_curve_kind_name(ckind), need);
        }
        cpts.clear();
        return;
    }
    if (ckind != FKST_CURVE_COAST) {
        /* an end placed within a cell of the map's edge goes onto it: the road or river runs off the map, with no sliver of ground */
        for (int e = 0; e < 2; e++) {
            float* p = &cpts[e == 0 ? 0 : 2 * (size_t)(n - 1)];
            float d[4] = { p[0], p[1], (float)FKST_CELLS - p[0], (float)FKST_CELLS - p[1] };
            int k = (int)(std::min_element(d, d + 4) - d);
            if (d[k] > 0.0f && d[k] < 1.0f) {
                p[k & 1] = k < 2 ? 0.0f : (float)FKST_CELLS;
            }
        }
    }
    push_undo();
    int i = fkst_curve_add(st.get(), ckind, cpts.data(), n, cwidth[ckind]);
    cpts.clear();
    if (i < 0) {
        undo_.pop_back();
        if (ctx_ != nullptr) {
            ctx_->log(Level::Warn, "Stages: a stage holds at most %d curves.", FKST_CURVES);
        }
        return;
    }
    st->curve[i].land = ckind == FKST_CURVE_COAST ? cland : 0;
    fkst_curves_apply(st.get());
    bump();
    curve_select(i, -1);
    if (ctx_ != nullptr) {
        ctx_->log(Level::Info, "Stages: curve %d drawn (a %s, %d points).", i, fkst_curve_kind_name(ckind), st->curve[i].n);
    }
}

/* phase 0 press, 1 held, 2 release, 3 hover; world units; sx, sy the pointer in pixels; px_per_cell the view's scale there */
void StagesTab::curve_input(int phase, float wx, float wz, float sx, float sy, float px_per_cell, bool dbl)
{
    float x = stcurve::cell_of_world(wx), z = stcurve::cell_of_world(wz);
    float reach = curve_reach(px_per_cell);
    chover_on = true;
    chover[0] = x, chover[1] = z;
    if (phase == 3) {
        return;
    }
    if (phase == 0) {
        if (cdraw) {
            int n = (int)cpts.size() / 2;
            if (dbl) {
                curve_finish(); /* the double click's first press placed the last point */
                return;
            }
            if (ckind == FKST_CURVE_COAST && n >= 3 && std::hypot(cpts[0] - x, cpts[1] - z) <= reach) {
                curve_finish(); /* back on the first point: the shape is closed */
                return;
            }
            if (n >= 1 && std::hypot(cpts[2 * (n - 1)] - x, cpts[2 * (n - 1) + 1] - z) <= reach * 0.6f) {
                curve_finish(); /* the last point again */
                return;
            }
            if (n < FKST_CURVE_POINTS) {
                cpts.push_back(x);
                cpts.push_back(z);
            }
            return;
        }
        if (sel_curve >= 0 && sel_curve < st->n_curves) {
            const FkstCurve& c = st->curve[sel_curve];
            int best = -1;
            float bd = reach;
            for (int k = 0; k < c.n; k++) {
                float d = std::hypot(c.p[k][0] - x, c.p[k][1] - z);
                if (d <= bd) {
                    bd = d, best = k;
                }
            }
            if (best >= 0) {
                cdrag = best;
                cdrag_moved = false;
                sel_point = best;
                return;
            }
            int seg = -1;
            float t = 0, dist = 0;
            if (dbl && fkst_curve_hit(st.get(), x, z, reach, &dist, &seg, &t) == sel_curve && seg >= 0) {
                push_undo();
                int k = fkst_curve_insert(st.get(), sel_curve, seg, t);
                if (k < 0) {
                    undo_.pop_back();
                } else {
                    bump();
                    sel_point = k;
                    cdrag = k;
                    cdrag_moved = true; /* already one step */
                }
                return;
            }
        }
        int hit = fkst_curve_hit(st.get(), x, z, reach, nullptr, nullptr, nullptr);
        if (hit >= 0) {
            curve_select(hit, -1);
            return;
        }
        /* the open ground: a new curve, drawn point by point or freehand */
        curve_select(-1, -1);
        cpress = true;
        cfree = false;
        cpress_px[0] = sx, cpress_px[1] = sy;
        cstroke.assign({ x, z });
        return;
    }
    if (phase == 1) {
        if (cdrag >= 0 && sel_curve >= 0 && sel_curve < st->n_curves && cdrag < st->curve[sel_curve].n) {
            FkstCurve& c = st->curve[sel_curve];
            float nx = std::clamp(x, -FKST_CURVE_MARGIN, FKST_CELLS + FKST_CURVE_MARGIN), nz = std::clamp(z, -FKST_CURVE_MARGIN, FKST_CELLS + FKST_CURVE_MARGIN);
            if (std::fabs(nx - c.p[cdrag][0]) + std::fabs(nz - c.p[cdrag][1]) < 1e-4f) {
                return;
            }
            if (!cdrag_moved) {
                push_undo();
                cdrag_moved = true;
            }
            c.p[cdrag][0] = nx, c.p[cdrag][1] = nz;
            fkst_curves_apply(st.get());
            bump();
            return;
        }
        if (cpress) {
            if (!cfree && std::hypot(sx - cpress_px[0], sy - cpress_px[1]) > 6.0f) {
                cfree = true;
            }
            if (cfree) {
                size_t n = cstroke.size();
                if (std::hypot(cstroke[n - 2] - x, cstroke[n - 1] - z) >= 0.25f && cstroke.size() < 2 * 4000) {
                    cstroke.push_back(x);
                    cstroke.push_back(z);
                }
            }
        }
        return;
    }
    /* release */
    if (cdrag >= 0) {
        if (cdrag_moved && ctx_ != nullptr) {
            ctx_->log(Level::Info, "Stages: point %d of curve %d moved.", cdrag, sel_curve);
        }
        cdrag = -1;
        return;
    }
    if (!cpress) {
        return;
    }
    cpress = false;
    if (cfree) {
        cfree = false;
        std::vector<float> pts((size_t)FKST_CURVE_POINTS * 2);
        int n = fkst_curve_simplify(cstroke.data(), (int)cstroke.size() / 2, 0.3f, ckind == FKST_CURVE_COAST, pts.data(), FKST_CURVE_POINTS);
        cstroke.clear();
        cpts.assign(pts.begin(), pts.begin() + 2 * n);
        curve_finish();
        return;
    }
    cdraw = true; /* a click: the first point of a curve drawn point by point */
    cpts.assign({ cstroke[0], cstroke[1] });
    cstroke.clear();
}

void StagesTab::curve_keys()
{
    if (mode != MODE_CURVES || ImGui::GetIO().WantTextInput) {
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        if (cdraw) {
            curve_finish();
        }
    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        if (cdraw || cpress) {
            curve_cancel();
        } else {
            curve_select(-1, -1);
        }
    } else if ((ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) && !cdraw && sel_curve >= 0 &&
               sel_curve < st->n_curves) {
        FkstCurve& c = st->curve[sel_curve];
        int need = c.kind == FKST_CURVE_COAST ? 3 : 2;
        push_undo();
        if (sel_point >= 0 && sel_point < c.n && c.n > need) {
            std::memmove(&c.p[sel_point], &c.p[sel_point + 1], sizeof(c.p[0]) * (size_t)(c.n - sel_point - 1));
            c.n--;
            fkst_curves_apply(st.get());
            sel_point = std::min(sel_point, c.n - 1);
        } else {
            fkst_curve_remove(st.get(), sel_curve);
            curve_select(-1, -1);
        }
        bump();
    }
}

/* the curve being drawn (its points and the pointer, or the freehand stroke), for the preview */
bool StagesTab::curve_temp(FkstCurve& c) const
{
    std::memset(&c, 0, sizeof(c));
    c.kind = ckind;
    c.land = cland;
    c.width = cwidth[ckind];
    const std::vector<float>& v = cfree ? cstroke : cpts;
    if (!(cdraw || cfree) || v.empty()) {
        return false;
    }
    int n = std::min((int)v.size() / 2, FKST_CURVE_POINTS - 1);
    if (cfree && n > FKST_CURVE_POINTS - 1) {
        n = FKST_CURVE_POINTS - 1;
    }
    if (cfree) {
        /* a long stroke thinned for the preview */
        int stride = std::max(1, ((int)v.size() / 2 + FKST_CURVE_POINTS - 2) / (FKST_CURVE_POINTS - 1));
        n = 0;
        for (size_t k = 0; k < v.size() / 2 && n < FKST_CURVE_POINTS; k += (size_t)stride) {
            c.p[n][0] = v[2 * k], c.p[n][1] = v[2 * k + 1];
            n++;
        }
    } else {
        for (int k = 0; k < n; k++) {
            c.p[k][0] = v[2 * (size_t)k], c.p[k][1] = v[2 * (size_t)k + 1];
        }
        if (chover_on && n < FKST_CURVE_POINTS) {
            c.p[n][0] = chover[0], c.p[n][1] = chover[1];
            n++;
        }
    }
    c.n = n;
    return n >= 1;
}

/* the cells the curve being drawn or the selected one takes (90 x 90), or null */
const uint8_t* StagesTab::curve_tint()
{
    if (!ctint || mode != MODE_CURVES) {
        return nullptr;
    }
    tint_cells.resize((size_t)(FKST_CELLS * FKST_CELLS));
    FkstCurve c;
    if (curve_temp(c)) {
        if (fkst_curve_cells_of(&c, (uint8_t(*)[FKST_CELLS])tint_cells.data()) == 0) {
            return nullptr;
        }
        tint_key = ~0ull;
        return tint_cells.data();
    }
    if (sel_curve < 0 || sel_curve >= st->n_curves) {
        return nullptr;
    }
    uint64_t k = version * 131 + (uint64_t)sel_curve;
    if (k != tint_key) {
        tint_key = k; /* the cells it sets (after the order between curves, the painted walls, the water a river stops at) */
        for (int z = 0; z < FKST_CELLS; z++) {
            for (int x = 0; x < FKST_CELLS; x++) {
                tint_cells[(size_t)(z * FKST_CELLS + x)] = st->cov[z][x] == sel_curve + 1;
            }
        }
    }
    return tint_cells.data();
}

bool StagesTab::brush_wheel(float w)
{
    if (w == 0.0f || !ImGui::GetIO().KeyCtrl || (mode != MODE_PAINT && mode != MODE_HEIGHT && mode != MODE_TILES) ||
        (mode == MODE_PAINT && shape == SHAPE_FILL)) {
        return false;
    }
    brush = std::clamp(brush * std::pow(1.12f, w), 0.5f, 12.0f);
    brush = std::round(brush * 10.0f) / 10.0f;
    return true;
}

/* ---- drawing on the map ------------------------------------------------------------------------------------------------------- */

const FkstWaterView* StagesTab::water_view()
{
    double now = ImGui::GetTime();
    bool busy = stroke || cdrag >= 0;
    if (wview == nullptr) {
        wview.reset(new FkstWaterView{});
        wview_ver = 0;
    }
    if (wview_ver != version && (!busy || now - wview_time > 0.12)) {
        fkst_water_view_free(wview.get());
        fkst_water_view(derived(), wview.get()); /* with the automatic beach and the crossings */
        wview_ver = version;
        wview_time = now;
    }
    return wview.get();
}

/* The Ground view's smooth shapes over the tiles: the sea up to the shoreline (the shore field the sea, the sunk ground and the surf are
 * made from), a light line on the shoreline, the forests' canopy outline darker, the river strips along their lines. */
void StagesTab::draw_ground_smooth(ImDrawList* dl)
{
    const FkstWaterView* w = water_view();
    const FkstStage* ds = derived();
    ImVec2 cmin = dl->GetClipRectMin(), cmax = dl->GetClipRectMax();
    ImTextureID sea = role_tex("sea");
    ImDrawListFlags fl = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill; /* no seams between the cells' pieces */
    auto scr = [&](float cx, float cz) { return mapview::to_screen(mv, stcurve::world_of_cell(cx), stcurve::world_of_cell(cz)); };
    for (int cz = 0; cz < FKST_CELLS; cz++) {
        for (int cx = 0; cx < FKST_CELLS; cx++) {
            ImVec2 a = scr((float)cx, (float)cz), b = scr((float)cx + 1, (float)cz + 1);
            if (b.x < cmin.x || a.x > cmax.x || b.y < cmin.y || a.y > cmax.y) {
                continue;
            }
            const FkstTile* t = tiles_.size() == (size_t)(FKST_CELLS * FKST_CELLS) ? &tiles_[(size_t)(cz * FKST_CELLS + cx)] : nullptr;
            bool ours = t != nullptr && ((t->flags & FKST_TILE_DRAWN) || ds->ids[cz][cx] == FKST_WATER);
            float pl[16];
            if (w->have_shore && ours) {
                float v[4] = { w->shore[cz][cx], w->shore[cz][cx + 1], w->shore[cz + 1][cx + 1], w->shore[cz + 1][cx] };
                int n = stcurve::cell_poly(v, 0.0f, pl);
                if (n >= 3) {
                    ImVec2 p[8], uv[8];
                    for (int k = 0; k < n; k++) {
                        p[k] = scr((float)cx + pl[2 * k], (float)cz + pl[2 * k + 1]);
                        uv[k] = ImVec2(((float)(cx % 4) + pl[2 * k]) / 4.0f, ((float)(cz % 4) + pl[2 * k + 1]) / 4.0f);
                    }
                    if (sea != (ImTextureID)0) {
                        stcurve::tex_poly(dl, sea, p, uv, n, IM_COL32_WHITE);
                    } else {
                        dl->AddConvexPolyFilled(p, n, IM_COL32(56, 104, 176, 255));
                    }
                }
                /* the shoreline in this cell */
                ImVec2 q[4];
                int nq = 0;
                static const float kk[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
                for (int i = 0; i < 4 && nq < 4; i++) {
                    int j = (i + 1) & 3;
                    if ((v[i] >= 0) != (v[j] >= 0)) {
                        float tt = v[i] / (v[i] - v[j]);
                        q[nq++] = scr((float)cx + kk[i][0] + (kk[j][0] - kk[i][0]) * tt, (float)cz + kk[i][1] + (kk[j][1] - kk[i][1]) * tt);
                    }
                }
                if (nq >= 2) {
                    dl->AddLine(q[0], q[1], stcurve::k_foam, 1.2f);
                }
                if (nq == 4) {
                    dl->AddLine(q[2], q[3], stcurve::k_foam, 1.2f);
                }
            } else if (!w->have_shore && t != nullptr && !(t->flags & FKST_TILE_DRAWN) && ds->ids[cz][cx] == FKST_WATER && sea != (ImTextureID)0) {
                dl->AddImage(sea, a, b, ImVec2((float)(cx % 4) / 4.0f, (float)(cz % 4) / 4.0f), ImVec2((float)(cx % 4 + 1) / 4.0f, (float)(cz % 4 + 1) / 4.0f));
            }
            if (t != nullptr && (t->flags & FKST_TILE_DRAWN)) {
                float v[4] = { w->forest[cz][cx], w->forest[cz][cx + 1], w->forest[cz + 1][cx + 1], w->forest[cz + 1][cx] };
                int n = stcurve::cell_poly(v, 0.57f, pl);
                if (n >= 3) {
                    ImVec2 p[8];
                    for (int k = 0; k < n; k++) {
                        p[k] = scr((float)cx + pl[2 * k], (float)cz + pl[2 * k + 1]);
                    }
                    dl->AddConvexPolyFilled(p, n, stcurve::k_forest);
                }
            }
        }
    }
    /* the rivers: a quad between each two sections, square to the line */
    for (int i = 0; i < w->nl; i++) {
        int n = w->n[i];
        const float* p = w->p[i];
        std::vector<ImVec2> l((size_t)n), r((size_t)n);
        for (int k = 0; k < n; k++) {
            int k0 = std::max(0, k - 1), k1 = std::min(n - 1, k + 1);
            float dx = p[2 * k1] - p[2 * k0], dz = p[2 * k1 + 1] - p[2 * k0 + 1], len = std::hypot(dx, dz);
            float nx = len > 1e-6f ? -dz / len : 0, nz = len > 1e-6f ? dx / len : 0, hw = w->hw[i][k];
            l[(size_t)k] = scr(p[2 * k] + nx * hw, p[2 * k + 1] + nz * hw);
            r[(size_t)k] = scr(p[2 * k] - nx * hw, p[2 * k + 1] - nz * hw);
        }
        for (int k = 0; k + 1 < n; k++) {
            ImVec2 q[4] = { l[(size_t)k], l[(size_t)k + 1], r[(size_t)k + 1], r[(size_t)k] };
            dl->AddConvexPolyFilled(q, 4, stcurve::k_river);
        }
    }
    dl->Flags = fl;
}

void StagesTab::draw_grid(ImDrawList* dl)
{
    if (!map_grid) {
        return;
    }
    float cs = 32.0f * mapview::scale(mv);
    int step = cs >= 5.0f ? 1 : cs >= 1.0f ? 10 : 30;
    ImU32 c = IM_COL32(255, 255, 255, step == 1 ? 70 : 110); /* light lines: they read over the dark ground and the kinds alike */
    for (int i = 0; i <= FKST_CELLS; i += step) {
        ImVec2 a = mapview::to_screen(mv, fkst_world(i), fkst_world(0)), b = mapview::to_screen(mv, fkst_world(i), fkst_world(FKST_CELLS));
        dl->AddLine(ImVec2(std::floor(a.x) + 0.5f, a.y), ImVec2(std::floor(b.x) + 0.5f, b.y), c);
        a = mapview::to_screen(mv, fkst_world(0), fkst_world(i)), b = mapview::to_screen(mv, fkst_world(FKST_CELLS), fkst_world(i));
        dl->AddLine(ImVec2(a.x, std::floor(a.y) + 0.5f), ImVec2(b.x, std::floor(b.y) + 0.5f), c);
    }
}

void StagesTab::draw_curves_map(ImDrawList* dl)
{
    auto scr = [&](float cx, float cz) { return mapview::to_screen(mv, stcurve::world_of_cell(cx), stcurve::world_of_cell(cz)); };
    float pxc = 32.0f * mapview::scale(mv);
    /* the cells the edited curve takes */
    if (const uint8_t* m = curve_tint()) {
        ImDrawListFlags fl = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        for (int cz = 0; cz < FKST_CELLS; cz++) {
            for (int cx = 0; cx < FKST_CELLS; cx++) {
                if (m[cz * FKST_CELLS + cx]) {
                    dl->AddRectFilled(scr((float)cx, (float)cz), scr((float)cx + 1, (float)cz + 1), stcurve::k_tint);
                }
            }
        }
        dl->Flags = fl;
    }
    static std::vector<float> buf((size_t)2 * 4096);
    std::vector<ImVec2> pts;
    auto line = [&](const FkstCurve& c, bool sel, bool preview) {
        int n = stcurve::draw_sample(c, 0.25f, buf.data(), 4096);
        if (n < 2) {
            return;
        }
        bool closed = c.kind == FKST_CURVE_COAST && c.n >= 3 && !preview;
        pts.resize((size_t)n);
        for (int k = 0; k < n; k++) {
            pts[(size_t)k] = scr(buf[2 * k], buf[2 * k + 1]);
        }
        /* a selected road or river: its edges (the river's water, the road's cells) */
        if ((sel || preview) && c.kind != FKST_CURVE_COAST) {
            float hw = c.kind == FKST_CURVE_RIVER ? fkst_curve_cell_hw(&c) * 0.82f : fkst_curve_cell_hw(&c);
            for (int side = -1; side <= 1; side += 2) {
                std::vector<ImVec2> e((size_t)n);
                for (int k = 0; k < n; k++) {
                    int k0 = std::max(0, k - 1), k1 = std::min(n - 1, k + 1);
                    float dx = buf[2 * k1] - buf[2 * k0], dz = buf[2 * k1 + 1] - buf[2 * k0 + 1], len = std::max(1e-6f, std::hypot(dx, dz));
                    e[(size_t)k] = scr(buf[2 * k] - dz / len * hw * (float)side, buf[2 * k + 1] + dx / len * hw * (float)side);
                }
                dl->AddPolyline(e.data(), n, stcurve::k_edge, 0, 1.0f);
            }
        }
        dl->AddPolyline(pts.data(), n, stcurve::k_shadow, closed ? ImDrawFlags_Closed : 0, sel ? 4.0f : 3.0f);
        dl->AddPolyline(pts.data(), n, sel ? stcurve::k_sel : stcurve::k_line, closed ? ImDrawFlags_Closed : 0, sel ? 2.0f : 1.4f);
    };
    for (int i = 0; i < st->n_curves && mode == MODE_CURVES; i++) { /* the curves show with their tool: elsewhere the stage is shown as it is */
        line(st->curve[i], i == sel_curve && mode == MODE_CURVES, false);
    }
    FkstCurve c;
    if (mode == MODE_CURVES && curve_temp(c)) {
        line(c, false, true);
        for (int k = 0; k < (int)cpts.size() / 2; k++) {
            ImVec2 p = scr(cpts[2 * (size_t)k], cpts[2 * (size_t)k + 1]);
            dl->AddRectFilled(ImVec2(p.x - 3, p.y - 3), ImVec2(p.x + 3, p.y + 3), stcurve::k_line);
            dl->AddRect(ImVec2(p.x - 4, p.y - 4), ImVec2(p.x + 4, p.y + 4), stcurve::k_shadow);
        }
    }
    /* the selected curve's points */
    if (mode == MODE_CURVES && sel_curve >= 0 && sel_curve < st->n_curves) {
        const FkstCurve& s = st->curve[sel_curve];
        for (int k = 0; k < s.n; k++) {
            ImVec2 p = scr(s.p[k][0], s.p[k][1]);
            float h = k == sel_point ? 4.5f : 3.5f;
            dl->AddRectFilled(ImVec2(p.x - h, p.y - h), ImVec2(p.x + h, p.y + h), k == sel_point ? stcurve::k_sel : stcurve::k_line);
            dl->AddRect(ImVec2(p.x - h - 1, p.y - h - 1), ImVec2(p.x + h + 1, p.y + h + 1), stcurve::k_shadow);
        }
    }
    (void)pxc;
}

/* ---- drawing in 3D ----------------------------------------------------------------------------------------------------------- */

void StagesTab::draw_curves_3d(ImDrawList* dl)
{
    const s3d::ViewProj vp = ed.viewproj();
    auto at = [&](float cx, float cz) {
        float x = stcurve::world_of_cell(cx), z = stcurve::world_of_cell(cz);
        return s3d::V3(x, fkst_height_at(shown(), x, z) + 1.5f, z);
    };
    if (const uint8_t* m = curve_tint()) {
        ImDrawListFlags fl = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        for (int cz = 0; cz < FKST_CELLS; cz++) {
            for (int cx = 0; cx < FKST_CELLS; cx++) {
                if (!m[cz * FKST_CELLS + cx]) {
                    continue;
                }
                s3d::V3 q[4] = { s3d::V3(fkst_world(cx), st->h[cz][cx] + 1.5f, fkst_world(cz)), s3d::V3(fkst_world(cx + 1), st->h[cz][cx + 1] + 1.5f, fkst_world(cz)),
                                 s3d::V3(fkst_world(cx + 1), st->h[cz + 1][cx + 1] + 1.5f, fkst_world(cz + 1)),
                                 s3d::V3(fkst_world(cx), st->h[cz + 1][cx] + 1.5f, fkst_world(cz + 1)) };
                ImVec2 s[4];
                bool ok = true;
                for (int i = 0; i < 4 && ok; i++) {
                    ok = vp.to_view(q[i]).z < -1.0f && vp.project(q[i], s[i].x, s[i].y);
                }
                if (ok) {
                    dl->AddQuadFilled(s[0], s[1], s[2], s[3], stcurve::k_tint);
                }
            }
        }
        dl->Flags = fl;
    }
    static std::vector<float> buf((size_t)2 * 4096);
    auto line = [&](const FkstCurve& c, bool sel, bool preview) {
        int n = stcurve::draw_sample(c, 0.5f, buf.data(), 4096);
        bool closed = c.kind == FKST_CURVE_COAST && c.n >= 3 && !preview;
        for (int k = 0; k + 1 < n + (closed ? 1 : 0); k++) {
            int k2 = (k + 1) % n;
            s3d::V3 a = at(buf[2 * k], buf[2 * k + 1]), b = at(buf[2 * k2], buf[2 * k2 + 1]);
            s3d::draw_line3d(dl, vp, a, b, stcurve::k_shadow, sel ? 4.0f : 3.0f);
            s3d::draw_line3d(dl, vp, a, b, sel ? stcurve::k_sel : stcurve::k_line, sel ? 2.0f : 1.4f);
        }
    };
    for (int i = 0; i < st->n_curves && mode == MODE_CURVES; i++) {
        line(st->curve[i], i == sel_curve && mode == MODE_CURVES, false);
    }
    FkstCurve c;
    if (mode == MODE_CURVES && curve_temp(c)) {
        line(c, false, true);
    }
    auto handle = [&](float cx, float cz, bool on) {
        float sx, sy;
        s3d::V3 p = at(cx, cz);
        if (vp.to_view(p).z < -1.0f && vp.project(p, sx, sy)) {
            float h = on ? 4.5f : 3.5f;
            dl->AddRectFilled(ImVec2(sx - h, sy - h), ImVec2(sx + h, sy + h), on ? stcurve::k_sel : stcurve::k_line);
            dl->AddRect(ImVec2(sx - h - 1, sy - h - 1), ImVec2(sx + h + 1, sy + h + 1), stcurve::k_shadow);
        }
    };
    if (mode == MODE_CURVES && sel_curve >= 0 && sel_curve < st->n_curves) {
        for (int k = 0; k < st->curve[sel_curve].n; k++) {
            handle(st->curve[sel_curve].p[k][0], st->curve[sel_curve].p[k][1], k == sel_point);
        }
    }
    if (mode == MODE_CURVES && cdraw) {
        for (int k = 0; k < (int)cpts.size() / 2; k++) {
            handle(cpts[2 * (size_t)k], cpts[2 * (size_t)k + 1], false);
        }
    }
}

/* ---- the Tool page and the Selected page --------------------------------------------------------------------------------------- */

void StagesTab::frame_curves(Context&)
{
    static const char* const kinds[] = { "Road", "River", "Coast" };
    if (ui::segmented("##ckind", &ckind, kinds, 3) && cdraw) {
        curve_cancel();
    }
    if (ImGui::IsItemHovered()) {
        ui::tooltip("Road: a line of road cells (the tile set draws it). River: the game's river water along the line. Coast: a closed shape of "
                    "sea or lake (its line is the shoreline), or of land (an island)");
    }
    if (ui::begin_props("##cprops", 80)) {
        if (ckind != FKST_CURVE_COAST) {
            float lo, hi, def;
            fkst_curve_width_range(ckind, &lo, &hi, &def);
            ui::prop_label("Width");
            ui::slider_float("##cw", &cwidth[ckind], lo, hi, "%.1f cells", ImGui::GetContentRegionAvail().x);
            if (ImGui::IsItemHovered()) {
                ui::tooltip(ckind == FKST_CURVE_RIVER ? "The river's water, in cells; its cells reach a little wider (the outer ones show their ground at the "
                                                        "banks, as the game's do)"
                                                      : "The road's cells, in cells");
            }
        } else {
            static const char* const lands[] = { "Water", "Island" };
            ui::prop_label("Inside");
            ui::segmented("##cland", &cland, lands, 2);
        }
        ui::end_props();
    }
    ui::checkbox("Show the cells a curve takes", &ctint, "While a curve is drawn or selected, the cells it turns into its kind are tinted");
    if (cdraw) {
        ui::status(ui::Status::Info, ("Drawing a " + std::string(fkst_curve_kind_name(ckind)) + ": " + std::to_string(cpts.size() / 2) +
                                      " points. Enter or a double click finishes, Esc cancels.")
                                         .c_str());
        if (ui::button("Finish", ui::Button_Small, "Enter")) {
            curve_finish();
        }
        ImGui::SameLine();
        if (ui::button("Cancel", ui::Button_Small, "Esc")) {
            curve_cancel();
        }
    } else {
        ui::rich("~~Click points on the map or the ground, then Enter or a double click; or drag freehand. Click a curve to edit it: drag its "
                 "points, double-click its line to add one, Delete removes the selected point (or the curve).~~");
    }
    if (st->n_curves > 0) {
        float row = ImGui::GetTextLineHeightWithSpacing();
        if (ui::begin_well("##curves", ImVec2(0, row * ((float)std::min(st->n_curves, 6) + 0.4f)))) {
            for (int i = 0; i < st->n_curves; i++) {
                const FkstCurve& c = st->curve[i];
                ImGui::PushID(i);
                char l[96];
                std::snprintf(l, sizeof l, "Curve %d", i);
                if (ui::selectable_row("##c", i == sel_curve)) {
                    curve_select(i, -1);
                }
                ImGui::SameLine();
                ImGui::TextUnformatted(l);
                ImGui::SameLine(0, ui::px(8));
                std::string what = c.kind == FKST_CURVE_COAST ? (c.land ? "island" : "coast") : std::string(fkst_curve_kind_name(c.kind));
                char w2[48];
                std::snprintf(w2, sizeof w2, c.kind == FKST_CURVE_COAST ? ", %d points" : ", %d points, %.1f wide", c.n, c.width);
                ui::text_fit(what + w2, ImGui::GetContentRegionAvail().x, ui::pal().dim);
                ImGui::PopID();
            }
        }
        ui::end_well();
    }
}

void StagesTab::frame_curve_sheet(Context&)
{
    if (sel_curve < 0 || sel_curve >= st->n_curves) {
        ui::empty_state("Nothing selected", "Click a curve with the Curves tool.");
        return;
    }
    FkstCurve& c = st->curve[sel_curve];
    std::string sub = "Curve " + std::to_string(sel_curve);
    if (begin_fold("Selected", &fold_selected, sub.c_str())) {
        if (ui::begin_props("##csheet", 80)) {
            ui::prop_label("Kind");
            if (c.kind != FKST_CURVE_COAST) {
                static const char* const k2[] = { "Road", "River" };
                int k = c.kind;
                if (ui::segmented("##sk", &k, k2, 2) && k != c.kind) {
                    push_undo();
                    float lo, hi, def;
                    c.kind = k;
                    fkst_curve_width_range(k, &lo, &hi, &def);
                    c.width = std::clamp(c.width, lo, hi);
                    fkst_curves_apply(st.get());
                    bump();
                }
                float lo, hi, def;
                fkst_curve_width_range(c.kind, &lo, &hi, &def);
                ui::prop_label("Width");
                float wv = c.width;
                bool ch = ui::slider_float("##sw", &wv, lo, hi, "%.1f cells", ImGui::GetContentRegionAvail().x);
                if (ImGui::IsItemActivated()) {
                    push_undo();
                }
                if (ch) {
                    c.width = wv;
                    fkst_curves_apply(st.get());
                    bump();
                }
            } else {
                static const char* const lands[] = { "Water", "Island" };
                int l = c.land;
                if (ui::segmented("##sl", &l, lands, 2) && l != c.land) {
                    push_undo();
                    c.land = l;
                    fkst_curves_apply(st.get());
                    bump();
                }
            }
            int cells = 0;
            for (int z = 0; z < FKST_CELLS; z++) {
                for (int x = 0; x < FKST_CELLS; x++) {
                    cells += st->cov[z][x] == sel_curve + 1;
                }
            }
            ui::prop("Cells", "%d", cells);
            ui::prop("Points", "%d", c.n);
            if (sel_point >= 0 && sel_point < c.n) {
                ui::prop_label("Point");
                float p[2] = { c.p[sel_point][0], c.p[sel_point][1] };
                bool ch = ui::drag_floatn("##sp", p, 2, 0.05f, -FKST_CURVE_MARGIN, FKST_CELLS + FKST_CURVE_MARGIN, "%.2f", ImGui::GetContentRegionAvail().x);
                if (ImGui::IsItemActivated()) {
                    push_undo();
                }
                if (ch) {
                    c.p[sel_point][0] = p[0], c.p[sel_point][1] = p[1];
                    fkst_curves_apply(st.get());
                    bump();
                }
                if (ImGui::IsItemHovered()) {
                    ui::tooltip("The point's column and row, in cells (0 to 90 across the map)");
                }
            }
            ui::end_props();
        }
        float row = ImGui::GetTextLineHeightWithSpacing();
        if (ui::begin_well("##cpts", ImVec2(0, row * ((float)std::min(c.n, 8) + 0.4f)))) {
            for (int k = 0; k < c.n; k++) {
                ImGui::PushID(k);
                if (ui::selectable_row("##p", k == sel_point)) {
                    sel_point = k;
                }
                ImGui::SameLine();
                ui::text_mono("%d  %.2f, %.2f", k, c.p[k][0], c.p[k][1]);
                ImGui::PopID();
            }
        }
        ui::end_well();
        int need = c.kind == FKST_CURVE_COAST ? 3 : 2;
        if (ui::button("Delete point", ui::Button_Small, nullptr, "Removes the selected point", sel_point >= 0 && c.n > need)) {
            push_undo();
            std::memmove(&c.p[sel_point], &c.p[sel_point + 1], sizeof(c.p[0]) * (size_t)(c.n - sel_point - 1));
            c.n--;
            sel_point = std::min(sel_point, c.n - 1);
            fkst_curves_apply(st.get());
            bump();
        }
        ImGui::SameLine();
        if (ui::button("Delete curve", ui::Button_Small, "Delete", "Removes the curve; the painted cells under it come back")) {
            push_undo();
            fkst_curve_remove(st.get(), sel_curve);
            curve_select(-1, -1);
            bump();
        }
    }
    end_fold();
}

/* ---- test hooks -------------------------------------------------------------------------------------------------------------- */

bool StagesTab::test_curves(Context& ctx, const std::string& verb, const std::string& arg)
{
    auto fail = [&](const std::string& why) {
        ctx.test_fail("stages." + verb + ": " + why);
        return true;
    };
    auto points = [](const std::string& s, std::vector<float>& out) {
        out.clear();
        const char* p = s.c_str();
        while (*p) {
            char* e;
            float v = std::strtof(p, &e);
            if (e == p) {
                p++;
                continue;
            }
            out.push_back(v);
            p = e;
        }
        return out.size() >= 2 && out.size() % 2 == 0;
    };
    auto kind_of = [](const std::string& k) { return k == "road" ? FKST_CURVE_ROAD : k == "coast" ? FKST_CURVE_COAST : k == "river" ? FKST_CURVE_RIVER : -1; };
    /* a cell point on the view shown: the map's picture, or the ground in 3D (window pixels) */
    auto screen = [&](float cx, float cz, ImVec2& out) {
        float x = stcurve::world_of_cell(cx), z = stcurve::world_of_cell(cz);
        if (view_mode == 0) {
            out = mapview::to_screen(mv, x, z);
            return true;
        }
        return ed.viewproj().project(s3d::V3(x, fkst_height_at(shown(), x, z), z), out.x, out.y);
    };
    std::vector<float> v;
    if (verb == "curve") { /* curve:<road|river|coast>[,w=<cells>][,land]:x,z x,z ... (cells): a curve added as the tab adds one (one undo step) */
        size_t c = arg.find(':');
        if (c == std::string::npos) {
            return fail("<kind>[,w=..][,land]:x,z ...");
        }
        std::string head = arg.substr(0, c);
        int k = kind_of(head.substr(0, head.find(',')));
        float w = k >= 0 ? cwidth[k] : 0;
        size_t wp = head.find("w=");
        if (wp != std::string::npos) {
            w = std::strtof(head.c_str() + wp + 2, nullptr);
        }
        if (k < 0 || !points(arg.substr(c + 1), v)) {
            return fail("<kind>[,w=..][,land]:x,z ...");
        }
        push_undo();
        int i = fkst_curve_add(st.get(), k, v.data(), (int)v.size() / 2, w);
        if (i < 0) {
            undo_.pop_back();
            return fail("no room");
        }
        st->curve[i].land = head.find("land") != std::string::npos;
        fkst_curves_apply(st.get());
        bump();
        return true;
    }
    if (verb == "ckind") {
        ckind = std::max(0, kind_of(arg));
        return true;
    }
    if (verb == "cwidth") {
        cwidth[ckind] = std::strtof(arg.c_str(), nullptr);
        return true;
    }
    if (verb == "cland") {
        cland = std::atoi(arg.c_str()) != 0;
        return true;
    }
    if (verb == "ctint") {
        ctint = std::atoi(arg.c_str()) != 0;
        return true;
    }
    if (verb == "rough") {
        rough = std::clamp(std::strtof(arg.c_str(), nullptr), 0.0f, 1.0f);
        return true;
    }
    if (verb == "grid") {
        map_grid = std::atoi(arg.c_str()) != 0;
        return true;
    }
    if (verb == "selectcurve") { /* <i>[,<point>] | none */
        if (arg == "none") {
            curve_select(-1, -1);
            return true;
        }
        if (!points(arg + (arg.find(',') == std::string::npos ? ",-1" : ""), v)) {
            return fail("<i>[,<point>]");
        }
        curve_select((int)v[0], (int)v[1]);
        return true;
    }
    if (verb == "curveclick" || verb == "curvedblclick") { /* x,z (cells): a real click (two: a double click) on the view, the current tool */
        ImVec2 s;
        if (!points(arg, v) || !screen(v[0], v[1], s)) {
            return fail("x,z (cells) in the view");
        }
        if (view_mode == 0) {
            mouse.click(s, 0);
            if (verb == "curvedblclick") {
                mouse.q.push_back([s]() { ImGui::GetIO().AddMousePosEvent(s.x, s.y); });
                mouse.q.push_back([]() { ImGui::GetIO().AddMouseButtonEvent(0, true); });
                mouse.q.push_back([]() { ImGui::GetIO().AddMouseButtonEvent(0, false); });
                mouse.q.push_back([]() {});
                mouse.q.push_back([]() { ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX); });
            }
            return true;
        }
        char b[160];
        float x = stcurve::world_of_cell(v[0]), z = stcurve::world_of_cell(v[1]);
        std::snprintf(b, sizeof b, "%f,%f,%f", x, fkst_height_at(shown(), x, z), z);
        sync_editor(ctx);
        return ed.test_action(ctx, "clickworld", b);
    }
    if (verb == "curvedrag") { /* x,z x,z ... (cells): a real press at the first, moved through the others, let go at the last */
        if (!points(arg, v)) {
            return fail("x,z x,z ... (cells)");
        }
        if (view_mode == 1) {
            std::string path;
            for (size_t k = 0; k + 1 < v.size(); k += 2) {
                char b[96];
                float x = stcurve::world_of_cell(v[k]), z = stcurve::world_of_cell(v[k + 1]);
                std::snprintf(b, sizeof b, "%s%f,%f,%f", k ? ";" : "", x, fkst_height_at(shown(), x, z), z);
                path += b;
            }
            sync_editor(ctx);
            return ed.test_action(ctx, "pathworld", path);
        }
        std::vector<ImVec2> s;
        for (size_t k = 0; k + 1 < v.size(); k += 2) {
            ImVec2 p;
            screen(v[k], v[k + 1], p);
            s.push_back(p);
        }
        mouse.q.push_back([p = s[0]]() { ImGui::GetIO().AddMousePosEvent(p.x, p.y); });
        mouse.q.push_back([]() { ImGui::GetIO().AddMouseButtonEvent(0, true); });
        for (size_t k = 1; k < s.size(); k++) {
            for (int j = 1; j <= 4; j++) {
                float t = (float)j / 4.0f;
                ImVec2 p(s[k - 1].x + (s[k].x - s[k - 1].x) * t, s[k - 1].y + (s[k].y - s[k - 1].y) * t);
                mouse.q.push_back([p]() { ImGui::GetIO().AddMousePosEvent(p.x, p.y); });
            }
        }
        mouse.q.push_back([]() { ImGui::GetIO().AddMouseButtonEvent(0, false); });
        mouse.q.push_back([]() { ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX); });
        return true;
    }
    if (verb == "curvekey") { /* enter | escape | delete: a real key press */
        ImGuiKey k = arg == "enter" ? ImGuiKey_Enter : arg == "escape" ? ImGuiKey_Escape : arg == "delete" ? ImGuiKey_Delete : ImGuiKey_None;
        if (k == ImGuiKey_None) {
            return fail("enter|escape|delete");
        }
        mouse.q.push_back([k]() { ImGui::GetIO().AddKeyEvent(k, true); });
        mouse.q.push_back([k]() { ImGui::GetIO().AddKeyEvent(k, false); });
        mouse.q.push_back([]() {});
        return true;
    }
    if (verb == "brushwheel") { /* <amount>: Ctrl + the wheel over the view's middle */
        ImVec2 s;
        screen(45.0f, 45.0f, s);
        float a = std::strtof(arg.c_str(), nullptr);
        /* the pointer moves onto the view first: after a key (Escape) ImGui keeps hovers off until the mouse moves */
        mouse.q.push_back([s]() { ImGui::GetIO().AddMousePosEvent(s.x + 3.0f, s.y + 3.0f); });
        mouse.q.push_back([s]() {
            ImGui::GetIO().AddMousePosEvent(s.x, s.y);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
            ImGui::GetIO().AddKeyEvent(ImGuiKey_LeftCtrl, true);
        });
        mouse.q.push_back([]() {});
        mouse.q.push_back([a]() { ImGui::GetIO().AddMouseWheelEvent(0.0f, a); });
        mouse.q.push_back([]() {});
        mouse.q.push_back([]() {
            ImGui::GetIO().AddKeyEvent(ImGuiKey_LeftCtrl, false);
            ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
            ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        });
        return true;
    }
    if (verb == "curvepoint") { /* i,k,x,z: a point moved (one undo step) */
        if (!points(arg, v) || v.size() != 4 || (int)v[0] >= st->n_curves || (int)v[1] >= st->curve[(int)v[0]].n) {
            return fail("i,k,x,z");
        }
        push_undo();
        st->curve[(int)v[0]].p[(int)v[1]][0] = v[2];
        st->curve[(int)v[0]].p[(int)v[1]][1] = v[3];
        fkst_curves_apply(st.get());
        bump();
        return true;
    }
    if (verb == "curvewidth") { /* i,w */
        if (!points(arg, v) || (int)v[0] >= st->n_curves) {
            return fail("i,w");
        }
        push_undo();
        st->curve[(int)v[0]].width = v[1];
        fkst_curves_apply(st.get());
        bump();
        return true;
    }
    if (verb == "curvedelete") {
        int i = std::atoi(arg.c_str());
        if (i < 0 || i >= st->n_curves) {
            return fail("no such curve");
        }
        push_undo();
        fkst_curve_remove(st.get(), i);
        curve_select(-1, -1);
        bump();
        return true;
    }
    if (verb == "paintrough") { /* x,z (cells): one dab of the terrain brush with its rough edge */
        if (!points(arg, v)) {
            return fail("x,z");
        }
        push_undo();
        fkst_paint_rough(st.get(), v[0], v[1], brush, rough, st->seed, kind);
        bump();
        return true;
    }
    if (verb == "logcurves") {
        for (int i = 0; i < st->n_curves; i++) {
            const FkstCurve& c = st->curve[i];
            uint8_t m[FKST_CELLS][FKST_CELLS];
            int n = fkst_curve_cells(st.get(), i, m), cov = 0;
            for (int z = 0; z < FKST_CELLS; z++) {
                for (int x = 0; x < FKST_CELLS; x++) {
                    cov += st->cov[z][x] == i + 1;
                }
            }
            std::string pts;
            for (int k = 0; k < c.n; k++) {
                char b[40];
                std::snprintf(b, sizeof b, " %.2f,%.2f", c.p[k][0], c.p[k][1]);
                pts += b;
            }
            ctx.log(Level::Info, "[test-ui] curve %d %s%s width %.2f points %d cells %d shown %d:%s", i, fkst_curve_kind_name(c.kind), c.land ? " land" : "", c.width,
                    c.n, n, cov, pts.c_str());
        }
        ctx.log(Level::Info, "[test-ui] curves %d, selected %d point %d, drawing %d (%d points), brush %.2f, mode %d", st->n_curves, sel_curve, sel_point,
                cdraw ? 1 : 0, (int)cpts.size() / 2, brush, mode);
        return true;
    }
    if (verb == "logwater") { /* the river lines and the shoreline the map's Ground view draws */
        const FkstWaterView* w = water_view();
        int shore = 0;
        for (int r = 0; r < FKST_VERTS; r++) {
            for (int c = 0; c < FKST_VERTS; c++) {
                shore += w->have_shore && w->shore[r][c] > 0;
            }
        }
        ctx.log(Level::Info, "[test-ui] water: %d river lines, %d sea grid points", w->nl, shore);
        for (int i = 0; i < w->nl; i++) {
            ctx.log(Level::Info, "[test-ui] river line %d: %d points from %.2f,%.2f to %.2f,%.2f, half-width %.2f", i, w->n[i], w->p[i][0], w->p[i][1],
                    w->p[i][2 * (w->n[i] - 1)], w->p[i][2 * (w->n[i] - 1) + 1], w->hw[i][w->n[i] / 2]);
        }
        return true;
    }
    if (verb == "expectcurves") {
        if (st->n_curves != std::atoi(arg.c_str())) {
            return fail(std::to_string(st->n_curves) + " curves");
        }
        return true;
    }
    if (verb == "expectcurve") { /* i,<kind>,<points>[,<width>] (points 0: any) */
        size_t a = arg.find(','), b = a == std::string::npos ? a : arg.find(',', a + 1);
        if (b == std::string::npos) {
            return fail("i,kind,points[,width]");
        }
        int i = std::atoi(arg.c_str()), k = kind_of(arg.substr(a + 1, b - a - 1)), n = std::atoi(arg.c_str() + b + 1);
        size_t c = arg.find(',', b + 1);
        if (i < 0 || i >= st->n_curves) {
            return fail("no curve " + std::to_string(i));
        }
        const FkstCurve& cv = st->curve[i];
        if (cv.kind != k || (n > 0 && cv.n != n) || (c != std::string::npos && std::fabs(cv.width - std::strtof(arg.c_str() + c + 1, nullptr)) > 0.01f)) {
            return fail(std::string(fkst_curve_kind_name(cv.kind)) + " with " + std::to_string(cv.n) + " points, width " + std::to_string(cv.width));
        }
        return true;
    }
    if (verb == "expectcurvedrawn") { /* i: drawn whole on the map and in 3D (no point cut off, no long jump, a coast closed nearby) */
        int i = std::atoi(arg.c_str());
        if (arg.empty() || i < 0 || i >= st->n_curves) {
            return fail("no curve " + arg);
        }
        const FkstCurve& cv = st->curve[i];
        bool closed = cv.kind == FKST_CURVE_COAST && cv.n >= 3;
        std::vector<float> b((size_t)2 * 4096);
        for (float fine : { 0.25f, 0.5f }) { /* the map's step, the 3D view's */
            float step = stcurve::draw_step(cv, fine, 4096), gap = 0.0f, shut = 0.0f;
            int n = stcurve::draw_sample(cv, fine, b.data(), 4096);
            for (int k = 1; k < n; k++) {
                gap = std::max(gap, std::hypot(b[2 * k] - b[2 * k - 2], b[2 * k + 1] - b[2 * k - 1]));
            }
            if (closed && n >= 2) {
                shut = std::hypot(b[0] - b[2 * (n - 1)], b[1] - b[2 * (n - 1) + 1]);
            }
            float lim = std::max(1.0f, step * 3.0f);
            ctx.log(Level::Info, "[test-ui] curve %d drawn at step %.3f (fine %.2f): %d points, longest step %.2f, closing line %.2f", i, step, fine,
                    n, gap, shut);
            if (n < 2 || n >= 4096 || gap > lim || shut > lim) {
                return fail("drawn " + std::to_string(n) + " points at step " + std::to_string(step) + ", longest step " + std::to_string(gap) +
                            ", closing line " + std::to_string(shut));
            }
        }
        return true;
    }
    if (verb == "expectcurvepoints") { /* i,<min>,<max> */
        if (!points(arg + ",0", v) || v.size() < 3 || (int)v[0] >= st->n_curves) {
            return fail("i,min,max");
        }
        int n = st->curve[(int)v[0]].n;
        if (n < (int)v[1] || n > (int)v[2]) {
            return fail(std::to_string(n) + " points");
        }
        return true;
    }
    if (verb == "expectcovered") { /* x,z,<0|curve + 1> */
        if (!points(arg + ",0", v) || v.size() < 3) {
            return fail("x,z,cov");
        }
        int got = st->cov[(int)v[1]][(int)v[0]];
        if (got != (int)v[2]) {
            return fail("the cell is covered by " + std::to_string(got));
        }
        return true;
    }
    if (verb == "expecthand") { /* x,z,id: the painted cell (under a curve, the one kept) */
        if (!points(arg + ",0", v) || v.size() < 3) {
            return fail("x,z,id");
        }
        int got = fkst_hand_id(st.get(), (int)v[0], (int)v[1]);
        if (got != (int)v[2]) {
            return fail("the painted cell is " + std::to_string(got));
        }
        return true;
    }
    if (verb == "expectsel") { /* <curve>[,<point>] (-1 none) */
        if (!points(arg + (arg.find(',') == std::string::npos ? ",-2" : ""), v)) {
            return fail("curve[,point]");
        }
        if (sel_curve != (int)v[0] || ((int)v[1] != -2 && sel_point != (int)v[1])) {
            return fail("selected " + std::to_string(sel_curve) + "," + std::to_string(sel_point));
        }
        return true;
    }
    if (verb == "expectdrawing") { /* <points>: a curve being drawn with this many points (0: none) */
        int want = std::atoi(arg.c_str()), got = cdraw ? (int)cpts.size() / 2 : 0;
        if (got != want) {
            return fail(std::to_string(got) + " points being drawn");
        }
        return true;
    }
    if (verb == "expectmapshow") { /* kinds | ground */
        if ((arg == "ground") != (map_ground != 0)) {
            return fail(map_ground ? "ground" : "kinds");
        }
        return true;
    }
    if (verb == "expectgrid") {
        if (map_grid != std::atoi(arg.c_str())) {
            return fail(std::to_string(map_grid));
        }
        return true;
    }
    if (verb == "expectkindcount") { /* id,min,max: cells of that id shown (the curves' cells counted as theirs) */
        if (!points(arg + ",0", v) || v.size() < 4) {
            return fail("id,min,max");
        }
        int n = 0;
        for (int z = 0; z < FKST_CELLS; z++) {
            for (int x = 0; x < FKST_CELLS; x++) {
                n += st->ids[z][x] == (int)v[0];
            }
        }
        if (n < (int)v[1] || n > (int)v[2]) {
            return fail(std::to_string(n) + " cells");
        }
        return true;
    }
    if (verb == "expectbrush") { /* min,max */
        if (!points(arg, v) || brush < v[0] - 1e-3f || brush > v[1] + 1e-3f) {
            return fail("the brush is " + std::to_string(brush));
        }
        return true;
    }
    if (verb == "expectshore") { /* gx,gz,min,max: the shore field at a grid point (cells, seaward positive) */
        if (!points(arg, v) || v.size() != 4) {
            return fail("gx,gz,min,max");
        }
        const FkstWaterView* w = water_view();
        float s = w->have_shore ? w->shore[(int)v[1]][(int)v[0]] : -99.0f;
        if (s < v[2] || s > v[3]) {
            return fail("the shore field there is " + std::to_string(s));
        }
        return true;
    }
    if (verb == "expectriverlines") { /* min[,max] */
        const FkstWaterView* w = water_view();
        if (!points(arg + (arg.find(',') == std::string::npos ? ",999" : ""), v) || w->nl < (int)v[0] || w->nl > (int)v[1]) {
            return fail(std::to_string(w->nl) + " river lines");
        }
        return true;
    }
    return false;
}
