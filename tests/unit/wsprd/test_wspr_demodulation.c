/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lib/wsprd/wspr_noncoherent.h"
#include "lib/wsprd/wspr_demodulation.h"

static int failures;
static int deny_allocations;
static size_t allocation_attempts;
static size_t noncoherent_preparations;

static void *workspace_malloc(size_t bytes)
{
    ++allocation_attempts;
    return deny_allocations ? NULL : malloc(bytes);
}

static void counted_noncoherent_prepare(const float *real, const float *imag,
                                         long sample_count, float frequency_hz,
                                         int start_sample, float drift_hz,
                                         struct wspr_noncoherent_tones *tones)
{
    ++noncoherent_preparations;
    wspr_noncoherent_prepare_tones(real, imag, sample_count, frequency_hz,
                                    start_sample, drift_hz, tones);
}

/* Interpose only the workspace's allocation and preparation calls. */
#define malloc workspace_malloc
#define wspr_noncoherent_prepare_tones counted_noncoherent_prepare
#include "lib/wsprd/wspr_demodulation.c"
#undef wspr_noncoherent_prepare_tones
#undef malloc

static void expect(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "%s\n", message);
        ++failures;
    }
}

static uint32_t next_random(uint32_t *state)
{
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state;
}

static void make_input(float *real, float *imag, unsigned char sync[162])
{
    uint32_t state = UINT32_C(0x351b804d);
    for (int symbol = 0; symbol < 162; ++symbol)
        sync[symbol] = next_random(&state) & 1;
    for (long sample = 0; sample < 45000; ++sample) {
        real[sample] = ((int)(next_random(&state) >> 16) - 32768) / 32768.0f;
        imag[sample] = ((int)(next_random(&state) >> 16) - 32768) / 32768.0f;
        real[sample] += 0.3 * cos(0.027 * sample);
        imag[sample] += 0.3 * sin(0.027 * sample);
    }
}

static void direct_metrics(const struct wspr_demodulation_input *input,
                            const struct wspr_demodulation_trial *trial,
                            float frequency_hz, int start_sample, float drift_hz,
                            unsigned char soft_metrics[162])
{
    struct wspr_noncoherent_tones tones;
    wspr_noncoherent_prepare_tones(input->real, input->imag, input->sample_count,
                                    frequency_hz, start_sample, drift_hz, &tones);
    if (trial->kind == WSPR_DEMODULATION_FADING) {
        refine_fading_phase(&tones, input->sync);
        wspr_fading_soft_metrics(&tones, input->sync, input->metric_scale, soft_metrics);
    } else
        wspr_noncoherent_soft_metrics(&tones, input->sync, input->metric_scale,
                                       trial->block_symbols,
                                       trial->metric == WSPR_NORMALIZED_MAGNITUDE_DIFFERENCE,
                                       soft_metrics);
}

static void compare_candidate(struct wspr_demodulation_workspace *workspace,
                               size_t trial_count, float frequency_hz,
                               int start_sample, float drift_hz)
{
    unsigned char actual[162], expected[162];
    size_t before_noncoherent = noncoherent_preparations;
    wspr_demodulation_begin_candidate(workspace, frequency_hz, drift_hz);
    for (size_t trial_index = 0; trial_index < trial_count; ++trial_index) {
        const struct wspr_demodulation_trial *trial = wspr_demodulation_trial(trial_index);
        for (size_t timing = 0; timing < 2; ++timing) {
            int shifted_start = start_sample - (int)timing * 8;
            wspr_demodulation_soft_metrics(workspace, trial, timing, shifted_start, actual);
            direct_metrics(&workspace->input, trial, frequency_hz, shifted_start,
                             drift_hz, expected);
            expect(!memcmp(actual, expected, sizeof actual),
                   "workspace and independent preparation produce identical soft bytes");
        }
    }
    expect(noncoherent_preparations - before_noncoherent ==
           (deny_allocations ? 2 * trial_count : 2),
           "noncoherent preparation is shared only while storage is available");
    wspr_demodulation_end_candidate(workspace);
}

