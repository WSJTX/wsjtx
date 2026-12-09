/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "wspr_demodulation.h"

#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "wspr_noncoherent.h"


static double consensus_frequency(const double real[162], const double imag[162])
{
    enum { segments = 3, pooled = segments, max_lag = 4 };
    const double radians_per_hz = 6.2831853071795864769 * 256.0 / 375.0;
    double cr[segments + 1][max_lag + 1] = {{0}};
    double ci[segments + 1][max_lag + 1] = {{0}};
    double weights[max_lag + 1];
    for (int lag = 1; lag <= max_lag; ++lag) {
        double spread = radians_per_hz * 0.05 * lag;
        weights[lag] = exp(-0.5 * spread * spread);
        for (int i = lag; i < 162; ++i) {
            int j = i - lag;
            double x = real[i] * real[j] + imag[i] * imag[j];
            double y = imag[i] * real[j] - real[i] * imag[j];
            cr[pooled][lag] += x;
            ci[pooled][lag] += y;
            int segment = i / (162 / segments);
            if (segment == j / (162 / segments)) {
                cr[segment][lag] += x;
                ci[segment][lag] += y;
            }
        }
    }

    double best[segments + 1] = {0}, frequency[segments + 1] = {0};
    for (int grid = -15; grid <= 15; ++grid) {
        double score[segments + 1] = {0};
        for (int lag = 1; lag <= max_lag; ++lag) {
            double angle = radians_per_hz * (grid * 0.01) * lag;
            // Score relative to zero offset so a flat spectrum selects zero.
            double x = weights[lag] * (cos(angle) - 1);
            double y = weights[lag] * sin(angle);
            for (int s = 0; s <= pooled; ++s)
                score[s] += cr[s][lag] * x + ci[s][lag] * y;
        }
        for (int s = 0; s <= pooled; ++s) {
            if (score[s] > best[s]) {
                best[s] = score[s];
                frequency[s] = grid * 0.01;
            }
        }
    }
    double full = frequency[pooled];
    if (full == 0)
        return 0;
    double disagreement = 0;
    for (int s = 0; s < segments; ++s) {
        double delta = frequency[s] - full;
        disagreement += delta * delta;
    }
    return full * (full * full / (full * full + disagreement / segments));
}

static void refine_fading_phase(struct wspr_noncoherent_tones *tones,
                                const unsigned char sync[162])
{
    const double tau = 6.2831853071795864769, period = 256.0 / 375.0;
    double real[162], imag[162];
    double phase_real = 1, phase_imag = 0;
    for (int i = 0; i < 162; ++i) {
        int tone = sync[i];
        double x = tones->real[tone][i] + tones->real[tone + 2][i];
        double y = tones->imag[tone][i] + tones->imag[tone + 2][i];
        real[i] = x * phase_real + y * phase_imag;
        imag[i] = y * phase_real - x * phase_imag;
        double next = phase_real * tones->phase_real[0][i] - phase_imag * tones->phase_imag[0][i];
        phase_imag = phase_imag * tones->phase_real[0][i] + phase_real * tones->phase_imag[0][i];
        phase_real = next;
    }
    double correction = consensus_frequency(real, imag);
    double c = cos(tau * correction * period), s = sin(tau * correction * period);
    for (int i = 0; i < 162; ++i)
        for (int tone = 0; tone < 4; ++tone) {
            double x = tones->phase_real[tone][i], y = tones->phase_imag[tone][i];
            tones->phase_real[tone][i] = x * c - y * s;
            tones->phase_imag[tone][i] = y * c + x * s;
        }
}

static const struct wspr_demodulation_trial trials[] = {
    {WSPR_DEMODULATION_NONCOHERENT, 1, WSPR_MAGNITUDE_DIFFERENCE},
    {WSPR_DEMODULATION_NONCOHERENT, 2, WSPR_MAGNITUDE_DIFFERENCE},
    {WSPR_DEMODULATION_NONCOHERENT, 3, WSPR_MAGNITUDE_DIFFERENCE},
    {WSPR_DEMODULATION_NONCOHERENT, 1, WSPR_NORMALIZED_MAGNITUDE_DIFFERENCE},
    {WSPR_DEMODULATION_FADING, 7, WSPR_MAGNITUDE_DIFFERENCE}
};

const struct wspr_demodulation_trial *wspr_demodulation_trial(size_t index)
{
    return index < WSPR_DEMODULATION_TRIAL_COUNT ? &trials[index] : NULL;
}

int wspr_demodulation_legacy_code(const struct wspr_demodulation_trial *trial)
{
    return trial->block_symbols + 3 * (trial->metric == WSPR_NORMALIZED_MAGNITUDE_DIFFERENCE);
}

void wspr_demodulation_init(struct wspr_demodulation_workspace *workspace,
                            const struct wspr_demodulation_input *input,
                            size_t timing_count, size_t trial_count)
{
    memset(workspace, 0, sizeof *workspace);
    workspace->input = *input;
    workspace->timing_count = timing_count;
    if (trial_count > 1)
        workspace->noncoherent = malloc(timing_count * sizeof *workspace->noncoherent);
}

void wspr_demodulation_destroy(struct wspr_demodulation_workspace *workspace)
{
    free(workspace->noncoherent);
    memset(workspace, 0, sizeof *workspace);
}

void wspr_demodulation_begin_candidate(struct wspr_demodulation_workspace *workspace,
                                       float frequency_hz, float drift_hz)
{
    wspr_demodulation_end_candidate(workspace);
    workspace->frequency_hz = frequency_hz;
    workspace->drift_hz = drift_hz;
}

void wspr_demodulation_end_candidate(struct wspr_demodulation_workspace *workspace)
{
    workspace->noncoherent_ready = 0;
}

void wspr_demodulation_soft_metrics(struct wspr_demodulation_workspace *workspace,
                                    const struct wspr_demodulation_trial *trial,
                                    size_t timing_index, int start_sample,
                                    unsigned char soft_metrics[162])
{
    const struct wspr_demodulation_input *input = &workspace->input;
    struct wspr_noncoherent_tones scratch;
    int cached = workspace->noncoherent && timing_index < workspace->timing_count &&
                 timing_index < 32;
    struct wspr_noncoherent_tones *tones = cached
        ? workspace->noncoherent + timing_index : &scratch;
    uint32_t mask = cached ? UINT32_C(1) << timing_index : 0;
    if (!cached || !(workspace->noncoherent_ready & mask)) {
        wspr_noncoherent_prepare_tones(input->real, input->imag, input->sample_count,
                                        workspace->frequency_hz, start_sample,
                                        workspace->drift_hz, tones);
        workspace->noncoherent_ready |= mask;
    }
    if (trial->kind == WSPR_DEMODULATION_FADING) {
        scratch = *tones;
        refine_fading_phase(&scratch, input->sync);
        wspr_fading_soft_metrics(&scratch, input->sync, input->metric_scale, soft_metrics);
    } else {
        wspr_noncoherent_soft_metrics(tones, input->sync, input->metric_scale,
                                       trial->block_symbols,
                                       trial->metric == WSPR_NORMALIZED_MAGNITUDE_DIFFERENCE,
                                       soft_metrics);
    }
}
