/* The Scene tab's background images (sc_image.c). */
#ifndef SC_IMAGE_H
#define SC_IMAGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* RGBA8, top row first; free with sc_image_free. NULL and a reason on failure. The path is UTF-8. */
uint8_t* sc_image_read(const char* utf8_path, int* w, int* h, char* err, int err_size);
void sc_image_free(uint8_t* px);

#ifdef __cplusplus
}
#endif

#endif
