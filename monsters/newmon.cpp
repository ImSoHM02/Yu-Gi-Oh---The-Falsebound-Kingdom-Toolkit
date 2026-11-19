/*
 * New monsters: the set, its checks, its mod-folder files and reading them back (newmon.h).
 */
#include "newmon.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "mv_texenc.h"

namespace fs = std::filesystem;

namespace tk {

namespace {

const char* const k_text_keys[] = { "name", "ability.0.name", "ability.1.name", "ability.2.name", "battle_art_name",
                                    "battle_art_desc", "special_name", "special_desc" };

/* The Special modules the game has (slots of effect/Z_MODULE.MRG that hold a module), and 306, which a retail item names. */
const int k_fx_modules[] = { 8,   9,   10,  20,  30,  34,  37,  39,  42,  47,  48,  61,  64,  68,  69,  71,  75,  88,  94,  97,  98,  110, 111, 121, 132,
                             149, 150, 151, 154, 162, 163, 164, 168, 171, 175, 180, 181, 182, 257, 261, 267, 269, 270, 271, 273, 276, 278, 298, 299, 310, 306 };

uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void put32(std::vector<uint8_t>& b, size_t at, uint32_t v)
{
    b[at] = (uint8_t)(v >> 24);
    b[at + 1] = (uint8_t)(v >> 16);
    b[at + 2] = (uint8_t)(v >> 8);
    b[at + 3] = (uint8_t)v;
}

void append32(std::vector<uint8_t>& b, uint32_t v)
{
    b.push_back((uint8_t)(v >> 24));
    b.push_back((uint8_t)(v >> 16));
    b.push_back((uint8_t)(v >> 8));
    b.push_back((uint8_t)v);
}

std::string trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool parse_int(const std::string& s0, long long& out)
{
    std::string s;
    for (char c : trim(s0)) {
        if (c != '_') {
            s += c;
        }
    }
    if (s.empty()) {
        return false;
    }
    bool neg = s[0] == '-';
    size_t i = (s[0] == '-' || s[0] == '+') ? 1 : 0;
    int base = 10;
    if (s.size() > i + 1 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
        base = 16;
        i += 2;
    } else if (s.size() > i + 1 && s[i] == '0' && (s[i + 1] == 'o' || s[i + 1] == 'O')) {
        base = 8;
        i += 2;
    } else if (s.size() > i + 1 && s[i] == '0' && (s[i + 1] == 'b' || s[i + 1] == 'B')) {
        base = 2;
        i += 2;
    }
    if (i >= s.size()) {
        return false;
    }
    char* end = nullptr;
    long long v = std::strtoll(s.c_str() + i, &end, base);
    if (end == nullptr || *end != '\0') {
        return false;
    }
    out = neg ? -v : v;
    return true;
}

bool printable_ascii(const std::string& t)
{
    for (char c : t) {
        unsigned u = (unsigned char)c;
        if (c != '\n' && (u < 0x20 || u > 0x7E || c == '[')) {
            return false;
        }
    }
    return true;
}

std::string toml_string(const std::string& s)
{
    std::string o = "\"";
    for (char c : s) {
        if (c == '\n') {
            o += "\\n";
        } else if (c == '"') {
            o += "\\\"";
        } else if (c == '\\') {
            o += "\\\\";
        } else {
            o += c;
        }
    }
    return o + "\"";
}

const FkdField* text_field(const std::string& key)
{
    const FkdTable* t = nmon_table();
    int i = fkd_field_find(t, key.c_str());
    return i >= 0 && t->f[i].width == 0 ? &t->f[i] : nullptr;
}

const FkdField* value_field(const std::string& key)
{
    const FkdTable* t = nmon_table();
    int i = fkd_field_find(t, key.c_str());
    return i >= 0 && t->f[i].width != 0 ? &t->f[i] : nullptr;
}

std::string hex2(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "0x%02X", v);
    return b;
}

bool read_file(const fs::path& p, std::vector<uint8_t>& out)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

fs::path from_u8(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

std::string safe_folder(const std::string& key)
{
    std::string o;
    for (char c : key) {
        o += (std::isalnum((unsigned char)c) || c == '_' || c == '-') ? c : '_';
    }
    return o;
}

} // namespace

const FkdTable* nmon_table()
{
    return fkd_table_find("monster");
}

bool nmon_key_ok(const std::string& key, std::string& why)
{
    if (key.empty() || key.size() > NMON_KEY_MAX) {
        why = "a key has 1 to 47 characters";
        return false;
    }
    for (char c : key) {
        if (!std::isalnum((unsigned char)c) && c != '_' && c != '-') {
            why = std::string("a key has only letters, digits, '_' and '-' (not '") + c + "')";
            return false;
        }
    }
    return true;
}

int32_t nmon_donor_value(const FkdDb* db, const NewMonster& m, const FkdField* f)
{
    return db != nullptr ? fkd_get(db, nmon_table(), m.donor, f, 1) : 0;
}

int32_t nmon_value(const FkdDb* db, const NewMonster& m, const FkdField* f)
{
    auto it = m.vals.find(f->key);
    return it != m.vals.end() ? it->second : nmon_donor_value(db, m, f);
}

bool nmon_member_check(const FkdField* f, int64_t v, std::string& why)
{
    char w[300];
    if (std::strcmp(f->key, "book_order") == 0 || std::strcmp(f->key, "alpha_order") == 0) {
        /* 16-bit in a mod folder: the card menu's grid shows four digits */
        if (v < 0 || v > NMON_ORDER_LAST) {
            why = std::string(f->key) + " " + std::to_string(v) + " is out of range (0 to " + std::to_string(NMON_ORDER_LAST) + ")";
            return false;
        }
        return true;
    }
    if (!fkd_check(nmon_table(), f, v, w, sizeof w)) {
        why = w;
        return false;
    }
    return true;
}

bool nmon_set_value(const FkdDb* db, NewMonster& m, const FkdField* f, int64_t v, std::string& why)
{
    if (!nmon_member_check(f, v, why)) {
        return false;
    }
    if (std::strcmp(f->key, "fx_module") == 0 && !nmon_fx_module_ok((int)v)) {
        why = "fx_module " + std::to_string(v) + " names no effect module: the game refuses it (a slot that holds one, or 4095 for none)";
        return false;
    }
    if ((int32_t)v == nmon_donor_value(db, m, f)) {
        m.vals.erase(f->key);
    } else {
        m.vals[f->key] = (int32_t)v;
    }
    return true;
}

std::string nmon_donor_text(const FkdDb* db, const NewMonster& m, const FkdField* f, bool* wide)
{
    FkdBuf b{};
    int w = 0, msg = fkd_field_message(nmon_table(), m.donor, f);
    std::string s;

    if (db != nullptr && msg >= 0 && fkd_text_get(db, msg, 1, &b, &w)) {
        s.assign(b.p != nullptr ? b.p : "", b.n);
    }
    fkd_buf_free(&b);
    if (wide != nullptr) {
        *wide = w != 0;
    }
    return s;
}

std::string nmon_text(const FkdDb* db, const NewMonster& m, const FkdField* f, bool* wide)
{
    auto it = m.texts.find(f->key);
    if (it != m.texts.end() && it->second.set) {
        if (wide != nullptr) {
            *wide = it->second.wide;
        }
        return it->second.text;
    }
    return nmon_donor_text(db, m, f, wide);
}

static bool text_ok(const FkdDb* db, const std::string& text, bool wide, std::string& why)
{
    uint16_t codes[512];
    char w[300];

    if (text.empty()) {
        why = "a text cannot be empty";
        return false;
    }
    int n = fkd_text_to_codes(db, text.c_str(), wide ? 1 : 0, codes, 512, w, sizeof w);
    if (n <= 0) {
        why = w;
        return false;
    }
    if (n > NMON_TEXT_MAX_CHARS) {
        why = "the game takes at most 250 characters for a text of a mod (this one has " + std::to_string(n) + ")";
        return false;
    }
    return true;
}

bool nmon_set_text(const FkdDb* db, NewMonster& m, const FkdField* f, const std::string& text, bool wide, std::string& why)
{
    if (!text_ok(db, text, wide, why)) {
        return false;
    }
    bool dw = false;
    std::string d = nmon_donor_text(db, m, f, &dw);
    if (d == text && dw == wide) {
        m.texts.erase(f->key);
    } else {
        NmText& t = m.texts[f->key];
        t.set = true;
        t.text = text;
        t.wide = wide;
    }
    return true;
}

bool nmon_set(const FkdDb* db, NewMonster& m, const std::string& key, const std::string& value, std::string& why)
{
    long long v = 0;

    if (key == "key") {
        if (!nmon_key_ok(value, why)) {
            return false;
        }
        m.key = value;
        return true;
    }
    if (key == "id") {
        if (value == "auto" || value == "0" || value.empty()) {
            m.id = 0;
            return true;
        }
        if (!parse_int(value, v) || v < NMON_ID_FIRST || v > NMON_ID_LAST) {
            why = "a fixed id is " + std::to_string(NMON_ID_FIRST) + " to " + std::to_string(NMON_ID_LAST) + " (or auto)";
            return false;
        }
        if (nmon_id_reserved((int)v)) {
            why = std::to_string(v) + " is a reserved id: the game never defines a monster there (255, 439, 530 and 531)";
            return false;
        }
        m.id = (int)v;
        return true;
    }
    if (key == "donor") {
        if (!parse_int(value, v) || v < 0 || v > NMON_DONOR_LAST) {
            why = "a donor is a roster monster, 0 to " + std::to_string(NMON_DONOR_LAST);
            return false;
        }
        /* the edits stay; those equal to the new donor's values are dropped */
        m.donor = (int)v;
        for (auto it = m.vals.begin(); it != m.vals.end();) {
            const FkdField* f = value_field(it->first);
            it = f != nullptr && it->second == nmon_donor_value(db, m, f) ? m.vals.erase(it) : std::next(it);
        }
        return true;
    }
    if (key == "basic_effect") {
        if (value == "donor" || value.empty() || value == "-1") {
            m.basic_effect = -1;
            return true;
        }
        if (!parse_int(value, v) || v < 0 || v > NMON_BASIC_EFFECT_LAST) {
            why = "basic_effect is a basic-attack module, 0 to 182 (or donor)";
            return false;
        }
        m.basic_effect = (int)v;
        return true;
    }
    if (key == "effect_skin") {
        std::string w;
        if (!value.empty() && !nmon_key_ok(value, w)) {
            why = "effect_skin names a skin: " + w;
            return false;
        }
        m.effect_skin = value;
        return true;
    }
    if (const FkdField* f = text_field(key)) {
        return nmon_set_text(db, m, f, value, false, why);
    }
    if (const FkdField* f = value_field(key)) {
        int64_t raw = 0;
        char w[300];
        if (!fkd_parse(db, nmon_table(), m.donor, f, value.c_str(), &raw, w, sizeof w)) {
            why = w;
            return false;
        }
        return nmon_set_value(db, m, f, raw, why);
    }
    why = "no entry " + key + " (key, id, donor, basic_effect, effect_skin, a monster member or a text)";
    return false;
}

NewMonster nmon_make(const FkdDb* db, int donor, const std::vector<NewMonster>& set)
{
    NewMonster m;
    std::set<std::string> keys;

    for (const NewMonster& o : set) {
        keys.insert(o.key);
    }
    m.donor = donor;
    for (int n = 1;; n++) {
        std::string k = "my_monster_" + std::to_string(n);
        if (keys.count(k) == 0) {
            m.key = k;
            break;
        }
    }
    (void)db;
    return m;
}

std::vector<int> nmon_plan_ids(const std::vector<NewMonster>& set)
{
    std::vector<int> ids(set.size(), 0);
    std::set<int> used;

    for (size_t i = 0; i < set.size(); i++) {
        if (set[i].id != 0 && used.insert(set[i].id).second) {
            ids[i] = set[i].id;
        }
    }
    int next = NMON_ID_FIRST;
    for (size_t i = 0; i < set.size(); i++) {
        if (set[i].id != 0) {
            continue;
        }
        while (next <= NMON_ID_LAST && (used.count(next) != 0 || nmon_id_reserved(next))) {
            next++;
        }
        if (next > NMON_ID_LAST) {
            break;
        }
        ids[i] = next;
        used.insert(next);
    }
    return ids;
}

bool nmon_fx_module_ok(int v)
{
    return v == 0xFFF || std::find(std::begin(k_fx_modules), std::end(k_fx_modules), v) != std::end(k_fx_modules);
}

bool nmon_model_ok(const std::vector<uint8_t>& b, std::string& why)
{
    if (b.size() < 0x20) {
        why = "not a model archive (too short)";
        return false;
    }
    if (b.size() > NMON_MODEL_MAX) {
        why = "the model is " + std::to_string(b.size()) + " bytes, over the game's 524,288 (a record of MONSTER.MRG)";
        return false;
    }
    uint32_t size = be32(b.data()), data = be32(b.data() + 4), nrel = be32(b.data() + 8), npub = be32(b.data() + 12), next = be32(b.data() + 16);
    uint64_t tables = 0x20ull + data + 4ull * nrel + 8ull * (npub + next);
    if (size < 0x20 || size > b.size() || tables > size) {
        why = "not a model archive (its header does not fit the file)";
        return false;
    }
    return true;
}

bool nmon_picture_ok(const std::vector<uint8_t>& b, std::string& why)
{
    if (b.size() < 0x40 || be32(b.data()) != 0x0020AF30u) {
        why = "not a texture file (TPL)";
        return false;
    }
    if (b.size() > NMON_PICTURE_SIZE) {
        why = "the picture is " + std::to_string(b.size()) + " bytes, over the game's 4,672 (a record of PICTURE.MRG)";
        return false;
    }
    uint32_t n = be32(b.data() + 4), tab = be32(b.data() + 8);
    if (n < 1 || tab + 8 > b.size()) {
        why = "the texture file has no image";
        return false;
    }
    uint32_t hdr = be32(b.data() + tab);
    if (hdr + 0x24 > b.size()) {
        why = "the texture file's image header is outside the file";
        return false;
    }
    int h = (b[hdr] << 8) | b[hdr + 1], w = (b[hdr + 2] << 8) | b[hdr + 3];
    uint32_t fmt = be32(b.data() + hdr + 4), data = be32(b.data() + hdr + 8);
    if (w != NMON_PICTURE_SIDE || h != NMON_PICTURE_SIDE || fmt != 14 || data + 0x1200 > b.size()) {
        why = "a card picture is a 96 x 96 CMPR image (this one is " + std::to_string(w) + " x " + std::to_string(h) + ", format " + std::to_string(fmt) + ")";
        return false;
    }
    return true;
}

std::vector<uint8_t> nmon_picture_from_rgba(const uint8_t* rgba, int w, int h, const uint8_t* header)
{
    std::vector<uint8_t> px((size_t)NMON_PICTURE_SIDE * NMON_PICTURE_SIDE * 4);
    for (int y = 0; y < NMON_PICTURE_SIDE; y++) {
        int y0 = y * h / NMON_PICTURE_SIDE, y1 = std::max(y0 + 1, (y + 1) * h / NMON_PICTURE_SIDE);
        for (int x = 0; x < NMON_PICTURE_SIDE; x++) {
            int x0 = x * w / NMON_PICTURE_SIDE, x1 = std::max(x0 + 1, (x + 1) * w / NMON_PICTURE_SIDE);
            unsigned acc[3] = { 0, 0, 0 }, n = 0;
            for (int sy = y0; sy < y1; sy++) {
                for (int sx = x0; sx < x1; sx++) {
                    const uint8_t* s = rgba + ((size_t)sy * w + sx) * 4;
                    for (int c = 0; c < 3; c++) {
                        acc[c] += (unsigned)s[c] * s[3] / 255; /* on black: the game's pictures are opaque */
                    }
                    n++;
                }
            }
            uint8_t* d = &px[((size_t)y * NMON_PICTURE_SIDE + x) * 4];
            for (int c = 0; c < 3; c++) {
                d[c] = (uint8_t)(acc[c] / n);
            }
            d[3] = 255;
        }
    }
    MvImage im{};
    im.w = NMON_PICTURE_SIDE;
    im.h = NMON_PICTURE_SIDE;
    im.rgba = px.data();
    size_t tn = 0;
    uint8_t* tex = mv_gx_encode(&im, MV_TF_CMPR, 1, &tn);
    std::vector<uint8_t> out(NMON_PICTURE_SIZE, 0);
    if (header != nullptr) {
        std::memcpy(out.data(), header, 0x40);
    } else {
        put32(out, 0, 0x0020AF30u);
        put32(out, 4, 1);
        put32(out, 8, 0xC);
        put32(out, 0xC, 0x14);
        put32(out, 0x10, 0);
        out[0x14] = 0;
        out[0x15] = NMON_PICTURE_SIDE;
        out[0x16] = 0;
        out[0x17] = NMON_PICTURE_SIDE;
        put32(out, 0x18, 14);
        put32(out, 0x1C, 0x40);
        put32(out, 0x28, 1);
        put32(out, 0x2C, 1);
    }
    if (tex != nullptr) {
        std::memcpy(out.data() + 0x40, tex, std::min(tn, (size_t)(NMON_PICTURE_SIZE - 0x40)));
        std::free(tex);
    }
    return out;
}

std::vector<NmIssue> nmon_check(const FkdDb* db, const std::vector<NewMonster>& set, const std::vector<std::string>* skins)
{
    std::vector<NmIssue> v;
    auto add = [&](int level, int mon, const std::string& t) {
        NmIssue i;
        i.level = level;
        i.mon = mon;
        i.text = t;
        v.push_back(i);
    };
    if ((int)set.size() > NMON_MAX) {
        add(2, -1, "the game takes " + std::to_string(NMON_MAX) + " new monsters (ids " + std::to_string(NMON_ID_FIRST) + " to " + std::to_string(NMON_ID_LAST) + "); the list has " +
                       std::to_string(set.size()));
    }
    std::map<std::string, int> keys;
    std::map<int, int> ids;
    for (size_t i = 0; i < set.size(); i++) {
        const NewMonster& m = set[i];
        std::string why;
        int mi = (int)i;

        if (!nmon_key_ok(m.key, why)) {
            add(2, mi, "key \"" + m.key + "\": " + why);
        } else if (keys.count(m.key) != 0) {
            add(2, mi, "the key " + m.key + " is also monster " + std::to_string(keys[m.key] + 1) + "'s: a key names one monster");
        } else {
            keys[m.key] = mi;
        }
        if (m.id != 0) {
            if (m.id < NMON_ID_FIRST || m.id > NMON_ID_LAST) {
                add(2, mi, "the fixed id " + std::to_string(m.id) + " is outside " + std::to_string(NMON_ID_FIRST) + " to " + std::to_string(NMON_ID_LAST));
            } else if (nmon_id_reserved(m.id)) {
                add(2, mi, "the fixed id " + std::to_string(m.id) + " is reserved: the game never defines a monster there (255, 439, 530 and 531)");
            } else if (ids.count(m.id) != 0) {
                add(2, mi, "the fixed id " + std::to_string(m.id) + " is also " + set[(size_t)ids[m.id]].key + "'s: the game adds only the first");
            } else {
                ids[m.id] = mi;
            }
        }
        if (m.donor < 0 || m.donor > NMON_DONOR_LAST) {
            add(2, mi, "the donor " + std::to_string(m.donor) + " is not a roster monster (0 to 176)");
        }
        for (const auto& kv : m.vals) {
            const FkdField* f = value_field(kv.first);
            char w[300];
            if (f == nullptr) {
                add(2, mi, "no member " + kv.first);
            } else if (!nmon_member_check(f, kv.second, why)) {
                (void)w;
                add(2, mi, why);
            } else if (kv.first == "fx_module" && !nmon_fx_module_ok(kv.second)) {
                add(2, mi, "fx_module " + std::to_string(kv.second) + " names no effect module: the game refuses the entry");
            }
        }
        if (m.vals.count("fx_module") == 0 && db != nullptr) {
            int32_t fx = nmon_value(db, m, value_field("fx_module"));
            if (!nmon_fx_module_ok(fx)) {
                add(1, mi, "the donor's Special module " + std::to_string(fx) + " names no effect module the game has");
            }
        }
        for (const auto& kv : m.texts) {
            if (kv.second.set && !text_ok(db, kv.second.text, kv.second.wide, why)) {
                add(2, mi, kv.first + ": " + why);
            }
        }
        if (!m.model.empty() && !nmon_model_ok(m.model, why)) {
            add(2, mi, "model: " + why);
        }
        if (!m.picture.empty() && !nmon_picture_ok(m.picture, why)) {
            add(2, mi, "picture: " + why);
        }
        if (m.basic_effect > 182) {
            add(1, mi, "basic_effect " + std::to_string(m.basic_effect) + " holds no module: the basic attack shows no effect");
        }
        if (!m.effect_skin.empty() && (skins == nullptr || std::find(skins->begin(), skins->end(), m.effect_skin) == skins->end())) {
            add(1, mi, "effect_skin \"" + m.effect_skin + "\": no skin of that name in the Effect skins tab, so another installed mod must define it "
                           "([effect_skin." + m.effect_skin + "])");
        }
        if (m.texts.count("name") == 0) {
            add(1, mi, "it has its donor's name: the card menu would show two monsters of that name");
        }
        if (!m.model.empty() && m.vals.count("card_number") != 0) {
            /* the game finds an own model through the card number: a number another monster has is replaced by a free one */
            int cn = m.vals.at("card_number");
            if (cn < 0 || cn > NMON_CARD_LAST) {
                add(2, mi, "card_number " + std::to_string(cn) + ": a monster with its own model takes 0 to " + std::to_string(NMON_CARD_LAST));
            } else {
                int other = -1;
                for (size_t j = 0; j < set.size() && other < 0; j++) {
                    if (j != i && set[j].vals.count("card_number") != 0 && set[j].vals.at("card_number") == cn) {
                        other = (int)j;
                    }
                }
                int retail = -1;
                if (db != nullptr) {
                    const FkdField* cf = value_field("card_number");
                    for (int r = 0; r < nmon_table()->rows && cf != nullptr && retail < 0; r++) {
                        if (fkd_get(db, nmon_table(), r, cf, 1) == cn) {
                            retail = r;
                        }
                    }
                }
                if (other >= 0) {
                    add(2, mi, "card_number " + std::to_string(cn) + " is also " + set[(size_t)other].key + "'s: a monster with its own model needs "
                               "a number no other monster has (the game finds the model through it)");
                } else if (retail >= 0) {
                    char rn[96] = "";
                    fkd_row_name(db, nmon_table(), retail, rn, sizeof rn);
                    add(2, mi, "card_number " + std::to_string(cn) + " is monster " + std::to_string(retail) + "'s (" + rn +
                                   "): a monster with its own model needs a number no other monster has (the game finds the model through it)");
                }
            }
        }
    }
    std::vector<int> plan = nmon_plan_ids(set);
    for (size_t i = 0; i < set.size(); i++) {
        if (plan[i] == 0 && set[i].id == 0) {
            add(2, (int)i, "no id is left for it");
        }
    }
    return v;
}

std::string nmon_toml(const FkdDb* db, const std::vector<NewMonster>& set)
{
    const FkdTable* t = nmon_table();
    std::string o = "# New monsters: each starts as a copy of its donor (every member, its texts, model, picture, sounds and basic-attack\n"
                    "# effect); the entries below are what differs from the donor.\n";
    char line[600];

    for (const NewMonster& m : set) {
        char dn[96] = "";
        if (db != nullptr) {
            fkd_row_name(db, t, m.donor, dn, sizeof dn);
        }
        o += "\n[new_monster." + m.key + "]\n";
        std::snprintf(line, sizeof line, "donor = %d%s%s\n", m.donor, dn[0] ? "  # " : "", dn);
        o += line;
        if (m.id != 0) {
            o += "id = " + std::to_string(m.id) + "\n";
        }
        std::string folder = "monsters/" + safe_folder(m.key) + "/";
        if (!m.model.empty()) {
            o += "model = \"" + folder + "model.dat\"\n";
        }
        if (!m.picture.empty()) {
            o += "picture = \"" + folder + "picture.tpl\"\n";
        }
        for (const char* k : k_text_keys) {
            auto it = m.texts.find(k);
            if (it == m.texts.end() || !it->second.set) {
                continue;
            }
            const NmText& tx = it->second;
            if ((!tx.wide && printable_ascii(tx.text)) || db == nullptr) {
                o += std::string(k) + " = " + toml_string(tx.text) + "\n";
            } else {
                uint16_t codes[512];
                char w[300];
                int n = fkd_text_to_codes(db, tx.text.c_str(), tx.wide ? 1 : 0, codes, 512, w, sizeof w);
                std::string a;
                for (int i = 0; i < n; i++) {
                    a += (i ? ", " : "") + std::to_string(codes[i]);
                }
                std::string c = tx.text;
                std::replace(c.begin(), c.end(), '\n', ' ');
                o += std::string(k) + " = [" + a + "]  # " + c + "\n";
            }
        }
        for (int i = 0; i < t->nf; i++) {
            const FkdField* f = &t->f[i];
            auto it = m.vals.find(f->key);
            if (f->width == 0 || it == m.vals.end()) {
                continue;
            }
            int32_t v = it->second;
            if (f->type == FKD_T_HEX) {
                std::snprintf(line, sizeof line, "%s = 0x%X\n", f->key, (unsigned)v);
            } else {
                std::snprintf(line, sizeof line, "%s = %d\n", f->key, v);
            }
            o += line;
        }
        if (m.basic_effect >= 0) {
            o += "basic_effect = " + std::to_string(m.basic_effect) + "\n";
        }
        if (!m.effect_skin.empty()) {
            o += "effect_skin = " + toml_string(m.effect_skin) + "\n";
        }
        for (const std::string& x : m.extra) {
            o += x + "\n";
        }
    }
    return o;
}

const char* nmon_patch_path()
{
    return "mod:monsters";
}

std::vector<uint8_t> nmon_bundle(const FkdDb* db, const std::vector<NewMonster>& set)
{
    struct F {
        std::string path;
        const uint8_t* p;
        size_t n;
    };
    std::string toml = nmon_toml(db, set);
    std::vector<F> files;
    files.push_back({ NMON_TOML_FILE, (const uint8_t*)toml.data(), toml.size() });
    for (const NewMonster& m : set) {
        std::string folder = "monsters/" + safe_folder(m.key) + "/";
        if (!m.model.empty()) {
            files.push_back({ folder + "model.dat", m.model.data(), m.model.size() });
        }
        if (!m.picture.empty()) {
            files.push_back({ folder + "picture.tpl", m.picture.data(), m.picture.size() });
        }
    }
    std::vector<uint8_t> b = { 'F', 'K', 'M', 'B' };
    append32(b, (uint32_t)files.size());
    for (const F& f : files) {
        b.push_back((uint8_t)(f.path.size() >> 8));
        b.push_back((uint8_t)f.path.size());
        b.insert(b.end(), f.path.begin(), f.path.end());
        append32(b, (uint32_t)f.n);
        b.insert(b.end(), f.p, f.p + f.n);
    }
    return b;
}

uint64_t nmon_hash(const std::vector<NewMonster>& set)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        for (size_t i = 0; i < n; i++) {
            h = (h ^ b[i]) * 1099511628211ull;
        }
    };
    std::string t = nmon_toml(nullptr, set);
    mix(t.data(), t.size());
    for (const NewMonster& m : set) {
        mix(m.model.data(), m.model.size());
        mix(m.picture.data(), m.picture.size());
        for (const auto& kv : m.texts) { /* nmon_toml without a db writes no glyph codes */
            mix(kv.second.text.data(), kv.second.text.size());
            mix(&kv.second.wide, 1);
        }
    }
    return h;
}

