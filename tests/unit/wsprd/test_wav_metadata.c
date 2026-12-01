// Unit test for the LIST-INFO 'ICMT' reader wsprd uses to recover the dial
// frequency of a WSJT-X recording. Each case writes a small WAV file whose
// chunk layout matches Audio/BWFFile.cpp (LIST after the sample data).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lib/wsprd/wav_metadata.h"

static int failures = 0;

static void put_u32(unsigned char *p, unsigned long v)
{
    p[0]=v&0xff; p[1]=(v>>8)&0xff; p[2]=(v>>16)&0xff; p[3]=(v>>24)&0xff;
}

static void put_chunk(FILE *fp, const char *id, const char *payload, size_t size)
{
    unsigned char desc[8];
    memcpy(desc,id,4);
    put_u32(desc+4,(unsigned long)size);
    fwrite(desc,1,sizeof desc,fp);
    fwrite(payload,1,size,fp);
    if (size & 1) fputc(0,fp);
}

// Writes a 2-sample WAV, optionally followed by a LIST-INFO chunk holding
// `comment` as its 'ICMT' entry. riff_size is the value to declare in the
// header; -1 declares the conforming one, everything after the first eight
// bytes.
static int write_wav_sized(const char *path, const char *comment, long riff_size)
{
    static const unsigned char fmt[16]={1,0,1,0,0x20,0x2e,0,0,0x40,0x5c,0,0,2,0,16,0};
    static const unsigned char samples[4]={0,0,0,0};
    FILE *fp=fopen(path,"wb");
    if (!fp) return -1;
    fwrite("RIFF\0\0\0\0WAVE",1,12,fp);
    put_chunk(fp,"fmt ",(const char *)fmt,sizeof fmt);
    put_chunk(fp,"data",(const char *)samples,sizeof samples);
    if (comment) {
        char list[256];
        size_t size=0;
        memcpy(list,"INFO",4); size += 4;
        memcpy(list+size,"ISRC",4); size += 4;
        put_u32((unsigned char *)list+size,5); size += 4;
        memcpy(list+size,"K1JT",5); size += 5;
        list[size++]=0;                              // pad ISRC to even length
        memcpy(list+size,"ICMT",4); size += 4;
        size_t length=strlen(comment)+1;
        put_u32((unsigned char *)list+size,(unsigned long)length); size += 4;
        memcpy(list+size,comment,length); size += length;
        put_chunk(fp,"LIST",list,size);
    }
    {
        long total=ftell(fp);
        unsigned char size[4];
        if (total < 8) {fclose(fp);return -1;}
        put_u32(size,(unsigned long)(riff_size < 0 ? total-8 : riff_size));
        if (fseek(fp,4,SEEK_SET) != 0) {fclose(fp);return -1;}
        fwrite(size,1,sizeof size,fp);
    }
    fclose(fp);
    return 0;
}

static int write_wav(const char *path, const char *comment)
{
    return write_wav_sized(path,comment,-1);
}

static void expect_frequency(const char *label, const char *comment,
                             int expect_status, double expected)
{
    const char *path="test_wav_metadata.wav";
    if (write_wav(path,comment)) {
        fprintf(stderr,"%s: cannot write %s\n",label,path);
        failures++;
        return;
    }
    double freq=-1;
    int status=wav_metadata_dial_frequency_MHz(path,&freq);
    remove(path);
    if (status != expect_status) {
        fprintf(stderr,"%s: expected status %d, got %d\n",label,expect_status,status);
        failures++;
        return;
    }
    if (!status && (freq-expected > 5.0e-7 || expected-freq > 5.0e-7)) {
        fprintf(stderr,"%s: expected %.6f MHz, got %.6f MHz\n",label,expected,freq);
        failures++;
    }
}

