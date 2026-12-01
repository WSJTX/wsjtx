/*
 This file is part of wsprd.
 
 File name: fano.c

 Description: Soft decision Fano sequential decoder for K=32 r=1/2 
 convolutional code.

 Copyright 1994, Phil Karn, KA9Q
 Minor modifications by Joe Taylor, K1JT
*/

#define	LL 1	                // Select Layland-Lushbaugh code
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "fano.h"

// Convolutional coding polynomials. All are rate 1/2, K=32
#ifdef	NASA_STANDARD
/* "NASA standard" code by Massey & Costello
 * Nonsystematic, quick look-in, dmin=11, dfree=23
 * used on Pioneer 10-12, Helios A,B
 */
#define	POLY1	0xbbef6bb7
#define	POLY2	0xbbef6bb5
#endif

#ifdef	MJ
/* Massey-Johannesson code
 * Nonsystematic, quick look-in, dmin=13, dfree>=23
 * Purported to be more computationally efficient than Massey-Costello
 */
#define	POLY1	0xb840a20f
#define POLY2	0xb840a20d
#endif

#ifdef	LL
/* Layland-Lushbaugh code
 * Nonsystematic, non-quick look-in, dmin=?, dfree=?
 */
#define	POLY1	0xf2d05351
#define	POLY2	0xe4613c47
#endif

/* Convolutionally encode a packet. The input data bytes are read
 * high bit first and the encoded packet is written into 'symbols',
 * one symbol per byte. The first symbol is generated from POLY1,
 * the second from POLY2.
 *
 * Storing only one symbol per byte uses more space, but it is faster
 * and easier than trying to pack them more compactly.
 */
int encode(
	   unsigned char *symbols,	// Output buffer, 2*nbytes*8
	   unsigned char *data,		// Input buffer, nbytes
	   unsigned int nbytes)		// Number of bytes in data
{
  unsigned long encstate;
  int sym;
  int i;

  encstate = 0;
  while(nbytes-- != 0) {
    for(i=7;i>=0;i--) {
      encstate = (encstate << 1) | ((*data >> i) & 1);
      ENCODE(sym,encstate);
      *symbols++ = sym >> 1;
      *symbols++ = sym & 1;
    }
    data++;
  }
  return 0;
}

/* A one bit contributes 32 consecutive two-bit outputs. The low pair is due
 * now; shifting by two advances the response by one trellis step. */
static inline uint64_t encoder_impulse(void)
{
  uint64_t impulse = 0;
  for (unsigned int tap = 0; tap < 32; ++tap) {
    unsigned int pair = (((POLY1 >> tap) & 1U) << 1) | ((POLY2 >> tap) & 1U);
    impulse |= (uint64_t)pair << (2 * tap);
  }
  return impulse;
}

/* Both generators have an odd low tap, so the one branch emits the
 * complement of the zero branch. Ties favor the one branch in either order. */
static inline void rank_complementary_metrics(struct fano_node *node, unsigned int pair)
{
  unsigned int other = pair ^ 3U;
  int a = node->metrics[pair];
  int b = node->metrics[other];
  node->prefer_one |= ((a <= b) << pair) | ((b <= a) << other);
  node->metrics[pair] = a > b ? a : b;
  node->metrics[other] = a > b ? b : a;
}

static inline void select_best_branch(struct fano_node *node, unsigned int zero_pair,
                                      uint64_t impulse)
{
  unsigned int bit = (node->prefer_one >> zero_pair) & 1U;
  unsigned int pair = zero_pair < 2 ? zero_pair : (zero_pair ^ 3U);
  node->encstate |= bit;
  node->response ^= bit ? impulse : 0;
  node->tm[0] = node->metrics[pair];
  node->tm[1] = node->metrics[pair ^ 3U];
}

/* Decode packet with the Fano algorithm.
 * Return 0 on success, -1 on timeout
 */