/* ---- reading a mod folder back ----------------------------------------------------------------------------------------------- */

namespace {

struct Val {
    enum Kind { None, Int, Str, Arr } kind = None;
    long long i = 0;
    std::string s;
    std::vector<long long> a;
};

/* A value: an integer, a string ("..." with escapes, '...' literal) or an array of integers. */
bool parse_value(const std::string& v0, Val& out)
{
    std::string v = trim(v0);
    if (v.empty()) {
        return false;
    }
    if (v[0] == '"' || v[0] == '\'') {
        char q = v[0];
        for (size_t i = 1; i < v.size(); i++) {
            char c = v[i];
            if (c == q) {
                out.kind = Val::Str;
                return true;
            }
            if (q == '"' && c == '\\' && i + 1 < v.size()) {
                char e = v[++i];
                if (e == 'u' && i + 4 < v.size()) {
                    unsigned cp = (unsigned)std::strtoul(v.substr(i + 1, 4).c_str(), nullptr, 16);
                    out.s += cp < 0x80 ? (char)cp : '?';
                    i += 4;
                } else {
                    out.s += e == 'n' ? '\n' : e == 't' ? '\t' : e;
                }
            } else {
                out.s += c;
            }
        }
        return false;
    }
    size_t h = v.find('#');
    if (h != std::string::npos) {
        v = trim(v.substr(0, h));
    }
    if (!v.empty() && v[0] == '[') {
        if (v.back() != ']') {
            return false;
        }
        std::string body = v.substr(1, v.size() - 2);
        size_t p = 0;
        out.kind = Val::Arr;
        while (p < body.size()) {
            size_t c = body.find(',', p);
            std::string e = trim(body.substr(p, c == std::string::npos ? std::string::npos : c - p));
            long long x;
            if (!e.empty()) {
                if (!parse_int(e, x)) {
                    return false;
                }
                out.a.push_back(x);
            }
            p = c == std::string::npos ? body.size() : c + 1;
        }
        return true;
    }
    if (v == "true" || v == "false") {
        out.kind = Val::Int;
        out.i = v == "true";
        return true;
    }
    if (!parse_int(v, out.i)) {
        return false;
    }
    out.kind = Val::Int;
    return true;
}

} // namespace