int main(void)
{
    expect_frequency("WSPR 20 m","Mode=WSPR; Freq=14.097100",0,14.0971);
    expect_frequency("WSPR 2200 m","Mode=WSPR; Freq=0.136000",0,0.136);
    expect_frequency("trailing fields",
                     "Mode=FT8; Freq=7.074000; DXCall=K1JT; DXGrid=FN20",0,7.074);
    expect_frequency("sub mode field",
                     "Mode=FST4W; Sub Mode=120A; Freq=14.095600",0,14.0956);

    // Freq is written in the recording station's locale.
    expect_frequency("comma decimal separator","Mode=WSPR; Freq=14,097100",0,14.0971);
    expect_frequency("group separator","Mode=WSPR; Freq=1,296.500000",0,1296.5);
    expect_frequency("European grouping","Mode=WSPR; Freq=1.296,500000",0,1296.5);
    expect_frequency("non-breaking group separator",
                     "Mode=WSPR; Freq=10\xc2\xa0""368.200000",0,10368.2);

    expect_frequency("apostrophe grouping","Mode=WSPR; Freq=1'296.500000",0,1296.5);

    // Only the field named exactly Freq counts, and only a number is read.
    expect_frequency("other field ending in Freq","Mode=WSPR; CenterFreq=7.038600",-1,0);
    expect_frequency("Freq after a longer name",
                     "Mode=WSPR; CenterFreq=7.038600; Freq=14.097100",0,14.0971);
    expect_frequency("letters in the value","Mode=WSPR; Freq=abc12",-1,0);
    expect_frequency("units in the value","Mode=WSPR; Freq=14.097100 MHz",-1,0);
    expect_frequency("negative value","Mode=WSPR; Freq=-14.097100",-1,0);
    // Recorded with no dial frequency known: nothing to apply.
    expect_frequency("zero frequency",
                     "Mode=JTTY; Sub Mode=11A; Freq=0.000000; DXCall=DB0QP",-1,0);

    expect_frequency("no LIST chunk",NULL,-1,0);
    expect_frequency("no Freq field","Mode=WSPR",-1,0);
    expect_frequency("empty Freq field","Mode=WSPR; Freq=",-1,0);

    // WSJT-X leaves the pad byte of an odd-length trailing LIST out of the
    // RIFF size, so that chunk ends exactly on the bound. It must still read.
    {
        const char *path="test_wav_metadata_pad.wav";
        // 24 characters, so the LIST payload is odd and carries a pad byte.
        if (!write_wav(path,"Mode=WSPR; Freq=7.040000")) {
            FILE *fp=fopen(path,"r+b");
            long total = fp && fseek(fp,0,SEEK_END) == 0 ? ftell(fp) : 0;
            if (total > 9 && fseek(fp,4,SEEK_SET) == 0) {
                unsigned char size[4];
                put_u32(size,(unsigned long)(total-9));   // pad byte left out
                fwrite(size,1,sizeof size,fp);
            }
            if (fp) fclose(fp);
            double freq=-1;
            int status=wav_metadata_dial_frequency_MHz(path,&freq);
            if (status || freq-7.04 > 5.0e-7 || 7.04-freq > 5.0e-7) {
                fprintf(stderr,"pad byte outside RIFF size: expected 7.040000 MHz,"
                        " got %.6f MHz (status %d)\n",freq,status);
                failures++;
            }
            remove(path);
        } else {
            fprintf(stderr,"pad byte outside RIFF size: cannot write %s\n",path);
            failures++;
        }
    }

    // A LIST appended past the declared container is not this file's metadata.
    {
        const char *path="test_wav_metadata_outside.wav";
        // 40 covers the fmt and data chunks and ends where the LIST begins.
        if (!write_wav_sized(path,"Mode=WSPR; Freq=14.097100",40)) {
            double freq=-1;
            if (wav_metadata_dial_frequency_MHz(path,&freq) != -1 || freq != -1) {
                fprintf(stderr,"LIST outside the container: expected failure,"
                        " frequency untouched\n");
                failures++;
            }
            remove(path);
        } else {
            fprintf(stderr,"LIST outside the container: cannot write %s\n",path);
            failures++;
        }
    }

    // A chunk declaring nearly 4 GiB must end the scan, not overflow it.
    {
        const char *path="test_wav_metadata_huge.wav";
        FILE *fp=fopen(path,"wb");
        if (fp) {
            unsigned char desc[8]={'j','u','n','k',0xf0,0xff,0xff,0xff};
            fwrite("RIFF\0\0\0\0WAVE",1,12,fp);
            fwrite(desc,1,sizeof desc,fp);
            fclose(fp);
            double huge=-1;
            if (wav_metadata_dial_frequency_MHz(path,&huge) != -1 || huge != -1) {
                fprintf(stderr,"huge chunk: expected failure, frequency untouched\n");
                failures++;
            }
            remove(path);
        } else {
            fprintf(stderr,"huge chunk: cannot write %s\n",path);
            failures++;
        }
    }

    double freq=-1;
    if (wav_metadata_dial_frequency_MHz("no_such_file.wav",&freq) != -1) {
        fprintf(stderr,"missing file: expected failure\n");
        failures++;
    }

    if (failures) {
        fprintf(stderr,"test_wav_metadata: %d failure(s)\n",failures);
        return EXIT_FAILURE;
    }
    printf("test_wav_metadata: all checks passed\n");
    return EXIT_SUCCESS;
}
