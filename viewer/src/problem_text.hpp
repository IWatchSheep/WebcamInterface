#pragma once

#include "capture_session.hpp"

namespace viewer {

struct ProblemText {
    std::string what;
    std::string advice; // May be empty
};

// Explains a problem to someone who does not program. The library's own text belongs in a tooltip.
[[nodiscard]] ProblemText explain(const Problem& problem);

} // namespace viewer
