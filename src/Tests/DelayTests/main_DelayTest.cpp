#include "CoreEngine.h"
#include "AllocationProbe.h"
#include "TestSupport.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

// Defined in DelayLineTest.cpp.
void test_delay_line_silence();
void test_delay_line_impulse_timing();
void test_delay_line_set_delay();
void test_delay_line_reconfigure();
void test_filter_channel_handling();
void test_lfo_rate_and_phase();
void test_no_nan_output();

// Defined in MorphTest.cpp.
void test_morph_configuration();
void test_parameter_interpolation_policies();
void test_morph_curve_shaping();
void test_morph_curve_families();
void test_morph_family_comes_from_the_parameter();
void test_manual_morph();
void test_timed_morph_a_to_b_and_back();
void test_morph_reversal_and_retrigger();
void test_morph_adopts_external_position_writes();
void test_morph_curve_comes_from_the_parameter();
void test_morph_advance_makes_no_allocations();
void test_morph_endpoints_reach_the_audio_path();

// Defined in TopologyTest.cpp.
void test_graph_topology_validation();
void test_graph_repair_finds_a_valid_set();
void test_engine_builds_the_set();
void test_engine_set_is_heard();
void test_engine_set_latency();
void test_engine_set_budget();

// Defined in CrossfadeTest.cpp.
void test_graph_compatibility_decision();
void test_equal_power_crossfade_gains();
void test_crossfade_selects_graph_by_mix();
void test_crossfade_is_equal_power_not_equal_gain();
void test_crossfade_advances_within_a_block();
void test_crossfade_timed_transition();
void test_crossfade_retrigger_is_continuous();
void test_crossfade_rejects_unprepared_use();
void test_transition_budget_chooses_mode();
void test_swap_mode_runs_one_graph_at_a_time();
void test_swap_mode_is_click_free();
void test_crossfade_process_makes_no_allocations();
void test_crossfade_retarget_is_never_torn();
void test_crossfade_reclaim_defers_while_a_block_is_in_flight();
void test_crossfade_reports_a_stalled_retirement();
void test_crossfade_topology_change_uses_the_pool();
void test_crossfade_aligns_a_latency_difference();
void test_crossfade_double_change_inside_an_alignment_length_is_unaligned();
void test_crossfade_aligned_change_makes_no_allocations();
void test_crossfade_sum_holds_power_through_the_fade();
void test_crossfade_request_to_the_current_mix_jumps();
void test_crossfade_serviced_retirement();

// Defined in GraphStateTest.cpp.
void test_graph_state_publishes_at_a_block_boundary();
void test_graph_state_rejects_invalid_publishes();
void test_graph_state_retires_the_replaced_graph();
void test_graph_state_initialisation_is_deterministic();
void test_graph_state_retired_graph_is_inert();
void test_graph_state_audio_path_makes_no_allocations();
void test_graph_state_survives_concurrent_publishing();

// Defined in ResourceTest.cpp.
void test_resource_bytes_match_the_recorded_figures();
void test_resource_budget_holds_the_recorded_formats();
void test_prepare_refusal_keeps_a_running_engine();
void test_fresh_engine_stays_unprepared_after_a_refusal();
void test_graph_pool_builds_the_graphs_own_set();

// Defined in RandomTest.cpp.
void test_randomizer_is_deterministic_from_its_seed();
void test_randomizer_draws_inside_the_parameter_table();
void test_randomizer_skips_the_controller_ids_by_policy();
void test_randomizer_topologies_are_valid();
void test_scramble_pair_morphs_through_valid_values();
void test_routing_mode_morphs_whole();
void test_random_patches_stay_bounded_on_the_engine();
void test_randomizer_makes_no_allocations();

// Defined in ReverseTest.cpp.
void test_reverse_reader_reverses_the_repeat_and_blends();
void test_reverse_paths_read_forward_and_backward_peaks();
void test_reverse_above_1000_ms_stays_forward();
void test_reverse_limit_fades_over_20_ms();
void test_reverse_stress_stays_finite();

// Defined in StressTest.cpp.
void test_stress_patch_is_the_ceiling();
void test_stress_ceiling_fits_both_budgets();
void test_stress_ceiling_does_not_grow();
void test_stress_drawn_patches_stay_finite_and_allocation_free();
void test_stress_ceiling_transition_makes_no_allocations();

// Defined in ParameterTest.cpp.
void test_parameter_metadata();
void test_parameter_normalisation();
void test_parameter_curves();
void test_parameter_clamping_and_unknown_ids();
void test_smoothed_value_ramp();
void test_parameter_smoothing_in_engine();
void test_feedback_limit_holds_during_a_ramp();
void test_parameters_survive_prepare_and_reset();
void test_reset_clears_the_delay_tail();
void test_parameter_updates_make_no_allocations();
void test_parameter_handoff_with_concurrent_writer();
void test_envelope_destination_plumbing();

// Defined in FeedbackToneTest.cpp.
void test_feedback_tone_default_is_the_old_render();
void test_feedback_tone_damps_a_repeat();
void test_feedback_tone_paths_are_independent();
void test_feedback_tone_reaches_the_cross_path();
void test_feedback_tone_state_is_per_channel();

// Defined in TapDelayTest.cpp.
void test_tap_is_silent_until_its_level();
void test_tap_places_two_heads();
void test_tap_feedback_repeats_the_main_head();
void test_tap_head_clamps_to_the_main_head();
void test_tap_level_scales_both_heads();
void test_tap_passes_through_the_shared_filter();
void test_tap_follows_the_morph_crossfade();
void test_tap_is_part_of_the_wet_signal();

// Defined in DiffusionTest.cpp.
void test_diffusion_default_is_the_old_render();
void test_diffusion_separates_the_channels();
void test_diffusion_keeps_the_echo_at_its_time();
void test_diffusion_stays_bounded();
void test_diffusion_process_makes_no_allocations();
void test_diffusion_tables_differ_per_end();
void test_diffusion_memory_is_measured();
void test_diffusion_graph_takes_its_end();

// Defined in LoopColourTest.cpp.
void test_loop_colour_default_is_the_old_render();
void test_loop_colour_drive_adds_harmonics_and_keeps_gain();
void test_loop_colour_wobble_moves_the_repeat();
void test_loop_colour_full_stage_stays_bounded();

