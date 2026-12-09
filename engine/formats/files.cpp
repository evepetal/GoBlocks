#include "files.hpp"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>

#include "format_error.hpp"
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include "native_xml.hpp"
#include "roblox_xml.hpp"

namespace goblocks::formats {
namespace {

// Writes the bytes and asks the OS to put them on disk before returning,
// so the rename that follows never exposes an empty file after a power cut.
void write_durably(const std::filesystem::path& path, const std::string& text) {
#ifdef _WIN32
    FILE* f = _wfopen(path.c_str(), L"wb");
#else
    FILE* f = std::fopen(path.c_str(), "wb");
#endif
    if (!f) throw FormatError{"Could not write " + path.string() + "."};
    bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size() && std::fflush(f) == 0;
#ifdef _WIN32
    ok = ok && _commit(_fileno(f)) == 0;
#else
    ok = ok && fsync(fileno(f)) == 0;
#endif
    ok = (std::fclose(f) == 0) && ok;
    if (!ok) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        throw FormatError{"Could not finish writing " + path.string() + " (disk full?)."};
    }
}

}  // namespace

std::optional<FileType> file_type(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".gbpx") return FileType{Encoding::NativeXml, FileKind::Place};
    if (ext == ".gbmx") return FileType{Encoding::NativeXml, FileKind::Model};
    if (ext == ".gbp") return FileType{Encoding::NativeBinary, FileKind::Place};
    if (ext == ".gbm") return FileType{Encoding::NativeBinary, FileKind::Model};
    if (ext == ".rbxlx") return FileType{Encoding::RobloxXml, FileKind::Place};
    if (ext == ".rbxmx") return FileType{Encoding::RobloxXml, FileKind::Model};
    if (ext == ".rbxl") return FileType{Encoding::RobloxBinary, FileKind::Place};
    if (ext == ".rbxm") return FileType{Encoding::RobloxBinary, FileKind::Model};
    return std::nullopt;
}

LoadResult open_file(const std::filesystem::path& path) {
    auto type = file_type(path);
    if (!type) throw FormatError{"GoBlocks cannot open " + path.filename().string() + ": unknown file type."};
    if (type->encoding == Encoding::NativeBinary || type->encoding == Encoding::RobloxBinary)
        throw FormatError{"Binary files (" + path.extension().string() +
                          ") are not supported yet. Save the file as XML, or wait for a later GoBlocks."};

    std::ifstream in(path, std::ios::binary);
    if (!in) throw FormatError{"Could not open " + path.string() + "."};
    std::ostringstream buf;
    buf << in.rdbuf();
    std::string text = buf.str();

    if (type->encoding == Encoding::NativeXml) {
        LoadResult r = read_native_xml(text);
        if (r.kind != type->kind)
            r.warnings.push_back("The file is a " + std::string(r.kind == FileKind::Place ? "place" : "model") +
                                 " but its extension says otherwise.");
        return r;
    }
    return import_roblox_xml(text, type->kind);
}

void save_file(const std::filesystem::path& path, std::span<Instance* const> roots, std::vector<std::string>* warnings) {
    auto type = file_type(path);
    if (!type) throw FormatError{"GoBlocks cannot save " + path.filename().string() + ": unknown file type."};
    if (type->encoding == Encoding::RobloxXml || type->encoding == Encoding::RobloxBinary)
        throw FormatError{"GoBlocks does not save Roblox files. Save as .gbpx (place) or .gbmx (model)."};
    if (type->encoding == Encoding::NativeBinary)
        throw FormatError{"Binary saving (" + path.extension().string() + ") is not built yet. Save as " +
                          (type->kind == FileKind::Place ? ".gbpx" : ".gbmx") + " for now."};

    std::string text = write_native_xml(roots, type->kind, warnings);

    std::filesystem::path tmp = path;
    tmp += ".saving";
    write_durably(tmp, text);
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        throw FormatError{"Could not replace " + path.string() + "."};
    }
}

}  // namespace goblocks::formats
