/* The one place miniaudio and stb_vorbis are compiled. The order is the
   one miniaudio's documentation gives: stb_vorbis's declarations first, so
   miniaudio turns on its Ogg Vorbis decoder, then miniaudio, then
   stb_vorbis's code. No GoBlocks code lives here. */
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
