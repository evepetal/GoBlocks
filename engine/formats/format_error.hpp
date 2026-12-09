// The one error type the file formats throw: a message fit to show the user.
#pragma once

#include <string>

namespace goblocks::formats {

struct FormatError {
    std::string message;
};

}  // namespace goblocks::formats