// Defined in LoopPitchTest.cpp.
void test_loop_pitch_default_is_the_old_render();
void test_loop_pitch_shifts_each_repeat();
void test_loop_pitch_adds_the_shifter_latency();
void test_loop_pitch_gain_stays_inside_unity();
void test_loop_pitch_memory_is_measured();
void test_loop_pitch_stays_bounded();
void test_loop_pitch_turn_keeps_the_wet();

// Defined in MatrixTest.cpp.
void test_matrix_default_routes_nothing();
void test_matrix_pair_and_cell_are_one_row();
void test_matrix_cell_is_deterministic();
void test_matrix_cells_sum_and_clamp();
void test_matrix_lfo_row_moves_its_destination();
void test_matrix_cell_fades_in_across_a_morph();
void test_filter_type_default_is_low_pass();
void test_filter_type_high_pass_rejects_low_tones();
void test_filter_type_band_pass_rejects_both_sides();
void test_filter_response_matches_type_and_cutoff();
void test_tilt_response_matches_the_wet_tilt();
void test_filter_type_change_clears_the_state();
void test_matrix_configuration_carries_cells();
void test_matrix_random_source_stays_inside_its_span();
void test_matrix_random_source_steps_at_a_fixed_rate();
void test_matrix_random_source_does_not_repeat();
void test_matrix_rejects_cells_out_of_range();

// Defined in ReverbTest.cpp.
void test_reverb_is_silent_until_its_level();
void test_reverb_tail_outlives_the_input();
void test_reverb_level_scales_the_tail();
void test_reverb_decay_changes_the_tail();
void test_reverb_damping_darkens_the_tail();
void test_reverb_width_spreads_the_channels();
void test_reverb_follows_the_filter();
void test_reverb_reset_clears_the_tail();
void test_reverb_process_makes_no_allocations();
void test_reverb_memory_matches_the_measurement();
void test_reverb_may_stand_alone();
void test_reverb_stays_bounded();

// Defined in PitchShiftTest.cpp.
void test_pitch_reports_the_engaged_latency();
void test_pitch_shift_ratio_is_measured();
void test_pitch_unity_is_the_reported_delay();
void test_pitch_peak_of_the_window_is_the_reported_delay();
void test_pitch_stereo_is_coherent();
void test_pitch_impulse_stays_inside_the_span();
void test_pitch_level_blends_and_bypasses();
void test_pitch_process_makes_no_allocations();
void test_pitch_memory_matches_the_measurement();
void test_pitch_stays_bounded();
void test_pitch_engine_untouched_patch_is_the_old_render();
void test_pitch_engine_delays_the_dry_by_the_reported_latency();
void test_pitch_engine_feeds_the_shifter_to_the_delay_paths();
void test_pitch_engine_blends_the_dry_into_the_wet_input();
void test_pitch_engine_process_makes_no_allocations_with_pitch();
void test_pitch_engine_pitch_survives_prepare_and_reset();

int g_testFailures = 0;

namespace {

constexpr int kSampleRate = 44100;
constexpr int kBlockSize = 256;

/// Render interleaved audio through an engine, in host-sized blocks.
std::vector<float> render(MorphFX::CoreEngine& engine,
                          const std::vector<float>& input,
                          int frames,
                          int channels) {
    std::vector<float> output(static_cast<std::size_t>(frames) * channels, 0.0f);

    int offset = 0;
    while (offset < frames) {
        const int chunk = std::min(kBlockSize, frames - offset);
        const std::size_t sampleOffset = static_cast<std::size_t>(offset) * channels;
        engine.process(input.data() + sampleOffset,
                       output.data() + sampleOffset,
                       chunk);
        offset += chunk;
    }
    return output;
}

int findPeakIndex(const std::vector<float>& buffer, float& peakMagnitude) {
    int peakIndex = 0;
    float peak = 0.0f;
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        const float magnitude = std::fabs(buffer[i]);
        if (magnitude > peak) {
            peak = magnitude;
            peakIndex = static_cast<int>(i);
        }
    }
    peakMagnitude = peak;
    return peakIndex;
}

