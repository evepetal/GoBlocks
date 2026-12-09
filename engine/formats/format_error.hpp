// The one error type the file formats throw: a message fit to show the user.
// A goblocks::Error, so code that catches std::exception sees it too.
#pragma once

#include "../core/error.hpp"

namespace goblocks::formats {

struct FormatError : goblocks::Error {
    using Error::Error;
};

}  // namespace goblocks::formats
