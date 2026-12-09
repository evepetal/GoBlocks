// The base of every error GoBlocks throws on purpose. Deriving from
// std::runtime_error means code that catches std::exception (a script
// host, a plugin bridge, main) sees engine errors too, instead of letting
// them escape as unknown exceptions.
#pragma once

#include <stdexcept>
#include <string>

namespace goblocks {

struct Error : std::runtime_error {
    explicit Error(std::string text) : std::runtime_error(text), message(std::move(text)) {}
    // Same text as what(). Kept as a plain string because the editor logs
    // and history signals pass it on as one.
    std::string message;
};

}  // namespace goblocks