/// First sample that is not silence. With no feedback and morph at 0 the output
/// is exactly zero until the echo arrives, so this is the delay onset to the
/// sample, independent of any filter smear.
int firstNonZeroIndex(const std::vector<float>& buffer) {
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        if (std::fabs(buffer[i]) > 1e-6f) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

double tailEnergy(const std::vector<float>& buffer, int fromFrame) {
    double energy = 0.0;
    for (std::size_t i = static_cast<std::size_t>(fromFrame); i < buffer.size(); ++i) {
        energy += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
    return energy;
}

void test_engine_lfo_does_not_overwrite_audio() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(100.0f);
    engine.setDelayTimeB(250.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setLFOFrequency(5.0f);
    engine.setModulationDepth(0.0f);

    const int frames = kBlockSize * 8;
    std::vector<float> silence(frames, 0.0f);
    const std::vector<float> output = render(engine, silence, frames, 1);

    float maxAbs = 0.0f;
    for (float value : output) {
        maxAbs = std::max(maxAbs, std::fabs(value));
    }

    // The old engine wrote the LFO waveform into the audio buffer, so silence
    // came out as a 5 Hz sine.
    CHECK(maxAbs == 0.0f);
    std::cout << "[PASS] engine: LFO leaves the audio buffer alone\n";
}

void test_engine_delay_timing() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(100.0f);
    engine.setDelayTimeB(250.0f);
    engine.setFilterCutoff(20000.0f);

    const int frames = 8192;
    std::vector<float> input(frames, 0.0f);
    input[0] = 1.0f;
    const std::vector<float> output = render(engine, input, frames, 1);

    float peak = 0.0f;
    const int peakIndex = findPeakIndex(output, peak);

    CHECK(std::abs(peakIndex - 4410) <= 1); // 100 ms at 44.1 kHz
    CHECK(peak > 0.5f);
    std::cout << "[PASS] engine: delayed impulse at " << peakIndex
              << " (expected ~4410)\n";
}

void test_engine_echo_swing_timing_and_bounds() {
    // 13.1: a 250 ms delay with 0.4 self feedback, an impulse after a 100 ms settle so the
    // swing smoother is at its target. Straight repeats land every 250 ms; swing moves only
    // the odd repeats later by s * D / 2 (capped at 125 ms).
    constexpr int kLeadIn = 4410;  // 100 ms
    const auto renderSwing = [](float amount, float delayMs, std::vector<float>& output) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kSampleRate, kBlockSize, 1));
        engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, delayMs);
        engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, delayMs);
        engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.4f);
        engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.0f);
        engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.0f);
        engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
        engine.setParameter(MorphFX::ParameterId::EchoSwing, amount);
        const int frames = kLeadIn + kSampleRate * 5 / 2;
        std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
        input[static_cast<std::size_t>(kLeadIn)] = 1.0f;
        output = render(engine, input, frames, 1);
        return frames;
    };
    const auto reading = [&](const std::vector<float>& output, double targetMs) {
        const int centre = kLeadIn + static_cast<int>(std::lround(targetMs * 44.1));
        const int halfWindow = 353;  // 8 ms
        const int first = std::max(0, centre - halfWindow);
        const int last = std::min(static_cast<int>(output.size()) - 1, centre + halfWindow);
        int best = first;
        float peak = 0.0f;
        for (int i = first; i <= last; ++i) {
            const float magnitude = std::fabs(output[static_cast<std::size_t>(i)]);
            if (magnitude > peak) {
                peak = magnitude;
                best = i;
            }
        }
        return std::make_pair(1000.0 * static_cast<double>(best - kLeadIn) / kSampleRate, peak);
    };
    const auto checkArrivals = [&](const std::vector<float>& output,
                                   const double* wanted) {
        bool right = true;
        for (int i = 0; i < 4; ++i) {
            const auto [timeMs, peak] = reading(output, wanted[i]);
            right = right && std::fabs(timeMs - wanted[i]) <= 2.0 && peak > 0.01f;
        }
        return right;
    };

    std::vector<float> straight;
    renderSwing(0.0f, 250.0f, straight);
    const double straightWanted[] = {250.0, 500.0, 750.0, 1000.0};
    const bool straightRight = checkArrivals(straight, straightWanted);

    std::vector<float> swung;
    renderSwing(1.0f, 250.0f, swung);
    const double swungWanted[] = {375.0, 500.0, 875.0, 1000.0};
    const bool swungRight = checkArrivals(swung, swungWanted);

    std::vector<float> half;
    renderSwing(0.5f, 250.0f, half);
    const double halfWanted[] = {312.5, 500.0, 812.5, 1000.0};
    const bool halfRight = checkArrivals(half, halfWanted);

    // At 500 ms swing 1 would move an odd repeat by 250 ms, but the 125 ms cap holds it to
    // 625 ms and leaves the even repeats on their 1000 ms grid.
    std::vector<float> capped;
    renderSwing(1.0f, 500.0f, capped);
    const double cappedWanted[] = {625.0, 1000.0, 1625.0, 2000.0};
    const bool cappedRight = checkArrivals(capped, cappedWanted);
    CHECK(straightRight);
    CHECK(swungRight);
    CHECK(halfRight);
    CHECK(cappedRight);

    // Full swing at the maximum delay and feedback stays finite and inside the output ceiling.
    MorphFX::CoreEngine ceiling;
    CHECK(ceiling.create(kSampleRate, kBlockSize, 1));
    ceiling.setParameter(MorphFX::ParameterId::DelayTimeAMs, 2000.0f);
    ceiling.setParameter(MorphFX::ParameterId::DelayTimeBMs, 2000.0f);
    ceiling.setParameter(MorphFX::ParameterId::FeedbackA, 0.9f);
    ceiling.setParameter(MorphFX::ParameterId::FeedbackB, 0.9f);
    ceiling.setParameter(MorphFX::ParameterId::CrossFeedback, 0.9f);
    ceiling.setParameter(MorphFX::ParameterId::EchoSwing, 1.0f);
    const int boundFrames = kSampleRate * 3;
    std::vector<float> noise(static_cast<std::size_t>(boundFrames), 0.0f);
    for (int i = 0; i < boundFrames; ++i) {
        noise[static_cast<std::size_t>(i)] =
            (i % 2 == 0 ? 0.5f : -0.5f) + 0.1f * std::sin(0.01f * static_cast<float>(i));
    }
    const std::vector<float> bounded = render(ceiling, noise, boundFrames, 1);
    bool finite = true;
    for (const float value : bounded) {
        finite = finite && std::isfinite(value) && std::fabs(value) <= 4.0001f;
    }
    CHECK(finite);
    std::cout << "[PASS] swing: straight at 250/500/750/1000 ms, swing 1 at 375/500/875/1000 "
                 "ms, swing 0.5 at 312.5/500/812.5/1000 ms, swing 1 at 500 ms capped to "
                 "625/1000/1625/2000 ms, full swing at max delay finite="
              << (finite ? "yes" : "no") << "\n";
}

