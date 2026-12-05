/*
 * Reader for the metadata WSJT-X records in saved .wav files.
 * See wav_metadata.c for the tag layout.
 */
#ifndef WAV_METADATA_H
#define WAV_METADATA_H

// Recovers the dial frequency, in MHz, from a WAV file's LIST-INFO 'ICMT'
// tag. Returns 0 and sets *freq_MHz on success, non-zero if the file is
// unreadable or carries no such tag (*freq_MHz is then untouched).
int wav_metadata_dial_frequency_MHz(const char *filename, double *freq_MHz);

#endif
