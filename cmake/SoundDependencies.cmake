# What engine/sound needs to play audio files: miniaudio (decoding WAV, MP3
# and FLAC, mixing, and the sound card on each platform) and stb_vorbis
# (Ogg Vorbis, which miniaudio decodes through it). Each is a single file,
# downloaded at configure time from a pinned tag or commit and checked
# against its SHA-256, the same way cmake/GuiDependencies.cmake fetches
# stb_truetype. Both are listed with their licences in
# THIRD_PARTY_NOTICES.md.
#
# Not part of the prebuilt dependency bundle: engine/sound/miniaudio_impl.c
# compiles them as one C file.
#
# On Linux miniaudio opens PulseAudio, PipeWire's Pulse server or ALSA at
# run time (dlopen), so the build needs no audio development packages.

set(GOBLOCKS_SOUND_DIR ${CMAKE_BINARY_DIR}/third_party/sound)

# miniaudio 0.11.25, https://github.com/mackron/miniaudio (public domain or
# MIT No Attribution, our choice).
set(GOBLOCKS_MINIAUDIO_TAG 0.11.25)
set(GOBLOCKS_MINIAUDIO_URL https://raw.githubusercontent.com/mackron/miniaudio/${GOBLOCKS_MINIAUDIO_TAG})
file(DOWNLOAD ${GOBLOCKS_MINIAUDIO_URL}/miniaudio.h ${GOBLOCKS_SOUND_DIR}/miniaudio.h
     EXPECTED_HASH SHA256=ac7af4de748b7e26b777f37e01cee313a308a7296a3eb080e2906b320cc55c89)
file(DOWNLOAD ${GOBLOCKS_MINIAUDIO_URL}/LICENSE ${GOBLOCKS_SOUND_DIR}/miniaudio.LICENSE.txt
     EXPECTED_HASH SHA256=457f1b500e0adf6bc059edddfa78a2f62012e7c3bb43476c20e0bd23b25ba0eb)

# stb_vorbis v1.25 (MIT or public domain), from the same pinned stb commit
# as cmake/GuiDependencies.cmake.
file(DOWNLOAD https://raw.githubusercontent.com/nothings/stb/${GOBLOCKS_STB_COMMIT}/stb_vorbis.c
     ${GOBLOCKS_SOUND_DIR}/stb_vorbis.c
     EXPECTED_HASH SHA256=97a8febc738e6a29fafc8d8bc557c7f17ad3db7ba6544485f59395cc6008b764)

install(FILES ${GOBLOCKS_SOUND_DIR}/miniaudio.LICENSE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