void test_engine_tape_stop_gesture() {
    // 14.1: a steady 440 Hz tone through a fully wet 80 ms echo. Pressing TapeStop ramps the
    // wet to a stop over 120 ms, lowering both its pitch and its level; the held wet is
    // silent, and releasing it spins the wet back up to the reference frequency and level.
    constexpr int kRate = 44100;
    constexpr int kBlock = 441;  // 10 ms, so press and release land on block boundaries
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kToneHz = 440.0;
    constexpr float kAmplitude = 0.3f;
    const int totalFrames = kRate * 2;
    const int pressFrame = kRate / 2;
    const int releaseFrame = kRate * 4 / 5;

    MorphFX::CoreEngine engine;
    CHECK(engine.create(kRate, kBlock, 1));
    engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 80.0f);
    engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, 80.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.0f);
    engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.0f);
    engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
    engine.setParameter(MorphFX::ParameterId::Mix, 1.0f);
    engine.setParameter(MorphFX::ParameterId::ModFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 1.0f);
    engine.setParameter(MorphFX::ParameterId::MorphPosition, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Envelope, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
    engine.setParameter(MorphFX::ParameterId::Diffusion, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);
    engine.setParameter(MorphFX::ParameterId::LoopColour, 0.0f);
    engine.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::ReverbLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::PitchLevel, 0.0f);
    engine.setParameter(MorphFX::ParameterId::EndTrim, 0.0f);

    std::vector<float> input(static_cast<std::size_t>(totalFrames), 0.0f);
    std::vector<float> output(static_cast<std::size_t>(totalFrames), 0.0f);
    for (int i = 0; i < totalFrames; ++i) {
        input[static_cast<std::size_t>(i)] =
            kAmplitude * static_cast<float>(std::sin(2.0 * kPi * kToneHz *
                                                     static_cast<double>(i) / kRate));
    }
    for (int offset = 0; offset < totalFrames; offset += kBlock) {
        if (offset == pressFrame) {
            engine.setParameter(MorphFX::ParameterId::TapeStop, 1.0f);
        }
        if (offset == releaseFrame) {
            engine.setParameter(MorphFX::ParameterId::TapeStop, 0.0f);
        }
        engine.process(input.data() + offset, output.data() + offset, kBlock);
    }

    const auto windowRms = [&output, kRate](double fromSeconds, double toSeconds) {
        const int first = static_cast<int>(fromSeconds * kRate);
        const int last = static_cast<int>(toSeconds * kRate);
        double energy = 0.0;
        for (int i = first; i < last; ++i) {
            const double value = output[static_cast<std::size_t>(i)];
            energy += value * value;
        }
        return std::sqrt(energy / static_cast<double>(last - first));
    };
    const auto windowFrequency = [&output, kRate](double fromSeconds, double toSeconds) {
        const int first = static_cast<int>(fromSeconds * kRate);
        const int last = static_cast<int>(toSeconds * kRate);
        double firstCrossing = 0.0;
        double lastCrossing = 0.0;
        int crossings = 0;
        for (int i = first + 1; i < last; ++i) {
            const double previous = output[static_cast<std::size_t>(i - 1)];
            const double current = output[static_cast<std::size_t>(i)];
            if (previous <= 0.0 && current > 0.0) {
                const double fraction = -previous / (current - previous);
                const double at = static_cast<double>(i - 1) + fraction;
                if (crossings == 0) {
                    firstCrossing = at;
                }
                lastCrossing = at;
                ++crossings;
            }
        }
        return crossings >= 2 ? static_cast<double>(kRate) * static_cast<double>(crossings - 1) /
                                   (lastCrossing - firstCrossing)
                             : 0.0;
    };

    const double baseHz = windowFrequency(0.25, 0.45);
    const double baseLevel = windowRms(0.25, 0.45);
    const double lowHz = windowFrequency(0.54, 0.59);
    const double lowLevel = windowRms(0.54, 0.59);
    const double stoppedLevel = windowRms(0.68, 0.78);
    const double restoredHz = windowFrequency(1.05, 1.25);
    const double restoredLevel = windowRms(1.05, 1.25);
    const bool pressedRight = baseHz > 420.0 && baseHz < 460.0 && lowHz > 0.0 &&
                              lowHz < baseHz * 0.75 && lowLevel < baseLevel * 0.75;
    const bool stoppedRight = stoppedLevel < baseLevel * 0.01;
    const bool restoredRight = std::abs(restoredHz - baseHz) < baseHz * 0.05 &&
                               std::abs(restoredLevel - baseLevel) < baseLevel * 0.05;
    CHECK(pressedRight);
    CHECK(stoppedRight);
    CHECK(restoredRight);
    std::cout << "[PASS] tape stop: 440 Hz base " << baseHz << " Hz level " << baseLevel
              << ", press " << lowHz << " Hz level " << lowLevel << ", stopped level "
              << stoppedLevel << ", release " << restoredHz << " Hz level " << restoredLevel
              << "\n";
}