int fano_with_workspace(
	 unsigned int  *metric,	   // Final path metric (returned value)
	 unsigned int  *cycles,	   // Cycle count (returned value)
	 unsigned int  *maxnp,     // Progress before timeout (returned value)
	 unsigned char *data,	   // Decoded output data
	 unsigned char *symbols,   // Raw deinterleaved input symbols
	 unsigned int nbits,	   // Number of output bits
	 int mettab[2][256],	   // Metric table, [sent sym][rx symbol]
	 int delta,		   // Threshold adjust parameter
	 unsigned int maxcycles, struct fano_node *nodes)   // Decoding timeout in cycles per bit
{
  struct fano_node *np;	           // Current node
  struct fano_node *lastnode;	   // Last node
  struct fano_node *tail;		   // First node of tail
  int t;			   // Threshold
  const uint64_t impulse = encoder_impulse();
  int ngamma;
  unsigned int i;

  lastnode = &nodes[nbits-1];
  tail = &nodes[nbits-31];
  struct fano_node *highest = nodes;

/* Compute all possible branch metrics for each symbol pair
 * This is the only place we actually look at the raw input symbols
 */
  for(np=nodes;np <= lastnode;np++) {
    np->metrics[0] = mettab[0][symbols[0]] + mettab[0][symbols[1]];
    np->metrics[1] = mettab[0][symbols[0]] + mettab[1][symbols[1]];
    np->metrics[2] = mettab[1][symbols[0]] + mettab[0][symbols[1]];
    np->metrics[3] = mettab[1][symbols[0]] + mettab[1][symbols[1]];
    if (np < tail || np == nodes) {
      np->prefer_one = 0;
      rank_complementary_metrics(np, 0);
      rank_complementary_metrics(np, 1);
    }
    symbols += 2;
  }
  np = nodes;
  np->encstate = 0;

  np->response = 0;
  select_best_branch(np, 0, impulse);
  np->i = 0;	                                // Start with best branch
  maxcycles *= nbits;
  np->gamma = t = 0;

  // Start the Fano decoder
  for(i=1;i <= maxcycles;i++) {
    if (np > highest) highest = np;
#ifdef	debug
    printf("k=%ld, g=%ld, t=%d, m[%d]=%d, maxnp=%d, encstate=%lx\n",
	   np-nodes,np->gamma,t,np->i,np->tm[np->i],(unsigned int)(highest - nodes),(unsigned long)np->encstate);
#endif
// Look forward */
    ngamma = np->gamma + np->tm[np->i];
    if(ngamma >= t) {
      if (np->gamma < t + delta && ngamma >= t + delta) {
        t += delta;
        while (ngamma >= t + delta) t += delta;
      }
      np[1].gamma = ngamma;                     // Move forward
      np[1].encstate = np->encstate << 1;
      np[1].response = np->response >> 2;
      if( ++np == (lastnode+1) ) {
	break;	                                // Done!
      }

      unsigned int zero_pair = np->response & 3U;
      if (np >= tail) {
        np->tm[0] = np->metrics[zero_pair];
      } else {
        select_best_branch(np, zero_pair, impulse);
      }
      np->i = 0;	                        // Start with best branch
      continue;
    }
    // Threshold violated, can't go forward
    for(;;) {                                   // Look backward
      if(np == nodes || np[-1].gamma < t) {
	/* Can't back up either.
	 * Relax threshold and and look
	 * forward again to better branch.
	 */
	t -= delta;
	if(np->i != 0) {
	  np->i = 0;
	  np->encstate ^= 1;
	  np->response ^= impulse;
	}
	break;
      }
      // Back up
      if(--np < tail && np->i != 1) {
	np->i++;                          // Search next best branch
	np->encstate ^= 1;
	np->response ^= impulse;
	break;
      }                                   // else keep looking back
    }
  }
  *maxnp = (unsigned int)(highest - nodes);
  *metric =  np->gamma;	                  // Return the final path metric  

  // Copy decoded data to user's buffer
  nbits >>= 3;
  np = &nodes[7];
  while(nbits-- != 0) {
    *data++ = np->encstate;
    np += 8;
  }
  *cycles = i+1;

  if(i >= maxcycles) return -1;	          // Decoder timed out
  return 0;		                  // Successful completion
}

int fano(unsigned int *metric, unsigned int *cycles, unsigned int *maxnp,
         unsigned char *data, unsigned char *symbols, unsigned int nbits,
         int mettab[2][256], int delta, unsigned int maxcycles)
{
    struct fano_node *nodes=malloc((nbits+1)*sizeof *nodes);
    if (!nodes) return -2;
    int status=fano_with_workspace(metric,cycles,maxnp,data,symbols,nbits,mettab,delta,maxcycles,nodes);
    free(nodes);
    return status;
}
