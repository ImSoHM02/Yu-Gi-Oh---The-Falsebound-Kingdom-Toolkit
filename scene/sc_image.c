/* The Scene tab's background images: PNG, JPG, BMP, TGA and GIF (first frame) read with stb_image (third_party/stb). */
#include "sc_image.h"

#include <stdio.h>
#include <stdlib.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_PSD
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#ifdef _WIN32
#define STBI_WINDOWS_UTF8
#endif
#include "stb_image.h"

uint8_t* sc_image_read(const char* utf8_path, int* w, int* h, char* err, int err_size)
{
    int n = 0;
    uint8_t* px = stbi_load(utf8_path, w, h, &n, 4);

    if (px == NULL) {
        snprintf(err, (size_t)err_size, "%s", stbi_failure_reason() != NULL ? stbi_failure_reason() : "cannot read the image");
        return NULL;
    }
    return px;
}

void sc_image_free(uint8_t* px)
{
    stbi_image_free(px);
}