void test_engine_echo_gate_pattern() {
    // 16.1: a steady 440 Hz tone through a fully wet 80 ms echo, gated by eight on/off steps
    // of half a beat at 120 bpm (250 ms, 11025 frames). The pattern opens Steps 1, 3, 6 and 8
    // and closes 2, 4, 5 and 7: the windows inside the open steps carry the wet and the
    // windows inside the closed steps are exactly silent. The dry path is untouched, an
    // all-open pattern matches the gate off, and a host transport position picks the step.
    constexpr int kRate = 44100;
    constexpr int kBlock = 441;
    constexpr float kAmp = 0.3f;
    constexpr double kToneHz = 440.0;
    constexpr double kPi = 3.14159265358979323846;
    const int totalFrames = kRate * 2;
    const bool gateOpen[8] = {true, false, true, false, false, true, false, true};
    const bool gateAllOpen[8] = {true, true, true, true, true, true, true, true};

    const auto renderGate = [&](float mix, float gateOn, bool transport, double ppq,
                                const bool (&pattern)[8], std::vector<float>& output) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(kRate, kBlock, 1));
        engine.setParameter(MorphFX::ParameterId::DelayTimeAMs, 80.0f);
        engine.setParameter(MorphFX::ParameterId::DelayTimeBMs, 80.0f);
        engine.setParameter(MorphFX::ParameterId::FeedbackA, 0.7f);
        engine.setParameter(MorphFX::ParameterId::FeedbackB, 0.0f);
        engine.setParameter(MorphFX::ParameterId::CrossFeedback, 0.0f);
        engine.setParameter(MorphFX::ParameterId::FilterCutoffHz, 20000.0f);
        engine.setParameter(MorphFX::ParameterId::Mix, mix);
        engine.setParameter(MorphFX::ParameterId::ModFxLevel, 1.0f);
        engine.setParameter(MorphFX::ParameterId::EchoFxLevel, 1.0f);
        engine.setParameter(MorphFX::ParameterId::MorphPosition, 0.0f);
        engine.setParameter(MorphFX::ParameterId::Envelope, 0.0f);
        engine.setParameter(MorphFX::ParameterId::LfoDepthMs, 0.0f);
        engine.setParameter(MorphFX::ParameterId::Lfo2DepthMs, 0.0f);
        engine.setParameter(MorphFX::ParameterId::Diffusion, 0.0f);
        engine.setParameter(MorphFX::ParameterId::LoopPitch, 0.0f);
        engine.setParameter(MorphFX::ParameterId::LoopColour, 0.0f);
        engine.setParameter(MorphFX::ParameterId::TapLevel, 0.0f);
        engine.setParameter(MorphFX::ParameterId::ReverbLevel, 0.0f);
        engine.setParameter(MorphFX::ParameterId::PitchLevel, 0.0f);
        engine.setParameter(MorphFX::ParameterId::EndTrim, 0.0f);
        engine.setParameter(MorphFX::ParameterId::TapTempoBpm, 120.0f);
        engine.setParameter(MorphFX::ParameterId::EchoGateOn, gateOn);
        engine.setParameter(MorphFX::ParameterId::EchoGateLengthBeats, 0.5f);
        for (std::uint32_t i = 0; i < MorphFX::kEchoGateStepCount; ++i) {
            const auto id = static_cast<MorphFX::ParameterId>(
                static_cast<std::uint32_t>(MorphFX::ParameterId::EchoGateStep1) + i);
            engine.setParameter(id, pattern[i] ? 1.0f : 0.0f);
        }
        if (transport) {
            engine.setTransport(ppq, true);
        }
        std::vector<float> input(static_cast<std::size_t>(totalFrames), 0.0f);
        for (int i = 0; i < totalFrames; ++i) {
            input[static_cast<std::size_t>(i)] =
                kAmp * static_cast<float>(std::sin(2.0 * kPi * kToneHz *
                                                 static_cast<double>(i) / kRate));
        }
        output.assign(static_cast<std::size_t>(totalFrames), 0.0f);
        for (int offset = 0; offset < totalFrames; offset += kBlock) {
            engine.process(input.data() + offset, output.data() + offset, kBlock);
        }
    };
    const auto windowRms = [](const std::vector<float>& data, double fromSeconds,
                              double toSeconds) {
        const int first = static_cast<int>(fromSeconds * kRate);
        const int last = static_cast<int>(toSeconds * kRate);
        double energy = 0.0;
        for (int i = first; i < last; ++i) {
            const double value = static_cast<double>(data[static_cast<std::size_t>(i)]);
            energy += value * value;
        }
        return std::sqrt(energy / static_cast<double>(last - first));
    };
    const auto maxDifference = [](const std::vector<float>& a,
                                  const std::vector<float>& b) {
        float difference = 0.0f;
        for (std::size_t i = 0; i < a.size(); ++i) {
            difference = std::max(difference, std::fabs(a[i] - b[i]));
        }
        return difference;
    };

    std::vector<float> gated;
    renderGate(1.0f, 1.0f, false, 0.0, gateOpen, gated);
    bool stepsRight = true;
    double lowestOpen = 1.0;
    double highestClosed = 0.0;
    for (int step = 0; step < 8; ++step) {
        const double from = step * 0.25 + 0.06;
        const double to = step * 0.25 + 0.20;
        const double rms = windowRms(gated, from, to);
        if (gateOpen[step]) {
            lowestOpen = std::min(lowestOpen, rms);
            stepsRight = stepsRight && rms > 0.02;
        } else {
            highestClosed = std::max(highestClosed, rms);
            stepsRight = stepsRight && rms < 1.0e-6;
        }
    }
    CHECK(stepsRight);

    // The dry path is untouched: Mix 0 returns the input alone, so gating the wet cannot move
    // it by a single sample.
    std::vector<float> dryOff;
    std::vector<float> dryOn;
    renderGate(0.0f, 0.0f, false, 0.0, gateOpen, dryOff);
    renderGate(0.0f, 1.0f, false, 0.0, gateOpen, dryOn);
    const float dryDifference = maxDifference(dryOff, dryOn);
    CHECK(dryDifference == 0.0f);

    // An all-open pattern leaves the gain at unity and skips the branch, so it matches the
    // gate off bit for bit.
    std::vector<float> openGate;
    std::vector<float> noGate;
    renderGate(1.0f, 1.0f, false, 0.0, gateAllOpen, openGate);
    renderGate(1.0f, 0.0f, false, 0.0, gateAllOpen, noGate);
    const float openDifference = maxDifference(openGate, noGate);
    CHECK(openDifference == 0.0f);

    // With a host transport, the timeline picks the step: ppq 0.5 is Step 2 (closed) and
    // ppq 1.0 is Step 3 (open).
    std::vector<float> transportClosed;
    std::vector<float> transportOpen;
    renderGate(1.0f, 1.0f, true, 0.5, gateOpen, transportClosed);
    renderGate(1.0f, 1.0f, true, 1.0, gateOpen, transportOpen);
    const double transportClosedRms = windowRms(transportClosed, 0.06, 0.20);
    const double transportOpenRms = windowRms(transportOpen, 0.06, 0.20);
    CHECK(transportClosedRms < 1.0e-6 && transportOpenRms > 0.02);

    std::cout << "[PASS] gate: open steps at least " << lowestOpen << " rms, closed steps at most "
              << highestClosed << " rms, dry difference " << dryDifference
              << ", all-open difference " << openDifference << ", transport closed "
              << transportClosedRms << " / open " << transportOpenRms << "\n";
}

void test_engine_morph_selects_path() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(100.0f);
    engine.setDelayTimeB(50.0f);
    engine.setFilterCutoff(20000.0f);
    engine.setMorphPosition(1.0f); // path B only

    const int frames = 4096;
    std::vector<float> input(frames, 0.0f);
    input[0] = 1.0f;
    const std::vector<float> output = render(engine, input, frames, 1);

    float peak = 0.0f;
    const int peakIndex = findPeakIndex(output, peak);

    CHECK(std::abs(peakIndex - 2205) <= 1); // 50 ms at 44.1 kHz
    CHECK(peak > 0.5f);
    std::cout << "[PASS] engine: morph position 1.0 selects path B at "
              << peakIndex << "\n";
}

void test_engine_stereo_isolation() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));
    engine.setDelayTimeA(50.0f);
    engine.setFilterCutoff(20000.0f);

    const int frames = 4096;
    std::vector<float> input(static_cast<std::size_t>(frames) * 2, 0.0f);
    input[1] = 1.0f; // impulse on the right channel only
    const std::vector<float> output = render(engine, input, frames, 2);

    float leftMax = 0.0f;
    float rightPeak = 0.0f;
    int rightPeakIndex = 0;
    for (int i = 0; i < frames; ++i) {
        leftMax = std::max(leftMax, std::fabs(output[i * 2 + 0]));
        const float magnitude = std::fabs(output[i * 2 + 1]);
        if (magnitude > rightPeak) {
            rightPeak = magnitude;
            rightPeakIndex = i;
        }
    }

    CHECK(leftMax == 0.0f);
    CHECK(std::abs(rightPeakIndex - 2205) <= 1);
    CHECK(rightPeak > 0.5f);
    std::cout << "[PASS] engine: stereo channels stay independent\n";
}

