#include "q65.h"
#include "qra15_65_64_irr_e23.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void require (int condition, char const * message)
{
  if (!condition)
    {
      fprintf (stderr, "FAIL: %s\n", message);
      exit (1);
    }
}

static void set_candidate_probabilities (float * intrinsics, int const * codeword,
                                         float probability)
{
  for (int symbol = 0; symbol < 63; ++symbol)
    {
      for (int tone = 0; tone < 64; ++tone)
        intrinsics[symbol * 64 + tone] = (1.0f - probability) / 63.0f;
      intrinsics[symbol * 64 + codeword[symbol]] = probability;
    }
}

static void check_full_ap_list (void)
{
  q65_codec_ds codec;
  int (*codewords)[63] = calloc (Q65_FULLAPLIST_SIZE, sizeof *codewords);
  float intrinsics[63 * 64];
  int decoded[63], message[13], expected[13] = {0};

  require (codewords != NULL, "full AP list allocation failed");
  require (q65_init (&codec, &qra15_65_64_irr_e23) >= 0,
           "Q65 codec initialization failed");
  require (Q65_FULLAPLIST_SIZE == 511, "Q65 full AP list capacity changed");
  for (int index = 0; index < Q65_FULLAPLIST_SIZE; ++index)
    {
      expected[0] = index % 64;
      expected[1] = index / 64;
      require (q65_encode (&codec, codewords[index], expected) >= 0,
               "full AP candidate encoding failed");
    }

  int last = Q65_FULLAPLIST_SIZE - 1;
  set_candidate_probabilities (intrinsics, codewords[last], 0.9f);
  require (q65_decode_fullaplist (&codec, decoded, message, intrinsics,
                                 codewords[0], Q65_FULLAPLIST_SIZE) == last,
           "full AP decoder did not reach the final current-DX candidate");
  require (memcmp (decoded, codewords[last], sizeof decoded) == 0 &&
           memcmp (message, expected, sizeof message) == 0,
           "full AP decoder returned the wrong final candidate payload");

  int last_stored = last - 10;
  set_candidate_probabilities (intrinsics, codewords[last_stored], 0.9f);
  require (q65_decode_fullaplist (&codec, decoded, message, intrinsics,
                                 codewords[0], Q65_FULLAPLIST_SIZE) == last_stored,
           "full AP decoder did not reach the final stored-caller candidate");

  for (int index = 0; index < 63 * 64; ++index)
    intrinsics[index] = 1.0f / 64.0f;
  require (q65_decode_fullaplist (&codec, decoded, message, intrinsics,
                                 codewords[0], Q65_FULLAPLIST_SIZE) == Q65_DECODE_FAILED,
           "full AP decoder accepted uniform evidence at maximum capacity");
  require (q65_decode_fullaplist (&codec, decoded, message, intrinsics,
                                 codewords[0], Q65_FULLAPLIST_SIZE + 1) == Q65_DECODE_INVPARAMS,
           "full AP decoder accepted a list beyond capacity");

  // This likelihood lies between the admission thresholds for 411 and 511 entries.
  set_candidate_probabilities (intrinsics, codewords[0], expf (-255.0f / 63.0f));
  require (q65_decode_fullaplist (&codec, decoded, message, intrinsics,
                                 codewords[0], 411) == 0,
           "full AP decoder rejected the smaller-list boundary fixture");
  require (q65_decode_fullaplist (&codec, decoded, message, intrinsics,
                                 codewords[0], Q65_FULLAPLIST_SIZE) == Q65_DECODE_FAILED,
           "growing the full AP list failed to tighten admission");

  q65_free (&codec);
  free (codewords);
}

