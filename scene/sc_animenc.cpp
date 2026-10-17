/* The Scene tab's animated capture writers (sc_animenc.h): APNG and GIF written here, PNG frames through mv_png_write. */
#include "sc_animenc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

#include <zlib.h>

#include "mv_core.h"

namespace tk {
namespace {

std::filesystem::path u8p(const std::string& s)
{
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

FILE* open_w(const std::string& utf8)
{
#ifdef _WIN32
    return _wfopen(u8p(utf8).wstring().c_str(), L"wb");
#else
    return std::fopen(utf8.c_str(), "wb");
#endif
}

void put32(std::vector<uint8_t>& v, uint32_t x)
{
    v.push_back((uint8_t)(x >> 24));
    v.push_back((uint8_t)(x >> 16));
    v.push_back((uint8_t)(x >> 8));
    v.push_back((uint8_t)x);
}

void put16be(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back((uint8_t)(x >> 8));
    v.push_back((uint8_t)x);
}

class FileWriter : public AnimWriter {
protected:
    AnimWriterSpec s;
    FILE* f = nullptr;
    std::string err, partial;
    uint64_t written = 0;
    int n = 0;

    bool raw(const void* p, size_t len)
    {
        if (f == nullptr || std::fwrite(p, 1, len, f) != len) {
            err = "cannot write " + partial;
            return false;
        }
        written += len;
        return true;
    }
    bool open_partial()
    {
        partial = s.path + ".partial";
        f = open_w(partial);
        if (f == nullptr) {
            err = "cannot create " + partial;
            return false;
        }
        return true;
    }
    bool close_and_rename()
    {
        bool ok = f != nullptr && std::fclose(f) == 0;
        f = nullptr;
        std::error_code ec;
        if (ok) {
            std::filesystem::remove(u8p(s.path), ec);
            std::filesystem::rename(u8p(partial), u8p(s.path), ec);
            ok = !ec;
        }
        if (!ok) {
            err = "cannot finish " + s.path;
        }
        return ok;
    }

public:
    explicit FileWriter(const AnimWriterSpec& spec) : s(spec) {}
    ~FileWriter() override
    {
        if (f != nullptr) {
            abort();
        }
    }
    void abort() override
    {
        if (f != nullptr) {
            std::fclose(f);
            f = nullptr;
        }
        std::error_code ec;
        if (!partial.empty()) {
            std::filesystem::remove(u8p(partial), ec);
        }
    }
    std::string error() const override { return err; }
    uint64_t bytes() const override { return written; }
};

/* ---- APNG ------------------------------------------------------------------------------------------------------------------ */

class ApngWriter : public FileWriter {
    uint32_t seq = 0;
    std::vector<uint8_t> filt, z;

    bool chunk(const char* type, const std::vector<uint8_t>& data)
    {
        std::vector<uint8_t> hd;
        put32(hd, (uint32_t)data.size());
        hd.insert(hd.end(), type, type + 4);
        uLong crc = crc32(0, (const Bytef*)type, 4);
        if (!data.empty()) {
            crc = crc32(crc, data.data(), (uInt)data.size());
        }
        std::vector<uint8_t> tl;
        put32(tl, (uint32_t)crc);
        return raw(hd.data(), hd.size()) && (data.empty() || raw(data.data(), data.size())) && raw(tl.data(), tl.size());
    }

public:
    explicit ApngWriter(const AnimWriterSpec& spec) : FileWriter(spec) {}
    bool begin()
    {
        static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        std::vector<uint8_t> ihdr, actl;

        if (!open_partial() || !raw(sig, 8)) {
            return false;
        }
        put32(ihdr, (uint32_t)s.w);
        put32(ihdr, (uint32_t)s.h);
        ihdr.push_back(8);
        ihdr.push_back(6);
        ihdr.push_back(0);
        ihdr.push_back(0);
        ihdr.push_back(0);
        put32(actl, (uint32_t)s.frames);
        put32(actl, 0); /* loop for ever */
        return chunk("IHDR", ihdr) && chunk("acTL", actl);
    }
    bool add(const uint8_t* rgba) override
    {
        const size_t row = (size_t)s.w * 4;
        std::vector<uint8_t> fc;

        put32(fc, seq++);
        put32(fc, (uint32_t)s.w);
        put32(fc, (uint32_t)s.h);
        put32(fc, 0);
        put32(fc, 0);
        put16be(fc, 1);
        put16be(fc, (uint16_t)s.fps);
        fc.push_back(0); /* dispose: none */
        fc.push_back(0); /* blend: source (every frame is whole) */
        if (!chunk("fcTL", fc)) {
            return false;
        }
        /* rows with the Paeth filter */
        filt.resize((row + 1) * (size_t)s.h);
        for (int y = 0; y < s.h; y++) {
            const uint8_t* cur = rgba + row * (size_t)y;
            const uint8_t* up = y > 0 ? cur - row : nullptr;
            uint8_t* o = &filt[(row + 1) * (size_t)y];
            *o++ = 4;
            for (size_t x = 0; x < row; x++) {
                int a = x >= 4 ? cur[x - 4] : 0, b = up ? up[x] : 0, c = (up && x >= 4) ? up[x - 4] : 0;
                int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
                int pred = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                o[x] = (uint8_t)(cur[x] - pred);
            }
        }
        uLongf zl = compressBound((uLong)filt.size());
        z.resize(zl + 4);
        if (compress2(z.data() + 4, &zl, filt.data(), (uLong)filt.size(), 6) != Z_OK) {
            err = "compression failed";
            return false;
        }
        bool ok;
        if (n == 0) {
            std::vector<uint8_t> d(z.begin() + 4, z.begin() + 4 + (long)zl);
            ok = chunk("IDAT", d);
        } else {
            std::vector<uint8_t> d;
            put32(d, seq++);
            d.insert(d.end(), z.begin() + 4, z.begin() + 4 + (long)zl);
            ok = chunk("fdAT", d);
        }
        n++;
        return ok;
    }
    bool finish() override
    {
        if (n != s.frames) {
            err = "the animation has " + std::to_string(n) + " frames, " + std::to_string(s.frames) + " were announced";
            abort();
            return false;
        }
        return chunk("IEND", {}) && close_and_rename();
    }
};

/* ---- GIF ------------------------------------------------------------------------------------------------------------------- */

struct Bin {
    uint32_t count = 0;
    uint64_t r = 0, g = 0, b = 0;
};

struct Box {
    std::vector<uint16_t> keys; /* 5-5-5 colour keys */
};

class GifWriter : public FileWriter {
    std::vector<Bin> bins = std::vector<Bin>(32768);
    std::vector<uint8_t> idx;
    std::vector<int16_t> map;

    /* median cut over the used 5-5-5 bins; palette entries are the mean of the real colours in each box */
    int make_palette(int max_colours, uint8_t pal[256][3])
    {
        std::vector<Box> boxes(1);
        for (uint32_t k = 0; k < 32768; k++) {
            if (bins[k].count) {
                boxes[0].keys.push_back((uint16_t)k);
            }
        }
        if (boxes[0].keys.empty()) {
            pal[0][0] = pal[0][1] = pal[0][2] = 0;
            map.assign(32768, 0);
            return 1;
        }
        while ((int)boxes.size() < max_colours) {
            int pick = -1, axis = 0;
            uint64_t best = 0;
            for (size_t i = 0; i < boxes.size(); i++) {
                if (boxes[i].keys.size() < 2) {
                    continue;
                }
                int lo[3] = { 31, 31, 31 }, hi[3] = { 0, 0, 0 };
                uint64_t cnt = 0;
                for (uint16_t k : boxes[i].keys) {
                    int c[3] = { k >> 10, (k >> 5) & 31, k & 31 };
                    for (int a = 0; a < 3; a++) {
                        lo[a] = std::min(lo[a], c[a]);
                        hi[a] = std::max(hi[a], c[a]);
                    }
                    cnt += bins[k].count;
                }
                int ax = 0;
                for (int a = 1; a < 3; a++) {
                    if (hi[a] - lo[a] > hi[ax] - lo[ax]) {
                        ax = a;
                    }
                }
                uint64_t score = cnt * (uint64_t)(hi[ax] - lo[ax]);
                if (hi[ax] > lo[ax] && score > best) {
                    best = score;
                    pick = (int)i;
                    axis = ax;
                }
            }
            if (pick < 0) {
                break;
            }
            Box& bx = boxes[(size_t)pick];
            int sh = axis == 0 ? 10 : axis == 1 ? 5 : 0;
            std::sort(bx.keys.begin(), bx.keys.end(), [sh](uint16_t a, uint16_t b) { return ((a >> sh) & 31) < ((b >> sh) & 31); });
            uint64_t total = 0, run = 0;
            for (uint16_t k : bx.keys) {
                total += bins[k].count;
            }
            size_t cut = 1;
            for (size_t i = 0; i + 1 < bx.keys.size(); i++) {
                run += bins[bx.keys[i]].count;
                cut = i + 1;
                if (run * 2 >= total && ((bx.keys[i] >> sh) & 31) != ((bx.keys[i + 1] >> sh) & 31)) {
                    break;
                }
            }
            while (cut < bx.keys.size() && ((bx.keys[cut] >> sh) & 31) == ((bx.keys[cut - 1] >> sh) & 31)) {
                cut++;
            }
            if (cut >= bx.keys.size()) {
                cut = bx.keys.size() / 2;
            }
            Box nb;
            nb.keys.assign(bx.keys.begin() + (long)cut, bx.keys.end());
            bx.keys.resize(cut);
            boxes.push_back(std::move(nb));
        }
        map.assign(32768, -1);
        for (size_t i = 0; i < boxes.size(); i++) {
            uint64_t r = 0, g = 0, b = 0, c = 0;
            for (uint16_t k : boxes[i].keys) {
                r += bins[k].r;
                g += bins[k].g;
                b += bins[k].b;
                c += bins[k].count;
                map[k] = (int16_t)i;
            }
            pal[i][0] = (uint8_t)(r / std::max<uint64_t>(c, 1));
            pal[i][1] = (uint8_t)(g / std::max<uint64_t>(c, 1));
            pal[i][2] = (uint8_t)(b / std::max<uint64_t>(c, 1));
        }
        /* a used bin maps to the nearest entry (its own box's mean is usually it, but not always) */
        for (uint32_t k = 0; k < 32768; k++) {
            if (map[k] < 0) {
                continue;
            }
            int cr = (int)(bins[k].r / bins[k].count), cg = (int)(bins[k].g / bins[k].count), cb = (int)(bins[k].b / bins[k].count);
            int best = map[k], bd = 1 << 30;
            for (size_t i = 0; i < boxes.size(); i++) {
                int dr = cr - pal[i][0], dg = cg - pal[i][1], db = cb - pal[i][2], d = dr * dr + dg * dg + db * db;
                if (d < bd) {
                    bd = d;
                    best = (int)i;
                }
            }
            map[k] = (int16_t)best;
        }
        return (int)boxes.size();
    }

    /* GIF LZW (variable code width 9..12 bits for 8-bit pixels), data sub-blocks of up to 255 bytes */
    bool lzw(const uint8_t* px, size_t count)
    {
        const int clear = 256, eoi = 257;
        const int HS = 8192;
        std::vector<int32_t> keys(HS, -1);
        std::vector<int16_t> vals(HS);
        int next = 258, width = 9;
        uint32_t acc = 0;
        int nbits = 0;
        std::vector<uint8_t> out, block;

        auto emit = [&](int code) {
            acc |= (uint32_t)code << nbits;
            nbits += width;
            while (nbits >= 8) {
                block.push_back((uint8_t)acc);
                acc >>= 8;
                nbits -= 8;
                if (block.size() == 255) {
                    out.push_back(255);
                    out.insert(out.end(), block.begin(), block.end());
                    block.clear();
                }
            }
        };
        auto find = [&](int prefix, int c) -> int {
            int32_t key = (prefix << 8) | c;
            uint32_t h = ((uint32_t)key * 2654435761u) >> 19;
            while (keys[h] != -1) {
                if (keys[h] == key) {
                    return (int)h;
                }
                h = (h + 1) & (HS - 1);
            }
            return -(int)h - 1;
        };
        out.push_back(8); /* minimum code size */
        emit(clear);
        int prefix = count ? px[0] : 0;
        for (size_t i = 1; i < count; i++) {
            int c = px[i];
            int h = find(prefix, c);
            if (h >= 0) {
                prefix = vals[h];
                continue;
            }
            emit(prefix);
            if (next < 4096) {
                keys[-h - 1] = (prefix << 8) | c;
                vals[-h - 1] = (int16_t)next;
                if (next == (1 << width) && width < 12) {
                    width++;
                }
                next++;
            } else {
                emit(clear);
                std::fill(keys.begin(), keys.end(), -1);
                next = 258;
                width = 9;
            }
            prefix = c;
        }
        emit(prefix);
        emit(eoi);
        if (nbits > 0) {
            block.push_back((uint8_t)acc);
        }
        if (!block.empty()) {
            out.push_back((uint8_t)block.size());
            out.insert(out.end(), block.begin(), block.end());
        }
        out.push_back(0);
        return raw(out.data(), out.size());
    }

public:
    explicit GifWriter(const AnimWriterSpec& spec) : FileWriter(spec) {}
    bool begin()
    {
        if (s.w > 65535 || s.h > 65535) {
            err = "a GIF is at most 65535 pixels a side";
            return false;
        }
        if (!open_partial()) {
            return false;
        }
        std::vector<uint8_t> h = { 'G', 'I', 'F', '8', '9', 'a' };
        h.push_back((uint8_t)s.w);
        h.push_back((uint8_t)(s.w >> 8));
        h.push_back((uint8_t)s.h);
        h.push_back((uint8_t)(s.h >> 8));
        h.push_back(0); /* no global colour table */
        h.push_back(0);
        h.push_back(0);
        static const uint8_t loop[19] = { 0x21, 0xFF, 0x0B, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 0x03, 0x01, 0x00, 0x00, 0x00 };
        h.insert(h.end(), loop, loop + 19);
        return raw(h.data(), h.size());
    }
    bool add(const uint8_t* rgba) override
    {
        const size_t np = (size_t)s.w * s.h;
        const bool tr = s.gif_transparent;
        uint8_t pal[256][3] = {};

        for (Bin& b : bins) {
            b = Bin{};
        }
        idx.resize(np);
        /* the colours as shown: over the background colour when there is no transparency */
        auto colour = [&](size_t i, int out[3]) {
            const uint8_t* p = rgba + i * 4;
            for (int k = 0; k < 3; k++) {
                out[k] = tr ? p[k] : (p[k] * p[3] + s.gif_bg[k] * (255 - p[3]) + 127) / 255;
            }
        };
        for (size_t i = 0; i < np; i++) {
            if (tr && rgba[i * 4 + 3] < 128) {
                continue;
            }
            int c[3];
            colour(i, c);
            Bin& b = bins[(size_t)((c[0] >> 3) << 10 | (c[1] >> 3) << 5 | (c[2] >> 3))];
            b.count++;
            b.r += (uint64_t)c[0];
            b.g += (uint64_t)c[1];
            b.b += (uint64_t)c[2];
        }
        int ncol = make_palette(tr ? 255 : 256, pal);
        int tidx = tr ? 255 : -1;
        for (size_t i = 0; i < np; i++) {
            if (tr && rgba[i * 4 + 3] < 128) {
                idx[i] = (uint8_t)tidx;
                continue;
            }
            int c[3];
            colour(i, c);
            idx[i] = (uint8_t)map[(size_t)((c[0] >> 3) << 10 | (c[1] >> 3) << 5 | (c[2] >> 3))];
        }
        (void)ncol;
        /* delay in hundredths: the frame's share of the running time (30 fps: 3, 3, 4); never below 2 (players slow 0 and 1 down) */
        int d0 = (int)std::lround((double)n * 100.0 / s.fps), d1 = (int)std::lround((double)(n + 1) * 100.0 / s.fps);
        int delay = std::max(2, d1 - d0);
        std::vector<uint8_t> h = { 0x21, 0xF9, 0x04 };
        h.push_back((uint8_t)((tr ? 2 : 1) << 2 | (tr ? 1 : 0)));
        h.push_back((uint8_t)delay);
        h.push_back((uint8_t)(delay >> 8));
        h.push_back((uint8_t)(tr ? tidx : 0));
        h.push_back(0);
        h.push_back(0x2C);
        for (int v : { 0, 0, s.w, s.h }) {
            h.push_back((uint8_t)v);
            h.push_back((uint8_t)(v >> 8));
        }
        h.push_back(0x87); /* local colour table of 256 entries */
        for (int i = 0; i < 256; i++) {
            h.push_back(pal[i][0]);
            h.push_back(pal[i][1]);
            h.push_back(pal[i][2]);
        }
        n++;
        return raw(h.data(), h.size()) && lzw(idx.data(), np);
    }
    bool finish() override
    {
        uint8_t t = 0x3B;
        return raw(&t, 1) && close_and_rename();
    }
};

/* ---- PNG frames ------------------------------------------------------------------------------------------------------------ */

class SeqWriter : public AnimWriter {
    AnimWriterSpec s;
    std::vector<std::string> done;
    std::string err;
    uint64_t written = 0;

public:
    explicit SeqWriter(const AnimWriterSpec& spec) : s(spec) {}
    bool add(const uint8_t* rgba) override
    {
        std::string name = anim_seq_name(s.path, (int)done.size());
        std::string native = name;
#ifdef _WIN32
        native = u8p(name).string(); /* mv_png_write opens a narrow path */
#endif
        if (!mv_png_write(native.c_str(), rgba, s.w, s.h)) {
            err = "cannot write " + name;
            return false;
        }
        done.push_back(name);
        std::error_code ec;
        written += std::filesystem::file_size(u8p(name), ec);
        return true;
    }
    bool finish() override { return (int)done.size() == s.frames; }
    void abort() override
    {
        std::error_code ec;
        for (const std::string& n : done) {
            std::filesystem::remove(u8p(n), ec);
        }
        done.clear();
    }
    std::string error() const override { return err; }
    uint64_t bytes() const override { return written; }
};

} // namespace

std::string anim_seq_name(const std::string& path, int frame)
{
    std::filesystem::path p = u8p(path);
    std::u8string stem = p.stem().u8string();
    char b[16];
    std::snprintf(b, sizeof(b), "_%04d.png", frame);
    std::filesystem::path out = p.parent_path() / std::filesystem::path(stem + std::u8string((const char8_t*)b));
    std::u8string s = out.u8string();
    return std::string(s.begin(), s.end());
}

std::unique_ptr<AnimWriter> anim_writer_open(const AnimWriterSpec& s, std::string& err)
{
    if (s.w <= 0 || s.h <= 0 || s.frames <= 0 || s.fps <= 0) {
        err = "nothing to write";
        return nullptr;
    }
    if (s.format == ANIM_APNG) {
        auto w = std::make_unique<ApngWriter>(s);
        if (!w->begin()) {
            err = w->error();
            return nullptr;
        }
        return w;
    }
    if (s.format == ANIM_GIF) {
        auto w = std::make_unique<GifWriter>(s);
        if (!w->begin()) {
            err = w->error();
            return nullptr;
        }
        return w;
    }
    return std::make_unique<SeqWriter>(s);
}

} // namespace tk