void test_engine_feedback_is_bounded() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 1));
    engine.setDelayTimeA(20.0f);
    engine.setDelayTimeB(30.0f);
    engine.setFilterCutoff(20000.0f);

    // Absurd requests must be clamped, not honoured.
    engine.setFeedbackA(5.0f);
    engine.setFeedbackB(5.0f);
    engine.setCrossFeedback(5.0f);

    CHECK(engine.getFeedbackA() <= 0.9f + 1e-6f);
    CHECK(engine.getFeedbackB() <= 0.9f + 1e-6f);
    CHECK(engine.getCrossFeedback() <= 0.95f + 1e-6f);

    const int frames = 200000;
    std::vector<float> input(frames, 0.0f);
    input[0] = 1.0f;
    const std::vector<float> output = render(engine, input, frames, 1);

    float maxAbs = 0.0f;
    bool allFinite = true;
    for (float value : output) {
        allFinite = allFinite && std::isfinite(value);
        maxAbs = std::max(maxAbs, std::fabs(value));
    }

    CHECK(allFinite);
    CHECK(maxAbs <= 4.0f + 1e-4f);
    std::cout << "[PASS] engine: maximum feedback stays bounded (max |out| = "
              << maxAbs << ")\n";
}

void test_engine_feedback_tails() {
    const auto renderTailEnergy = [](bool selfFeedback, bool crossFeedback) {
        MorphFX::CoreEngine engine;
        engine.create(kSampleRate, kBlockSize, 1);
        engine.setDelayTimeA(20.0f);
        engine.setDelayTimeB(30.0f);
        engine.setFilterCutoff(20000.0f);
        if (selfFeedback) {
            engine.setFeedbackA(0.8f);
        }
        if (crossFeedback) {
            engine.setCrossFeedback(0.8f);
        }

        const int frames = kSampleRate; // one second
        std::vector<float> input(frames, 0.0f);
        input[0] = 1.0f;
        const std::vector<float> output = render(engine, input, frames, 1);
        return tailEnergy(output, 10000);
    };

    // No feedback: the single echo has died out before frame 10 000.
    CHECK(renderTailEnergy(false, false) < 1e-6);
    // Self-feedback recirculates the impulse inside path A.
    CHECK(renderTailEnergy(true, false) > 1e-6);
    // Cross-feedback recirculates between the two paths.
    CHECK(renderTailEnergy(false, true) > 1e-6);

    std::cout << "[PASS] engine: self and cross feedback produce decaying tails\n";
}

void test_engine_timing_across_supported_sample_rates() {
    // Every rate the architecture names.
    const int rates[] = {44100, 48000, 88200, 96000, 192000};

    for (int rate : rates) {
        MorphFX::CoreEngine engine;
        CHECK(engine.create(rate, 256, 1));
        engine.setDelayTimeA(100.0f);
        engine.setFilterCutoff(20000.0f);

        const int expected = rate / 10; // 100 ms
        const int frames = rate / 4;    // 250 ms: the echo plus a short tail
        std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
        input[0] = 1.0f;
        std::vector<float> output(static_cast<std::size_t>(frames), 0.0f);

        int offset = 0;
        while (offset < frames) {
            const int chunk = std::min(kBlockSize, frames - offset);
            engine.process(input.data() + offset, output.data() + offset, chunk);
            offset += chunk;
        }

        // The echo onset is the delay measurement, and it must be exact.
        CHECK(firstNonZeroIndex(output) == expected);

        // The 20 kHz low-pass rings past the onset and its peak lags it by two
        // samples at 192 kHz, one at 88.2/96, none at 44.1/48. Its height falls
        // with the rate (0.86 at 44.1 kHz to 0.44 at 192 kHz), so the bound only
        // has to prove the echo is there.
        float peak = 0.0f;
        const int peakIndex = findPeakIndex(output, peak);
        CHECK(std::abs(peakIndex - expected) <= 2);
        CHECK(peak > 0.3f);
    }

    // A prepared engine can move to the highest rate and keep its timing.
    MorphFX::CoreEngine reconfigured;
    CHECK(reconfigured.create(44100, 256, 1));
    reconfigured.setDelayTimeA(100.0f);
    reconfigured.setFilterCutoff(20000.0f);

    reconfigured.prepare(192000, 512, 1);
    CHECK_NEAR(reconfigured.getDelayTimeA(), 100.0f, 1e-4f);

    const int frames = 48000; // 250 ms at 192 kHz
    std::vector<float> input(static_cast<std::size_t>(frames), 0.0f);
    input[0] = 1.0f;
    std::vector<float> output(static_cast<std::size_t>(frames), 0.0f);

    // One call, 94 times the prepared block.
    reconfigured.process(input.data(), output.data(), frames);

    CHECK(firstNonZeroIndex(output) == 19200); // 100 ms at 192 kHz

    float peak = 0.0f;
    const int peakIndex = findPeakIndex(output, peak);
    CHECK(std::abs(peakIndex - 19200) <= 2);
    CHECK(peak > 0.3f);

    std::cout << "[PASS] engine: 100 ms echo onset exact at "
              << "44.1/48/88.2/96/192 kHz, reconfigure to 192 kHz included\n";
}