static void check_wide_fading_extension (void)
{
  q65_codec_ds codec;
  const int submode = 5; // Q65F (32 bins/tone)
  const int bins_per_symbol = 64 * (1 << submode) + 2 * Q65_GUARD_BINS;
  const int total_bins = 63 * bins_per_symbol;
  float * energies = malloc ((size_t) total_bins * sizeof *energies);
  float intrinsics[63 * 64];

  require (energies != NULL, "wide-fading energy buffer allocation failed");
  for (int i = 0; i < total_bins; ++i)
    energies[i] = 1.0f;

  require (q65_init (&codec, &qra15_65_64_irr_e23) >= 0,
           "Q65 codec initialization failed for wide fading test");

  for (int model = 0; model <= 1; ++model)
    {
      // Just below vs just above the hidx = 63 -> 64 boundary (B90Ts ~ 149.47).
      require (q65_intrinsics_fastfading (&codec, intrinsics, energies,
                                          submode, 148.0f, model) > 0,
               "table boundary intrinsics failed");
      int n_table = codec.nWeights;
      float w_center_table = codec.ffWeight[n_table - 1];
      float w_edge_table = codec.ffWeight[0];

      require (q65_intrinsics_fastfading (&codec, intrinsics, energies,
                                          submode, 151.0f, model) > 0,
               "analytical boundary intrinsics failed");
      int n_ana = codec.nWeights;
      float w_center_ana = codec.ffWeight[n_ana - 1];
      float w_edge_ana = codec.ffWeight[0];
      require (n_ana >= n_table, "boundary tap count shrank across hidx=63->64");
      require (fabsf (w_center_ana - w_center_table) / w_center_table < 0.15f,
               "center weight discontinuous across hidx=63->64");
      require (fabsf (w_edge_ana - w_edge_table) / w_edge_table < 0.25f,
               "edge weight discontinuous across hidx=63->64");

      // Wider spreads must flatten the weight profile instead of freezing at hidx=63.
      require (q65_intrinsics_fastfading (&codec, intrinsics, energies,
                                          submode, 400.0f, model) > 0,
               "wide analytical intrinsics failed at B90Ts=400");
      require (codec.nWeights == Q65_FASTFADING_MAXWEIGTHS,
               "wide analytical intrinsics did not utilize full guard-band window");
      float w_center_400 = codec.ffWeight[codec.nWeights - 1];
      float ratio_140 = w_center_ana / w_edge_ana;
      float ratio_400 = w_center_400 / codec.ffWeight[0];
      require (ratio_400 < ratio_140 * 0.7f,
               "wide spread weight profile did not flatten past hidx=63");

      require (q65_intrinsics_fastfading (&codec, intrinsics, energies,
                                          submode, 900.0f, model) > 0,
               "wide analytical intrinsics failed at B90Ts=900");
      float w_center_900 = codec.ffWeight[codec.nWeights - 1];
      float ratio_900 = w_center_900 / codec.ffWeight[0];
      require (ratio_900 >= 1.0f && ratio_900 < ratio_400 && w_center_900 < w_center_400,
               "very wide spread weight profile did not continue flattening");
    }

  require (q65_intrinsics_fastfading (&codec, intrinsics, energies,
                                      submode, 0.0f, 1) == Q65_DECODE_INVPARAMS,
           "non-positive B90Ts accepted");

  // Sub-unit B90 (hidx clamped to 0) must not depress EsNoMetric below the AWGN floor.
  require (q65_intrinsics_fastfading (&codec, intrinsics, energies,
                                      submode, 0.1f, 1) > 0,
           "narrow B90Ts intrinsics failed");
  require (fabsf (codec.ffEsNoMetric - codec.decoderEsNoMetric) < 1.0e-5f,
           "sub-unit B90 depressed EsNoMetric below AWGN floor");

  // When B90 exceeds the active guard-band window (maxWindowB90), EsNoMetric
  // must saturate instead of inflating for uncaptured tails.
  const float max_window_b90 =
    (2.0f * (Q65_FASTFADING_MAXWEIGTHS - 1)) / 0.576f > 240.0f
      ? (2.0f * (Q65_FASTFADING_MAXWEIGTHS - 1)) / 0.576f
      : 240.0f;
  const float b90ts_at_cap = max_window_b90 * 0.576f;
  require (q65_intrinsics_fastfading (&codec, intrinsics, energies,
                                      submode, b90ts_at_cap, 1) > 0,
           "window-cap intrinsics failed");
  float esno_cap = codec.ffEsNoMetric;
  require (q65_intrinsics_fastfading (&codec, intrinsics, energies,
                                      submode, b90ts_at_cap * 3.0f, 1) > 0,
           "beyond-cap intrinsics failed");
  float esno_beyond = codec.ffEsNoMetric;
  require (fabsf (esno_beyond - esno_cap) < 1.0e-4f,
           "EsNoMetric inflated beyond the active guard-band window");

  q65_free (&codec);
  free (energies);
}

int main (void)
{
  float intrinsics[64] = {0};
  int symbol = 0;

  for (int i = 0; i < 64; ++i)
    intrinsics[i] = 1.0f;

  require (q65_check_llh (NULL, &symbol, 1, 64, intrinsics) == 1,
           "valid codeword symbol rejected");

  symbol = -1;
  float llh = 123.0f;
  require (q65_check_llh (&llh, &symbol, 1, 64, intrinsics) == 0,
           "negative codeword symbol accepted");
  require (isinf (llh) && llh < 0.0f,
           "invalid codeword symbol left LLH undefined");

  symbol = 64;
  llh = 123.0f;
  require (q65_check_llh (&llh, &symbol, 1, 64, intrinsics) == 0,
           "out-of-range codeword symbol accepted");
  require (isinf (llh) && llh < 0.0f,
           "out-of-range codeword symbol left LLH undefined");

  check_full_ap_list ();
  check_wide_fading_extension ();
  return 0;
}
