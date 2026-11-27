/* Demonstrate actual short wrap at a stored grid point. Path via argv. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "mysofa.h"

int main(int argc, char **argv) {
  if (argc < 2)
    return 1;
  int err = 0, flen = 0;
  float rate = argc > 2 ? (float)atof(argv[2]) : 44100.f;
  struct MYSOFA_EASY *easy = mysofa_open(argv[1], rate, &flen, &err);
  if (!easy) {
    printf("open fail %d\n", err);
    return 2;
  }
  unsigned N = easy->hrtf->N, M = easy->hrtf->M;

  /* find stored measurement with the largest coefficient */
  double g = 0;
  unsigned worst_m = 0, worst_n = 0, worst_r = 0;
  for (unsigned m = 0; m < M; m++)
    for (unsigned r = 0; r < easy->hrtf->R; r++)
      for (unsigned n = 0; n < N; n++) {
        float v = easy->hrtf->DataIR.values[(m * easy->hrtf->R + r) * N + n];
        if (fabs(v) > g) {
          g = fabs(v);
          worst_m = m;
          worst_n = n;
          worst_r = r;
        }
      }
  printf("global stored peak G=%.8f at m=%u r=%u n=%u, ideal int=%.1f\n", g,
         worst_m, worst_r, worst_n, g * 32767.0);

  float x = easy->hrtf->SourcePosition.values[worst_m * 3];
  float y = easy->hrtf->SourcePosition.values[worst_m * 3 + 1];
  float z = easy->hrtf->SourcePosition.values[worst_m * 3 + 2];

  short *sl = calloc(N, sizeof(short));
  short *sright = calloc(N, sizeof(short));
  float *fl = calloc(N, sizeof(float));
  float *fright = calloc(N, sizeof(float));
  int dl, dr;
  float dlf, drf;
  mysofa_getfilter_short(easy, x, y, z, sl, sright, &dl, &dr);
  mysofa_getfilter_float_nointerp(easy, x, y, z, fl, fright, &dlf, &drf);

  short *s = worst_r == 0 ? sl : sright;
  float *f = worst_r == 0 ? fl : fright;
  long ideal = lroundf(f[worst_n] * 32767.0f);
  long clamped = ideal > 32767 ? 32767 : ideal < -32768 ? -32768 : ideal;
  printf("at peak sample: float=%.8f library short=%d ideal rounded=%ld "
         "clamped=%ld\n",
         f[worst_n], (int)s[worst_n], ideal, clamped);

  int wrap_samples = 0;
  for (unsigned n = 0; n < N; n++)
    for (unsigned r = 0; r < 2; r++) {
      float v = (r == 0 ? fl[n] : fright[n]);
      long t = lroundf(v * 32767.0f);
      if (t > 32767 || t < -32768)
        wrap_samples++;
    }
  printf("out-of-short-range samples in this filter pair: %d / %u\n",
         wrap_samples, 2 * N);

  free(sl);
  free(sright);
  free(fl);
  free(fright);
  mysofa_close(easy);
  return 0;
}