bool nmon_read_mod(const FkdDb* db, const std::string& dir, std::vector<NewMonster>& out, std::vector<std::string>& notes, std::string& why)
{
    std::vector<fs::path> files;
    std::error_code ec;
    fs::path root = from_u8(dir);

    out.clear();
    for (const auto& e : fs::directory_iterator(root / "data", ec)) {
        if (e.is_regular_file() && e.path().extension() == ".toml") {
            files.push_back(e.path());
        }
    }
    if (ec || files.empty()) {
        why = "the folder has no data/*.toml files";
        return false;
    }
    std::sort(files.begin(), files.end()); /* the game reads them in alphabetical order */
    std::map<std::string, size_t> index;
    std::map<std::string, std::pair<std::string, std::string>> art; /* key -> model path, picture path */

    for (const fs::path& fp : files) {
        std::vector<uint8_t> raw;
        read_file(fp, raw);
        std::string txt(raw.begin(), raw.end()), fname = "data/" + fp.filename().string();
        NewMonster* cur = nullptr;
        std::string prefix;
        size_t pos = 0;
        int line_no = 0;

        while (pos < txt.size()) {
            size_t e = txt.find('\n', pos);
            std::string l = trim(txt.substr(pos, e == std::string::npos ? std::string::npos : e - pos));
            pos = e == std::string::npos ? txt.size() : e + 1;
            line_no++;
            if (l.empty() || l[0] == '#') {
                continue;
            }
            if (l[0] == '[') {
                cur = nullptr;
                size_t close = l.find(']');
                std::string sec = close == std::string::npos ? std::string() : trim(l.substr(1, close - 1));
                if (sec.rfind("new_monster.", 0) != 0) {
                    continue;
                }
                std::string rest = sec.substr(12);
                size_t dot = rest.find('.');
                std::string key = rest.substr(0, dot);
                prefix = dot == std::string::npos ? std::string() : rest.substr(dot + 1) + ".";
                if (index.count(key) == 0) {
                    index[key] = out.size();
                    NewMonster m;
                    m.key = key;
                    m.donor = -1;
                    out.push_back(m);
                }
                cur = &out[index[key]];
                continue;
            }
            size_t eq = l.find('=');
            if (cur == nullptr || eq == std::string::npos) {
                continue;
            }
            std::string k = prefix + trim(l.substr(0, eq)), vs = trim(l.substr(eq + 1));
            /* an array on several lines */
            while (!vs.empty() && vs[0] == '[' && vs.find(']') == std::string::npos && pos < txt.size()) {
                size_t e2 = txt.find('\n', pos);
                std::string more = trim(txt.substr(pos, e2 == std::string::npos ? std::string::npos : e2 - pos));
                size_t h = more.find('#');
                vs += " " + (h == std::string::npos ? more : trim(more.substr(0, h)));
                pos = e2 == std::string::npos ? txt.size() : e2 + 1;
                line_no++;
            }
            Val v;
            std::string where = fname + " line " + std::to_string(line_no) + ": new_monster." + cur->key + "." + k;
            if (!parse_value(vs, v)) {
                why = where + ": a value the toolkit cannot read";
                return false;
            }
            std::string w;
            if (k == "donor" || k == "id" || k == "basic_effect") {
                if (v.kind != Val::Int) {
                    why = where + ": needs a number";
                    return false;
                }
                if (k == "donor") {
                    if (v.i < 0 || v.i > NMON_DONOR_LAST) {
                        why = where + ": not a roster monster (0 to 176)";
                        return false;
                    }
                    cur->donor = (int)v.i; /* set before the members: they are kept as values */
                } else if (!nmon_set(db, *cur, k, std::to_string(v.i), w)) {
                    why = where + ": " + w;
                    return false;
                }
            } else if (k == "model" || k == "picture") {
                if (v.kind != Val::Str) {
                    why = where + ": needs a file name";
                    return false;
                }
                (k == "model" ? art[cur->key].first : art[cur->key].second) = v.s;
            } else if (k == "effect_skin" && v.kind == Val::Str) {
                cur->effect_skin = v.s;
            } else if (const FkdField* f = text_field(k)) {
                NmText t;
                t.set = true;
                if (v.kind == Val::Str) {
                    t.text = v.s;
                } else if (v.kind == Val::Arr && db != nullptr) {
                    std::vector<uint16_t> codes;
                    for (long long c : v.a) {
                        codes.push_back((uint16_t)c);
                    }
                    FkdBuf b{};
                    int wide = 0;
                    fkd_codes_to_text(db, codes.data(), (int)codes.size(), &b, &wide);
                    t.text.assign(b.p != nullptr ? b.p : "", b.n);
                    t.wide = wide != 0;
                    fkd_buf_free(&b);
                } else {
                    why = where + ": needs a text";
                    return false;
                }
                cur->texts[f->key] = t;
            } else if (v.kind == Val::Arr && value_field(k + ".0") != nullptr) {
                for (size_t i = 0; i < v.a.size(); i++) {
                    const FkdField* f = value_field(k + "." + std::to_string(i));
                    if (f == nullptr) {
                        why = where + ": the array is longer than the member";
                        return false;
                    }
                    cur->vals[f->key] = (int32_t)v.a[i];
                }
            } else if (const FkdField* f = value_field(k)) {
                if (v.kind != Val::Int) {
                    why = where + ": needs a number";
                    return false;
                }
                cur->vals[f->key] = (int32_t)v.i;
            } else {
                cur->extra.push_back(k + " = " + vs);
                notes.push_back(where + ": kept as it is (the toolkit does not edit it)");
            }
        }
    }
    for (NewMonster& m : out) {
        if (m.donor < 0) {
            why = "new_monster." + m.key + " has no donor";
            return false;
        }
        /* members equal to the donor's are no edits; texts equal to the donor's neither */
        for (auto it = m.vals.begin(); it != m.vals.end();) {
            const FkdField* f = value_field(it->first);
            it = f != nullptr && db != nullptr && it->second == nmon_donor_value(db, m, f) ? m.vals.erase(it) : std::next(it);
        }
        for (auto it = m.texts.begin(); it != m.texts.end();) {
            const FkdField* f = text_field(it->first);
            bool dw = false;
            std::string d = f != nullptr && db != nullptr ? nmon_donor_text(db, m, f, &dw) : std::string("");
            it = d == it->second.text && dw == it->second.wide ? m.texts.erase(it) : std::next(it);
        }
        for (auto it = m.texts.begin(); it != m.texts.end();) {
            const FkdField* f = text_field(it->first);
            bool dw = false;
            bool same = f != nullptr && db != nullptr && nmon_donor_text(db, m, f, &dw) == it->second.text && dw == it->second.wide;
            it = same ? m.texts.erase(it) : std::next(it);
        }
        auto a = art.find(m.key);
        if (a != art.end()) {
            for (int k = 0; k < 2; k++) {
                const std::string& rel = k == 0 ? a->second.first : a->second.second;
                if (rel.empty()) {
                    continue;
                }
                std::vector<uint8_t>& dst = k == 0 ? m.model : m.picture;
                if (rel.find("..") != std::string::npos || !read_file(root / from_u8(rel), dst)) {
                    why = "new_monster." + m.key + ": " + rel + " cannot be read";
                    return false;
                }
                (k == 0 ? m.model_from : m.picture_from) = rel;
            }
        }
    }
    if (out.empty()) {
        why = "the folder's data files have no [new_monster.<key>] section";
        return false;
    }
    return true;
}

} // namespace tk
