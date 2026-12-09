# What engine/gui needs to draw text and images: the stb_truetype glyph
# rasteriser, the stb_image image loader, and one font, Source Sans 3
# Regular. Each is a single file, downloaded at configure time from a
# pinned commit and checked against its SHA-256, so a changed upstream file
# stops the build instead of slipping in. All are listed with their
# licences in THIRD_PARTY_NOTICES.md.
#
# Not part of the prebuilt dependency bundle: there is nothing to compile
# ahead of time (two headers and a font file).
#
# The font is turned into a C++ array (gui_font_data.cpp in the build
# folder) so the program needs no font file at run time, the same way the
# shaders are built in. The array is the font file byte for byte.

set(GOBLOCKS_TEXT_DIR ${CMAKE_BINARY_DIR}/third_party/text)

# stb_truetype v1.28 and stb_image v2.34, https://github.com/nothings/stb
# (MIT or public domain).
set(GOBLOCKS_STB_COMMIT 6b5799bae8a1fe3792691ef4b72ae26434c3e799)
file(DOWNLOAD https://raw.githubusercontent.com/nothings/stb/${GOBLOCKS_STB_COMMIT}/stb_truetype.h
     ${GOBLOCKS_TEXT_DIR}/stb/stb_truetype.h
     EXPECTED_HASH SHA256=428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f)
file(DOWNLOAD https://raw.githubusercontent.com/nothings/stb/${GOBLOCKS_STB_COMMIT}/stb_image.h
     ${GOBLOCKS_TEXT_DIR}/stb/stb_image.h
     EXPECTED_HASH SHA256=dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020)

# Source Sans 3 release 3.052R, https://github.com/adobe-fonts/source-sans
# (SIL Open Font License 1.1). Used unmodified, so it keeps its name.
set(GOBLOCKS_FONT_TAG 3.052R)
set(GOBLOCKS_FONT_URL https://raw.githubusercontent.com/adobe-fonts/source-sans/${GOBLOCKS_FONT_TAG})
file(DOWNLOAD ${GOBLOCKS_FONT_URL}/TTF/SourceSans3-Regular.ttf ${GOBLOCKS_TEXT_DIR}/SourceSans3-Regular.ttf
     EXPECTED_HASH SHA256=4644c81b86ec9caaa76b634889968ed3c4f4f52f054855933acc7c2b21e53b0f)
file(DOWNLOAD ${GOBLOCKS_FONT_URL}/LICENSE.md ${GOBLOCKS_TEXT_DIR}/SourceSans3.LICENSE.md
     EXPECTED_HASH SHA256=89ad2c4f66dd29127527493e729c31e731f111cf10faf5774c3db9275ed0c22c)

# The font as an array: two hex digits per byte, 0x-prefixed.
set(GOBLOCKS_FONT_CPP ${GOBLOCKS_TEXT_DIR}/gui_font_data.cpp)
if(NOT EXISTS ${GOBLOCKS_FONT_CPP} OR ${GOBLOCKS_TEXT_DIR}/SourceSans3-Regular.ttf IS_NEWER_THAN ${GOBLOCKS_FONT_CPP})
    file(READ ${GOBLOCKS_TEXT_DIR}/SourceSans3-Regular.ttf font_hex HEX)
    string(LENGTH "${font_hex}" font_hex_length)
    math(EXPR font_size "${font_hex_length} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," font_bytes "${font_hex}")
    file(WRITE ${GOBLOCKS_FONT_CPP}
         "// Made by cmake/GuiDependencies.cmake from SourceSans3-Regular.ttf (Source Sans 3 ${GOBLOCKS_FONT_TAG}, OFL 1.1).\n"
         "#include <cstddef>\n"
         "namespace goblocks::gui {\n"
         "extern const unsigned char kFontData[] = {${font_bytes}};\n"
         "extern const size_t kFontSize = ${font_size};\n"
         "}\n")
endif()

install(FILES ${GOBLOCKS_TEXT_DIR}/SourceSans3.LICENSE.md RENAME SourceSans3.LICENSE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${GOBLOCKS_APP_ID}/third-party)
