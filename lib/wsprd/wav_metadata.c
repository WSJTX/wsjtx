/*
 This file is part of program wsprd, a detector/demodulator/decoder
 for the Weak Signal Propagation Reporter (WSPR) mode.

 File name: wav_metadata.c

 Copyright 2026, Joe Taylor, K1JT

 License: GNU GPL v3

 This program is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * WSJT-X tags each saved .wav file with a RIFF LIST-INFO chunk (written
 * by Audio/BWFFile.cpp, after the sample data). The 'ICMT' entry holds
 *
 *     Mode=WSPR; Freq=14.097100
 *
 * with further "; Key=value" fields in other modes. Freq is the dial
 * frequency in MHz, rendered in the writer's locale, so the separators
 * seen here depend on where the file was recorded: "1,296.500000" and
 * "1.296,500000" are the same frequency.
 */

#include "wav_metadata.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Long enough for every comment WSJT-X writes; a longer tag is truncated
// rather than grown, which at worst loses the frequency.
#define ICMT_LIMIT 512

static uint32_t chunk_size(const unsigned char *p, int big_endian)
{
    if (big_endian) {
        return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|(uint32_t)p[3];
    }
    return ((uint32_t)p[3]<<24)|((uint32_t)p[2]<<16)|((uint32_t)p[1]<<8)|(uint32_t)p[0];
}

// Converts the text of a 'Freq=' field to MHz. The last '.' or ',' is the
// decimal separator. Spaces, apostrophes and non-ASCII bytes (a locale's
// no-break or thin spaces) are group separators and are discarded; any
// other character rejects the field. Conversion is done by hand so that
// the result does not depend on the C locale wsprd happens to run in.
static int parse_frequency(const char *field, size_t length, double *value)
{
    size_t decimal = length;
    for (size_t i=0; i<length; i++) {
        if (field[i] == '.' || field[i] == ',') decimal = i;
    }

    int digits=0, fraction_digits=0;
    double whole=0, fraction=0, scale=1;
    for (size_t i=0; i<length; i++) {
        unsigned char c=(unsigned char)field[i];
        if (c >= '0' && c <= '9') {
            digits++;
            if (i < decimal) {
                whole = whole*10 + (c-'0');
            } else if (fraction_digits < 15) {   // beyond this a double gains nothing
                fraction = fraction*10 + (c-'0');
                scale *= 10;
                fraction_digits++;
            }
        } else if (c != '.' && c != ',' && c != ' ' && c != '\'' && c < 0x80) {
            return -1;
        }
    }
    if (!digits || whole >= 1.0e6) return -1;

    // A recording made with no dial frequency carries Freq=0.000000. There is
    // nothing to apply, so leave the caller's own fallback in charge.
    double result = whole + fraction/scale;
    if (result <= 0.0) return -1;

    *value = result;
    return 0;
}

// Finds the value of the field named exactly 'Freq' in an ICMT comment of
// "Key=value" fields separated by ';'.
static const char *frequency_field(const char *text, size_t *length)
{
    while (*text) {
        while (*text == ' ') text++;
        size_t field=strcspn(text,";");
        if (field >= 5 && !memcmp(text,"Freq=",5)) {
            *length = field-5;
            return text+5;
        }
        text += field;
        if (*text) text++;
    }
    return NULL;
}

// Scans the INFO subchunks spanning [offset, end) for 'ICMT'.
static int read_info_frequency(FILE *fp, long offset, long end, int big_endian,
                               double *freq_MHz)
{
    unsigned char desc[8];
    while (offset <= end && end-offset >= 8 && fseek(fp,offset,SEEK_SET) == 0
           && fread(desc,1,8,fp) == 8) {
        uint32_t size=chunk_size(desc+4,big_endian);
        long payload=offset+8;
        if ((uint64_t)size > (uint64_t)(end-payload)) return -1;
        if (!memcmp(desc,"ICMT",4)) {
            char text[ICMT_LIMIT];
            size_t count = size < sizeof text ? size : sizeof text - 1;
            if (fread(text,1,count,fp) != count) return -1;
            text[count]=0;
            size_t length;
            const char *field=frequency_field(text,&length);
            if (!field) return -1;
            return parse_frequency(field,length,freq_MHz);
        }
        offset = payload + size + (size&1);   // chunks are padded to even length
    }
    return -1;
}

int wav_metadata_dial_frequency_MHz(const char *filename, double *freq_MHz)
{
    unsigned char header[12];
    FILE *fp=fopen(filename,"rb");
    if (!fp) return -1;
    if (fread(header,1,sizeof header,fp) != sizeof header || memcmp(header+8,"WAVE",4)) {
        fclose(fp);
        return -1;
    }
    int big_endian = !memcmp(header,"RIFX",4);
    if (!big_endian && memcmp(header,"RIFF",4)) {fclose(fp);return -1;}

    // Anything after the RIFF size is outside the container and is not this
    // file's metadata. WSJT-X leaves the pad byte of an odd-length trailing
    // chunk out of that size, so a chunk may end exactly on this bound but
    // never past it. A zero size declares nothing, and the file itself bounds
    // the scan.
    uint32_t declared=chunk_size(header+4,big_endian);
    long container=LONG_MAX;
    if (declared && (uint64_t)declared <= (uint64_t)(LONG_MAX-8)) container=8+(long)declared;

    int status=-1;
    long offset=12;
    unsigned char desc[8];
    // Each step is checked before it is added: long is 32 bits on Windows.
    while (container-offset >= 8 && fseek(fp,offset,SEEK_SET) == 0 && fread(desc,1,8,fp) == 8) {
        uint32_t size=chunk_size(desc+4,big_endian);
        long payload=offset+8;
        if ((uint64_t)size > (uint64_t)(container-payload)) break;
        if (!memcmp(desc,"LIST",4) && size >= 4) {
            char form[4];
            if (fread(form,1,sizeof form,fp) != sizeof form) break;
            if (!memcmp(form,"INFO",4)) {
                status=read_info_frequency(fp,payload+4,payload+size,big_endian,freq_MHz);
                if (!status) break;
            }
        }
        offset = payload + size;
        if ((size&1) && offset < container) offset++;   // chunks are padded to even length
    }
    fclose(fp);
    return status;
}
