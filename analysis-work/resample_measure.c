/* Resampling peak drift + loudness factor internals. Path via argv. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "mysofa.h"

static double peak_of(struct MYSOFA_HRTF *h) {
  double p = 0;
  for (unsigned i = 0; i < h->DataIR.elements; i++)
    if (fabs(h->DataIR.values[i]) > p)
      p = fabs(h->DataIR.values[i]);
  return p;
}

int main(int argc, char **argv) {
  if (argc < 2)
    return 1;
  int err = 0;
  float rates[] = {8000.f, 16000.f, 24000.f, 32000.f, 44100.f, 48000.f,
                   96000.f};
  for (unsigned k = 0; k < sizeof(rates) / sizeof(rates[0]); k++) {
    struct MYSOFA_HRTF *h = mysofa_load(argv[1], &err);
    if (!h) {
      printf("load fail %d\n", err);
      return 2;
    }
    double p0 = peak_of(h);
    err = mysofa_resample(h, rates[k]);
    double p1 = err ? 0.0 : peak_of(h);
    printf("target %6.0f Hz: err=%d newN=%u peak %.8f->%.8f "
           "ratio=%.6f shortMax=%.1f\n",
           rates[k], err, h->N, p0, p1, p1 / p0, p1 * 32767.0);
    mysofa_free(h);
  }

  /* loudness factor on a fresh load at native rate */
  struct MYSOFA_HRTF *h = mysofa_load(argv[1], &err);
  double p0 = peak_of(h);
  float factor = mysofa_loudness(h);
  double p1 = peak_of(h);
  printf("\nloudness factor=%.8f  peak %.8f->%.8f (post-norm shortMax=%.1f)\n",
         factor, p0, p1, p1 * 32767.0);
  mysofa_free(h);
  return 0;
}
