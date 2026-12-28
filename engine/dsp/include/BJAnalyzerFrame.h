#pragma once
#include <array>

struct BJAnalyzerFrame {
    static constexpr int pointCount = 128;
    std::array<std::array<float, 2>, pointCount> points{};
    std::array<float, 2> peak{};
};
