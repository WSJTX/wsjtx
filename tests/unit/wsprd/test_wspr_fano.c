#include <stdio.h>
#include <string.h>

#include "lib/wsprd/fano.h"

/* Deinterleaved K1ABC FN42 33 with deterministic soft errors and erasures.
 * Recovery requires backtracking and threshold relaxation, including the tail. */
static unsigned char noisy_symbols[162] = {
    100, 190, 126, 116, 117, 188, 194, 190, 118, 39, 139, 81, 128, 128, 128, 128,
    50, 145, 58, 80, 211, 111, 39, 110, 41, 200, 115, 120, 71, 143, 53, 152,
    170, 45, 177, 49, 114, 109, 134, 176, 194, 94, 101, 134, 105, 152, 134, 169,
    175, 69, 133, 190, 127, 100, 119, 205, 171, 181, 189, 100, 208, 123, 106, 188,
    205, 170, 132, 132, 168, 161, 112, 55, 172, 207, 146, 130, 109, 85, 124, 93,
    117, 139, 71, 208, 115, 128, 59, 100, 54, 69, 50, 132, 71, 48, 103, 92,
    54, 38, 199, 42, 146, 142, 204, 156, 117, 55, 155, 133, 135, 181, 72, 210,
    71, 119, 154, 48, 186, 139, 69, 196, 198, 106, 100, 77, 129, 154, 44, 200,
    153, 137, 133, 215, 94, 170, 58, 108, 127, 130, 142, 110, 151, 149, 97, 183,
    207, 175, 118, 46, 213, 78, 191, 106, 147, 111, 123, 91, 159, 144, 127, 172,
    171, 201
};

static int failures;

static void check_decode(const char *name, unsigned char symbols[162], int bias,
                         unsigned int budget, int expected_status,
                         unsigned int expected_metric, unsigned int expected_cycles,
                         unsigned int expected_progress,
                         const unsigned char expected_data[10])
{
    /* A timeout may copy nodes that the search never visited. */
    struct fano_node nodes[82] = {0};
    int mettab[2][256];
    for (int i = 0; i < 256; ++i) {
        mettab[0][i] = 128 - i - bias;
        mettab[1][i] = i - 128 - bias;
    }
    unsigned char data[11];
    memset(data, 0xa5, sizeof data);
    unsigned int metric = 0, cycles = 0, progress = 0;
    int status = fano_with_workspace(&metric, &cycles, &progress, data, symbols,
                                     81, mettab, 60, budget, nodes);
    if (status != expected_status || metric != expected_metric ||
        cycles != expected_cycles || progress != expected_progress) {
        fprintf(stderr, "%s: status/metric/cycles/progress expected %d/%u/%u/%u, "
                "got %d/%u/%u/%u\n", name, expected_status, expected_metric,
                expected_cycles, expected_progress, status, metric, cycles, progress);
        ++failures;
    }
    if (memcmp(data, expected_data, 10) != 0 || data[10] != 0xa5) {
        fprintf(stderr, "%s: decoded bytes or output boundary differ\n", name);
        ++failures;
    }
}

int main(void)
{
    static const unsigned char payload[10] = {
        0xf7, 0x0c, 0x23, 0x8b, 0x0d, 0x18, 0x40, 0, 0, 0
    };
    static const unsigned char timeout_path[10] = {
        0xf7, 0x0c, 0x23, 0x8b, 0x0d, 0xd7, 0, 0, 0, 0
    };
    static const unsigned char tie_path[10] = {
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xc0, 0, 0, 0
    };
    check_decode("noisy payload", noisy_symbols, 12, 20, 0, 3441, 1389, 80, payload);
    check_decode("limited search", noisy_symbols, 12, 1, -1, 1972, 83, 55, timeout_path);

    unsigned char ties[162];
    memset(ties, 128, sizeof ties);
    check_decode("ties favor one before zero tail", ties, 0, 2, 0, 0, 82, 80, tie_path);
    check_decode("completion at budget limit", ties, 0, 1, -1, 0, 82, 80, tie_path);
    return failures != 0;
}
