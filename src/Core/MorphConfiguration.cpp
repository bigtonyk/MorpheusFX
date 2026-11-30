#include "MorphConfiguration.h"

#include "CoreEngine.h"

#include <cstddef>
#include <cstdint>

namespace MorphFX {

namespace {

std::size_t slot(ParameterId id) {
    return static_cast<std::size_t>(id);
}

} // namespace

MorphConfiguration::MorphConfiguration() {
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        const ParameterInfo* info = getParameterInfo(static_cast<ParameterId>(i));
        values[i] = (info != nullptr) ? info->defaultValue : 0.0f;
    }
}

bool MorphConfiguration::set(ParameterId id, float value) {
    if (!isValidParameterId(id)) {
        return false;
    }
    values[slot(id)] = clampParameterValue(id, value);
    return true;
}

float MorphConfiguration::get(ParameterId id) const {
    if (!isValidParameterId(id)) {
        return 0.0f;
    }
    return values[slot(id)];
}

void MorphConfiguration::captureFrom(const CoreEngine& engine) {
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        const ParameterId id = static_cast<ParameterId>(i);
        values[i] = engine.getParameter(id);
    }
    for (std::uint32_t source = 0; source < kMatrixSourceCount; ++source) {
        for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount;
             ++destination) {
            matrix.set(source, destination, engine.getMatrixCell(source, destination));
        }
    }
}

void MorphConfiguration::applyTo(CoreEngine& engine) const {
    for (std::uint32_t i = 0; i < kParameterCount; ++i) {
        engine.setParameter(static_cast<ParameterId>(i), values[i]);
    }
    for (std::uint32_t source = 0; source < kMatrixSourceCount; ++source) {
        for (std::uint32_t destination = 1; destination <= kMatrixDestinationCount;
             ++destination) {
            engine.setMatrixCell(source, destination,
                                 matrix.get(source, destination));
        }
    }
}

} // namespace MorphFX
