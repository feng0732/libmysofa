/* Verify: (1) interpolation is a convex combination (no overshoot over
   stored peak); (2) compute exact safe gain from measured G for a target
   short headroom. Path via argv. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "mysofa.h"

int main(int argc, char **argv) {
  if (argc < 2)
    return 1;
  int err = 0, flen = 0;
  struct MYSOFA_HRTF *h0 = mysofa_load(argv[1], &err);
  if (!h0) {
    printf("load fail %d\n", err);
    return 2;
  }
  float rate = h0->DataSamplingRate.values[0];
  mysofa_free(h0);
  struct MYSOFA_EASY *easy = mysofa_open(argv[1], rate, &flen, &err);
  if (!easy) {
    printf("open fail %d\n", err);
    return 2;
  }
  unsigned N = easy->hrtf->N, M = easy->hrtf->M;

  /* stored global peak G (post-open, i.e. after resample + loudness) */
  double G = 0;
  for (unsigned i = 0; i < easy->hrtf->DataIR.elements; i++)
    if (fabs(easy->hrtf->DataIR.values[i]) > G)
      G = fabs(easy->hrtf->DataIR.values[i]);

  /* dense random-direction sweep; compare queried peak against G */
  float *fl = calloc(N, sizeof(float));
  float *fr = calloc(N, sizeof(float));
  double Q = 0;
  unsigned long qn = 0;
  unsigned seed = 12345;
  for (unsigned long t = 0; t < 200000; t++) {
    seed = seed * 1103515245u + 12345u;
    float az = ((seed >> 8) % 36000u) / 100.0f - 180.0f;
    seed = seed * 1103515245u + 12345u;
    float el = ((seed >> 8) % 17000u) / 100.0f - 85.0f;
    float sph[3] = {az, el, 1.0f};
    mysofa_s2c(sph);
    float dlf, drf;
    mysofa_getfilter_float(easy, sph[0], sph[1], sph[2], fl, fr, &dlf, &drf);
    for (unsigned n = 0; n < N; n++) {
      if (fabs(fl[n]) > Q) Q = fabs(fl[n]);
      if (fabs(fr[n]) > Q) Q = fabs(fr[n]);
    }
    qn++;
  }
  printf("stored post-open peak G=%.8f; random query peak Q=%.8f over %lu pts\n",
         G, Q, qn);
  printf("Q/G=%.8f (must be <= 1 if interpolation is convex)\n", Q / G);

  /* exact uniform safe gain for 16-bit full scale and for -1 dB headroom */
  printf("uniform gain for full-scale fit : g=%.8f (20log10=%.4f dBFS)\n",
         1.0 / G, 20 * log10(1.0 / G));
  double target = pow(10.0, -1.0 / 20.0); /* -1 dB */
  printf("uniform gain leaving 1 dB margin: g=%.8f\n", target / G);

  free(fl);
  free(fr);
  mysofa_close(easy);
  return 0;
}
