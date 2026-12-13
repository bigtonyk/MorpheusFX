#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace MorphFX {

/// @brief The sources a matrix row can come from, in row order.
///
/// The envelope also has its stepped destination pair, which is its row's automatable cell
/// rather than a second mechanism: both are cells of one row and they add.
enum class MatrixSource : std::uint8_t
{
    Lfo1 = 0,
    Lfo2 = 1,
    Envelope = 2,
    /// A drawn level in [-1, 1] the engine's table supplies, one every 10 ms (8.2): movement a
    /// patch asks for that has no beat, and a value the cell still bounds.
    Random = 3
};

inline constexpr std::uint32_t kMatrixSourceCount = 4;
// The engine indexes its source table by the enum's value; keep the two in step.
static_assert(static_cast<std::uint32_t>(MatrixSource::Random) + 1 == kMatrixSourceCount,
              "the matrix source order is the engine's source table order");

/// Destinations are `EnvelopeDestination`'s real values (1 = `LfoDepth` .. 9 = `Position`),
/// so a cell names a destination the same way the stepped parameter does.
inline constexpr std::uint32_t kMatrixDestinationCount = 9;

inline constexpr std::uint32_t kMatrixCellCount = kMatrixSourceCount * kMatrixDestinationCount;

/// A cell's weight is a percent of its destination's modulation span: -100 .. 100.
inline constexpr int kMatrixWeightMax = 100;

/// @brief One morph end's routing: one signed percent per (source, destination).
///
/// Program data, not parameters - 36 bytes, because a parameter per cell would cost 36 ids and
/// 72 host parameters (Phase-4-S3-Matrix-Representation.md). Zero means the cell is absent,
/// which is why a preset writes only the rest.
struct MatrixGrid
{
    std::array<std::int8_t, kMatrixCellCount> weights{};

    /// @param source MatrixSource value, 0 .. kMatrixSourceCount-1
    /// @param destination EnvelopeDestination value, 1 .. kMatrixDestinationCount
    static constexpr std::size_t index(std::uint32_t source, std::uint32_t destination)
    {
        return static_cast<std::size_t>(source) * kMatrixDestinationCount + destination - 1;
    }

    /// @return the weight in percent; 0 for a cell out of range
    int get(std::uint32_t source, std::uint32_t destination) const;

    /// @brief Set a weight, clamped to -100..100.
    /// @return false for a source or destination out of range (nothing is changed)
    bool set(std::uint32_t source, std::uint32_t destination, int percent);

    /// @return true when no cell is set
    bool empty() const;

    bool operator==(const MatrixGrid& other) const { return weights == other.weights; }
    bool operator!=(const MatrixGrid& other) const { return weights != other.weights; }
};

/// @brief Interpolate two ends' grids: every cell's weight moves linearly, rounded to the
///        stored percent. A cell present at one end only therefore fades in rather than
///        switching on at the midpoint, and the endpoints are exact.
MatrixGrid interpolateMatrices(const MatrixGrid& a, const MatrixGrid& b, float position);

} // namespace MorphFX