void test_engine_processes_blocks_larger_than_prepared() {
    constexpr int kPreparedBlock = 256;

    // Both delay times must be shorter than the 1000-frame window below, or the
    // echoes fall outside it and the comparison is two silent buffers.
    const auto configure = [](MorphFX::CoreEngine& engine) {
        CHECK(engine.create(kSampleRate, kPreparedBlock, 2));
        engine.setDelayTimeA(5.0f);
        engine.setDelayTimeB(10.0f);
        engine.setFeedbackA(0.3f);
        engine.setCrossFeedback(0.1f);
        engine.setFilterCutoff(12000.0f);
        engine.setLFOFrequency(2.0f);
        engine.setModulationDepth(3.0f);
        engine.setMorphPosition(0.4f);
    };

    // 1000 frames is 3 x 256 + 232: not a multiple of the prepared size.
    const int frames = 1000;
    std::vector<float> input(static_cast<std::size_t>(frames) * 2, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>((i * 29) % 97) / 97.0f - 0.5f;
    }

    std::vector<float> wholeOutput(static_cast<std::size_t>(frames) * 2, 0.0f);
    std::vector<float> slicedOutput(static_cast<std::size_t>(frames) * 2, 0.0f);

    // One call bigger than the prepared block: the engine has to split it.
    MorphFX::CoreEngine whole;
    configure(whole);
    whole.process(input.data(), wholeOutput.data(), frames);

    // Same audio handed over in small slices: chunking must not change the
    // signal, only where the internal block boundaries fall.
    MorphFX::CoreEngine sliced;
    configure(sliced);
    for (int offset = 0; offset < frames; offset += 97) {
        const int chunk = std::min(97, frames - offset);
        sliced.process(input.data() + static_cast<std::size_t>(offset) * 2,
                       slicedOutput.data() + static_cast<std::size_t>(offset) * 2,
                       chunk);
    }

    float maxDifference = 0.0f;
    float peakMagnitude = 0.0f;
    for (std::size_t i = 0; i < wholeOutput.size(); ++i) {
        maxDifference = std::max(maxDifference,
                                 std::fabs(wholeOutput[i] - slicedOutput[i]));
        peakMagnitude = std::max(peakMagnitude, std::fabs(wholeOutput[i]));
    }

    // Two silent engines would also differ by zero, so require real signal
    // before trusting the comparison.
    CHECK(peakMagnitude > 0.05f);
    CHECK_NEAR(maxDifference, 0.0f, 1e-6f);

    // Delay timing survives a single call 32 times the prepared block size.
    MorphFX::CoreEngine oversized;
    CHECK(oversized.create(kSampleRate, kPreparedBlock, 1));
    oversized.setDelayTimeA(100.0f);
    oversized.setDelayTimeB(250.0f);
    oversized.setFilterCutoff(20000.0f);

    const int bigFrames = kPreparedBlock * 32;
    std::vector<float> impulse(static_cast<std::size_t>(bigFrames), 0.0f);
    std::vector<float> bigOutput(static_cast<std::size_t>(bigFrames), 0.0f);
    impulse[0] = 1.0f;
    oversized.process(impulse.data(), bigOutput.data(), bigFrames);

    float peak = 0.0f;
    const int peakIndex = findPeakIndex(bigOutput, peak);
    CHECK(peakIndex == 4410);
    CHECK(peak > 0.5f);

    // The chunking path stays allocation-free.
    test::beginAllocationProbe();
    whole.process(input.data(), wholeOutput.data(), frames);
    const std::size_t allocations = test::endAllocationProbe();
    CHECK(allocations == 0);

    std::cout << "[PASS] engine: a 1000-frame block on a 256-frame prepared size "
              << "matches sliced processing (max diff " << maxDifference
              << "), peak " << peakIndex << "\n";
}

void test_engine_process_makes_no_allocations() {
    MorphFX::CoreEngine engine;
    CHECK(engine.create(kSampleRate, kBlockSize, 2));
    engine.setDelayTimeA(60.0f);
    engine.setDelayTimeB(180.0f);
    engine.setFeedbackA(0.4f);
    engine.setFeedbackB(0.3f);
    engine.setCrossFeedback(0.2f);
    engine.setLFOFrequency(1.5f);
    engine.setModulationDepth(8.0f);
    engine.setFilterCutoff(12000.0f);

    // Buffers and all engine memory are prepared up front, as a host would.
    std::vector<float> input(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    std::vector<float> output(static_cast<std::size_t>(kBlockSize) * 2, 0.0f);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<float>(i % 97) / 97.0f - 0.5f;
    }

    // Self-check: a probe that never fires would make the real check vacuous.
    test::beginAllocationProbe();
    float* scratch = new float[64];
    delete[] scratch;
    CHECK(test::endAllocationProbe() > 0);

    test::beginAllocationProbe();
    for (int block = 0; block < 64; ++block) {
        engine.process(input.data(), output.data(), kBlockSize);
    }
    const std::size_t allocations = test::endAllocationProbe();

    CHECK(allocations == 0);
    std::cout << "[PASS] engine: process() made " << allocations
              << " allocations over 64 blocks\n";
}

} // namespace

