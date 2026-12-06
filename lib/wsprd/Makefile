CC = gcc
FC = gfortran

CFLAGS= -I/usr/include -Wall -Wno-missing-braces -Wno-unused-result -O3 -ffast-math
LDFLAGS = -L/usr/lib
FFLAGS = -O2 -Wall -Wno-conversion
LIBS = -lfftw3f -lm -lgfortran

# Default rules
%.o: %.c $(DEPS)
	${CC} ${CFLAGS} -c $<
%.o: %.f
	${FC} ${FFLAGS} -c $<
%.o: %.F
	${FC} ${FFLAGS} -c $<
%.o: %.f90 
	${FC} ${FFLAGS} -c $<
%.o: %.F90
	${FC} ${FFLAGS} -c $<

all:    wsprd wsprsim

DEPS = wspr_decoder.h wsprd_decode.h wav_metadata.h ../../DecoderEngine.h  wsprsim_utils.h wsprd_utils.h fano.h jelinek.h nhash.h wspr_pack.h ../lookup3.h

lookup3.o: ../lookup3.c ../lookup3.h
	${CC} ${CFLAGS} -c $< -o $@

indexx.o: ../indexx.f90
	${FC} -o indexx.o ${FFLAGS} -c ../indexx.f90 

OBJS1 = wsprd.o wsprd_decode.o wav_metadata.o wspr_decoder.o wspr_noncoherent.o wspr_demodulation.o wsprsim_utils.o wspr_pack.o wsprd_utils.o tab.o fano.o jelinek.o nhash.o lookup3.o indexx.o osdwspr.o wspr_parallel.o wspr_tsan.o

wspr_decoder.o wspr_demodulation.o: wspr_noncoherent.h wspr_demodulation.h
wspr_noncoherent.o: wspr_noncoherent.h

wsprd: $(OBJS1)
	$(CC) -o $@ $^ $(CFLAGS) $(LDFLAGS) $(LIBS)

OBJS2 = wsprsim.o wsprsim_utils.o wspr_pack.o tab.o fano.o nhash.o lookup3.o

wsprsim: $(OBJS2)
	$(CC) -o $@ $^ $(CFLAGS) $(LDFLAGS) -lm

clean:
	$(RM) *.o wsprd wsprsim
