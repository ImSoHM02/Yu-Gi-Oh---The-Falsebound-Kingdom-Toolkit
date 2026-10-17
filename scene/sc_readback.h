/*
 * The Scene tab: reading a rectangle of the 3D picture back from the GPU (sc_readback.cpp). One read at a time: request it after the
 * picture was drawn and before the frame ends, then poll on the following frames.
 */
#ifndef SC_READBACK_H
#define SC_READBACK_H

#include <cstdint>
#include <string>
#include <vector>

namespace tk {

/* Queues the read of (x, y, w, h) of the picture drawn so far this frame (framebuffer pixels, top-left origin). False (and `why`) when it
 * cannot be queued (a read is still in flight, or the renderer refused). */
bool readback_request(int x, int y, int w, int h, std::string& why);
/* 0 while the read is in flight, 1 when `rgba` (w * h * 4, top row first) holds it, -1 when it failed (`why`). */
int readback_poll(std::vector<uint8_t>& rgba, std::string& why);
/* The size of the picture the reads come from (0 x 0 before the first read). */
void readback_source_size(int& w, int& h);

} // namespace tk

#endif
