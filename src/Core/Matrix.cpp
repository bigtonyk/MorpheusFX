#include "Matrix.h"

#include <algorithm>
#include <cmath>

namespace MorphFX {

namespace {

bool validSource(std::uint32_t source) {
    return source < kMatrixSourceCount;
}

bool validDestination(std::uint32_t destination) {
    return destination >= 1 && destination <= kMatrixDestinationCount;
}

} // namespace

int MatrixGrid::get(std::uint32_t source, std::uint32_t destination) const {
    if (!validSource(source) || !validDestination(destination)) {
        return 0;
    }
    return weights[index(source, destination)];
}

bool MatrixGrid::set(std::uint32_t source, std::uint32_t destination, int percent) {
    if (!validSource(source) || !validDestination(destination)) {
        return false;
    }
    weights[index(source, destination)] =
        static_cast<std::int8_t>(std::clamp(percent, -kMatrixWeightMax, kMatrixWeightMax));
    return true;
}

bool MatrixGrid::empty() const {
    for (const std::int8_t weight : weights) {
        if (weight != 0) {
            return false;
        }
    }
    return true;
}

MatrixGrid interpolateMatrices(const MatrixGrid& a, const MatrixGrid& b, float position) {
    const float t = std::clamp(position, 0.0f, 1.0f);
    MatrixGrid out;
    for (std::size_t i = 0; i < kMatrixCellCount; ++i) {
        const float from = static_cast<float>(a.weights[i]);
        const float to = static_cast<float>(b.weights[i]);
        out.weights[i] = static_cast<std::int8_t>(std::lround(from + (to - from) * t));
    }
    return out;
}

} // namespace MorphFX
