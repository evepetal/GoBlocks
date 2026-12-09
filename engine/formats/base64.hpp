// Base64 (RFC 4648, standard alphabet, padded): how XML files carry bytes.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace goblocks::formats {

std::string base64_encode(std::string_view bytes);
// Ignores whitespace (Roblox files wrap long values). Returns nothing on
// any other character outside the alphabet.
std::optional<std::string> base64_decode(std::string_view text);

}  // namespace goblocks::formats