static void test_workspace(int fail_allocations,
                            size_t trial_count)
{
    float *real = malloc(45000 * sizeof *real);
    float *imag = malloc(45000 * sizeof *imag);
    unsigned char sync[162];
    if (!real || !imag) exit(2);
    make_input(real, imag, sync);
    struct wspr_demodulation_input input = {real, imag, 45000, sync, 50};
    struct wspr_demodulation_workspace workspace;
    deny_allocations = fail_allocations;
    allocation_attempts = 0;
    wspr_demodulation_init(&workspace, &input, 2, trial_count);
    compare_candidate(&workspace, trial_count, 37.625f, 375, 0.0f);
    compare_candidate(&workspace, trial_count, -13.125f, -17, 2.25f);
    for (long sample = 0; sample < 45000; ++sample) {
        real[sample] += 0.2 * sin(0.051 * sample);
        imag[sample] -= 0.2 * cos(0.051 * sample);
    }
    compare_candidate(&workspace, trial_count, -13.125f, -17, 2.25f);
    if (fail_allocations)
        expect(allocation_attempts == 1,
               "failed allocation is attempted once per storage lifetime");
    wspr_demodulation_destroy(&workspace);
    deny_allocations = 0;
    free(real);
    free(imag);
}


static void test_frequency_consensus(void)
{
    const double radians_per_hz = 6.2831853071795864769 * 256.0 / 375.0;
    const double offsets[] = {-0.12, -0.04, 0.0, 0.04, 0.12};
    double real[162] = {0}, imag[162] = {0};
    double correction = consensus_frequency(real, imag);
    expect(isfinite(correction) && correction == 0.0,
           "zero observations select zero frequency correction");
    for (size_t trial = 0; trial < sizeof offsets / sizeof *offsets; ++trial) {
        for (int i = 0; i < 162; ++i) {
            int segment = i / 54;
            double phase = 0.7 + 1.3 * segment + radians_per_hz * offsets[trial] * (i % 54);
            real[i] = cos(phase);
            imag[i] = sin(phase);
        }
        correction = consensus_frequency(real, imag);
        expect(isfinite(correction) && fabs(correction - offsets[trial]) < 1e-6,
               "agreeing segments retain the signed frequency offset across phase changes");
    }
    for (int sign = -1; sign <= 1; sign += 2) {
        for (int i = 0; i < 162; ++i) {
            int segment = i / 54;
            double frequency = sign * (segment == 2 ? -0.12 : 0.12);
            double phase = 0.7 + 1.3 * segment + radians_per_hz * frequency * (i % 54);
            real[i] = cos(phase);
            imag[i] = sin(phase);
        }
        correction = consensus_frequency(real, imag);
        expect(isfinite(correction) && sign * correction > 0 && fabs(correction) < 0.06,
               "contradictory segments shrink the dominant correction below half its offset");
    }
}

static void test_phase_refinement(void)
{
    const double tau = 6.2831853071795864769, period = 256.0 / 375.0;
    const double offsets[] = {-0.12, -0.04, 0.0, 0.04, 0.12};
    float real[45000] = {0}, imag[45000] = {0};
    unsigned char sync[162], soft[162];
    struct wspr_noncoherent_tones tones;
    for (size_t trial = 0; trial < sizeof offsets / sizeof *offsets; ++trial) {
        double phase = 0.7;
        for (int symbol = 0; symbol < 162; ++symbol) {
            sync[symbol] = (symbol * 7 + symbol / 3) % 2;
            int tone = sync[symbol] + 2 * ((symbol * 3 + symbol / 5) % 2);
            double frequency = 2.6 + offsets[trial] + (tone - 1.5) / period;
            for (int j = 0; j < 256; ++j) {
                int sample = 375 + 256 * symbol + j;
                real[sample] = cos(phase);
                imag[sample] = sin(phase);
                phase += tau * frequency / 375.0;
            }
        }
        wspr_noncoherent_prepare_tones(real, imag, 45000, 2.6f, 375, 0.0f, &tones);
        double before = atan2(tones.phase_imag[0][0], tones.phase_real[0][0]);
        refine_fading_phase(&tones, sync);
        double after = atan2(tones.phase_imag[0][0], tones.phase_real[0][0]);
        double correction = remainder(after - before, tau) / (tau * period);
        expect(isfinite(correction) && fabs(correction - offsets[trial]) < 1e-6,
               "sample-level continuous-phase 4FSK receives the correct signed phase increment");
    }
    memset(&tones, 0, sizeof tones);
    for (int i = 0; i < 162; ++i)
        for (int tone = 0; tone < 4; ++tone) tones.phase_real[tone][i] = 1;
    refine_fading_phase(&tones, sync);
    wspr_fading_soft_metrics(&tones, sync, 50, soft);
    for (int i = 0; i < 162; ++i)
        expect(soft[i] == 128, "zero residual remains neutral after phase refinement");
}

int main(void)
{
    test_frequency_consensus();
    test_phase_refinement();
    test_workspace(0, 4);
    test_workspace(0, 5);
    test_workspace(1, 4);
    test_workspace(1, 5);
    return failures != 0;
}
