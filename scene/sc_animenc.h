/*
 * The Scene tab's animated captures: writers that take one RGBA frame at a time (nothing is kept in memory but the frame being written).
 *   APNG  - one file, 8-bit RGBA, transparency kept, frame delay 1/fps
 *   GIF   - one file, a palette of up to 256 colours per frame (median cut, no dithering), either 1-bit transparency (alpha below half is
 *           transparent) or composited over a background colour; delays in hundredths of a second (30 fps alternates 3, 3, 4)
 *   PNG   - one file per frame, <stem>_0000.png ...
 * The file is written as "<name>.partial" and renamed when the last frame is in; abort() deletes what was written.
 */
#ifndef SC_ANIMENC_H
#define SC_ANIMENC_H

#include <cstdint>
#include <memory>
#include <string>

namespace tk {

enum AnimFormat { ANIM_APNG = 0, ANIM_GIF = 1, ANIM_PNGSEQ = 2 };

struct AnimWriterSpec {
    int format = ANIM_APNG;
    std::string path;        /* the file (APNG, GIF) or the first frame's name pattern base (PNG sequence: <dir>/<stem>.png -> <stem>_0000.png) */
    int w = 0, h = 0, frames = 0, fps = 30;
    bool gif_transparent = true;
    uint8_t gif_bg[3] = { 0, 0, 0 };
};

class AnimWriter {
public:
    virtual ~AnimWriter() = default;
    virtual bool add(const uint8_t* rgba) = 0; /* w * h * 4, top row first, straight (not premultiplied) alpha */
    virtual bool finish() = 0;
    virtual void abort() = 0;
    virtual std::string error() const = 0;
    virtual uint64_t bytes() const = 0;      /* written so far */
};

std::unique_ptr<AnimWriter> anim_writer_open(const AnimWriterSpec& s, std::string& err);

/* The names a PNG sequence gets (for messages and checks). */
std::string anim_seq_name(const std::string& path, int frame);

} // namespace tk

#endif