int main() {
    std::cout << "MorphFX DSP tests\n" << std::endl;

    test_delay_line_silence();
    test_delay_line_impulse_timing();
    test_delay_line_set_delay();
    test_delay_line_reconfigure();
    test_filter_channel_handling();
    test_lfo_rate_and_phase();
    test_no_nan_output();

    test_engine_lfo_does_not_overwrite_audio();
    test_engine_delay_timing();
    test_engine_echo_swing_timing_and_bounds();
    test_engine_tape_stop_gesture();
    test_engine_echo_gate_pattern();
    test_reverse_reader_reverses_the_repeat_and_blends();
    test_reverse_paths_read_forward_and_backward_peaks();
    test_reverse_above_1000_ms_stays_forward();
    test_reverse_limit_fades_over_20_ms();
    test_reverse_stress_stays_finite();
    test_engine_morph_selects_path();
    test_engine_stereo_isolation();
    test_engine_feedback_is_bounded();
    test_engine_feedback_tails();
    test_engine_timing_across_supported_sample_rates();
    test_engine_processes_blocks_larger_than_prepared();
    test_engine_process_makes_no_allocations();

    test_parameter_metadata();
    test_envelope_destination_plumbing();
    test_parameter_normalisation();
    test_parameter_curves();
    test_parameter_clamping_and_unknown_ids();
    test_smoothed_value_ramp();
    test_parameter_smoothing_in_engine();
    test_feedback_limit_holds_during_a_ramp();
    test_parameters_survive_prepare_and_reset();
    test_reset_clears_the_delay_tail();
    test_parameter_updates_make_no_allocations();
    test_parameter_handoff_with_concurrent_writer();

    test_feedback_tone_default_is_the_old_render();
    test_feedback_tone_damps_a_repeat();
    test_feedback_tone_paths_are_independent();
    test_feedback_tone_reaches_the_cross_path();
    test_feedback_tone_state_is_per_channel();

    test_tap_is_silent_until_its_level();
    test_tap_places_two_heads();
    test_tap_feedback_repeats_the_main_head();
    test_tap_head_clamps_to_the_main_head();
    test_tap_level_scales_both_heads();
    test_tap_passes_through_the_shared_filter();
    test_tap_follows_the_morph_crossfade();
    test_tap_is_part_of_the_wet_signal();

    test_diffusion_default_is_the_old_render();
    test_diffusion_separates_the_channels();
    test_diffusion_keeps_the_echo_at_its_time();
    test_diffusion_stays_bounded();
    test_diffusion_process_makes_no_allocations();
    test_diffusion_tables_differ_per_end();
    test_diffusion_memory_is_measured();
    test_diffusion_graph_takes_its_end();

    test_loop_pitch_default_is_the_old_render();
    test_loop_pitch_shifts_each_repeat();
    test_loop_pitch_adds_the_shifter_latency();
    test_loop_pitch_gain_stays_inside_unity();
    test_loop_pitch_memory_is_measured();
    test_loop_pitch_stays_bounded();
    test_loop_pitch_turn_keeps_the_wet();

    test_loop_colour_default_is_the_old_render();
    test_loop_colour_drive_adds_harmonics_and_keeps_gain();
    test_loop_colour_wobble_moves_the_repeat();
    test_loop_colour_full_stage_stays_bounded();

    test_matrix_default_routes_nothing();
    test_matrix_pair_and_cell_are_one_row();
    test_matrix_cell_is_deterministic();
    test_matrix_cells_sum_and_clamp();
    test_matrix_lfo_row_moves_its_destination();
    test_matrix_cell_fades_in_across_a_morph();
    test_matrix_configuration_carries_cells();
    test_matrix_random_source_stays_inside_its_span();
    test_matrix_random_source_steps_at_a_fixed_rate();
    test_matrix_random_source_does_not_repeat();
    test_filter_type_default_is_low_pass();
    test_filter_type_high_pass_rejects_low_tones();
    test_filter_type_band_pass_rejects_both_sides();
    test_filter_response_matches_type_and_cutoff();
    test_tilt_response_matches_the_wet_tilt();
    test_filter_type_change_clears_the_state();
    test_matrix_rejects_cells_out_of_range();

    test_reverb_is_silent_until_its_level();
    test_reverb_tail_outlives_the_input();
    test_reverb_level_scales_the_tail();
    test_reverb_decay_changes_the_tail();
    test_reverb_damping_darkens_the_tail();
    test_reverb_width_spreads_the_channels();
    test_reverb_follows_the_filter();
    test_reverb_reset_clears_the_tail();
    test_reverb_process_makes_no_allocations();
    test_reverb_memory_matches_the_measurement();
    test_reverb_may_stand_alone();
    test_reverb_stays_bounded();

    test_pitch_reports_the_engaged_latency();
    test_pitch_shift_ratio_is_measured();
    test_pitch_unity_is_the_reported_delay();
    test_pitch_peak_of_the_window_is_the_reported_delay();
    test_pitch_stereo_is_coherent();
    test_pitch_impulse_stays_inside_the_span();
    test_pitch_level_blends_and_bypasses();
    test_pitch_process_makes_no_allocations();
    test_pitch_memory_matches_the_measurement();
    test_pitch_stays_bounded();

    test_pitch_engine_untouched_patch_is_the_old_render();
    test_pitch_engine_delays_the_dry_by_the_reported_latency();
    test_pitch_engine_feeds_the_shifter_to_the_delay_paths();
    test_pitch_engine_blends_the_dry_into_the_wet_input();
    test_pitch_engine_process_makes_no_allocations_with_pitch();
    test_pitch_engine_pitch_survives_prepare_and_reset();

    test_morph_configuration();
    test_parameter_interpolation_policies();
    test_morph_curve_shaping();
    test_morph_curve_families();
    test_morph_family_comes_from_the_parameter();
    test_manual_morph();
    test_timed_morph_a_to_b_and_back();
    test_morph_reversal_and_retrigger();
    test_morph_adopts_external_position_writes();
    test_morph_curve_comes_from_the_parameter();
    test_morph_advance_makes_no_allocations();
    test_morph_endpoints_reach_the_audio_path();

    test_graph_topology_validation();
    test_graph_repair_finds_a_valid_set();
    test_engine_builds_the_set();
    test_engine_set_is_heard();
    test_engine_set_latency();
    test_engine_set_budget();

    test_graph_compatibility_decision();
    test_equal_power_crossfade_gains();
    test_crossfade_selects_graph_by_mix();
    test_crossfade_is_equal_power_not_equal_gain();
    test_crossfade_advances_within_a_block();
    test_crossfade_timed_transition();
    test_crossfade_retrigger_is_continuous();
    test_crossfade_rejects_unprepared_use();
    test_transition_budget_chooses_mode();
    test_swap_mode_runs_one_graph_at_a_time();
    test_swap_mode_is_click_free();
    test_crossfade_process_makes_no_allocations();
    test_crossfade_retarget_is_never_torn();
    test_crossfade_reclaim_defers_while_a_block_is_in_flight();
    test_crossfade_reports_a_stalled_retirement();
    test_crossfade_topology_change_uses_the_pool();
    test_crossfade_aligns_a_latency_difference();
    test_crossfade_double_change_inside_an_alignment_length_is_unaligned();
    test_crossfade_aligned_change_makes_no_allocations();
    test_crossfade_sum_holds_power_through_the_fade();
    test_crossfade_request_to_the_current_mix_jumps();
    test_crossfade_serviced_retirement();

    test_graph_state_publishes_at_a_block_boundary();
    test_graph_state_rejects_invalid_publishes();
    test_graph_state_retires_the_replaced_graph();
    test_graph_state_initialisation_is_deterministic();
    test_graph_state_retired_graph_is_inert();
    test_graph_state_audio_path_makes_no_allocations();
    test_graph_state_survives_concurrent_publishing();

    test_resource_bytes_match_the_recorded_figures();
    test_resource_budget_holds_the_recorded_formats();
    test_prepare_refusal_keeps_a_running_engine();
    test_fresh_engine_stays_unprepared_after_a_refusal();
    test_graph_pool_builds_the_graphs_own_set();

    test_randomizer_is_deterministic_from_its_seed();
    test_randomizer_draws_inside_the_parameter_table();
    test_randomizer_skips_the_controller_ids_by_policy();
    test_randomizer_topologies_are_valid();
    test_routing_mode_morphs_whole();
    test_scramble_pair_morphs_through_valid_values();
    test_random_patches_stay_bounded_on_the_engine();
    test_randomizer_makes_no_allocations();

    test_stress_patch_is_the_ceiling();
    test_stress_ceiling_fits_both_budgets();
    test_stress_ceiling_does_not_grow();
    test_stress_drawn_patches_stay_finite_and_allocation_free();
    test_stress_ceiling_transition_makes_no_allocations();

    if (g_testFailures == 0) {
        std::cout << "\nALL TESTS PASSED" << std::endl;
        return 0;
    }

    std::cerr << "\n" << g_testFailures << " CHECK(S) FAILED" << std::endl;
    return 1;
}
