/*
 * Numeric measurement of the amplitude envelope through the libmysofa
 * preprocessing + spatial query pipeline. SOFA path is passed as argv[1].
 * Built against the in-tree library; does not modify any source.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "mysofa.h"

static float g_native_sr;

static void measure(const char *path, int norm) {
  int err = 0, flen = 0;
  struct MYSOFA_EASY *easy;

  if (norm)
    easy = mysofa_open(path, g_native_sr, &flen, &err);
  else
    easy = mysofa_open_no_norm(path, g_native_sr, &flen, &err);
  if (!easy) {
    printf("  open failed err=%d\n", err);
    return;
  }

  unsigned N = easy->hrtf->N, R = easy->hrtf->R, M = easy->hrtf->M;
  float *ir = easy->hrtf->DataIR.values;
  double peak = 0.0, sum2 = 0.0;
  unsigned peak_idx = 0, peak_m = 0, peak_r = 0;
  for (unsigned m = 0; m < M; m++)
    for (unsigned r = 0; r < R; r++)
      for (unsigned n = 0; n < N; n++) {
        float v = ir[(m * R + r) * N + n];
        double a = fabs(v);
        sum2 += (double)v * v;
        if (a > peak) {
          peak = a;
          peak_idx = n;
          peak_m = m;
          peak_r = r;
        }
      }
  printf("  M=%u N=%u R=%u filters=%u totalSamples=%u\n", M, N, R, M * R,
         M * R * N);
  printf("  storedIR: peak|h|=%.8f (m=%u,r=%u,n=%u)  max*32767=%.4f\n",
         peak, peak_m, peak_r, peak_idx, peak * 32767.0);
  printf("  storedIR: globalRMS=%.8f  frontal-loudness window size=%u\n",
         sqrt(sum2 / (double)(M * R * N)), 2 * N);

  /* energy per stored filter pair, and per-channel max peak across M */
  double pairEnergyMax = 0, pairEnergyMin = 1e300;
  float chanPeak[2] = {0, 0};
  for (unsigned m = 0; m < M; m++) {
    double e = 0;
    for (unsigned r = 0; r < R; r++) {
      float cp = 0;
      for (unsigned n = 0; n < N; n++) {
        float v = ir[(m * R + r) * N + n];
        e += (double)v * v;
        if (fabs(v) > cp)
          cp = fabs(v);
      }
      if (cp > chanPeak[r])
        chanPeak[r] = cp;
    }
    if (e > pairEnergyMax)
      pairEnergyMax = e;
    if (e < pairEnergyMin)
      pairEnergyMin = e;
  }
  printf("  storedIR: per-pair energy min=%.6f max=%.6f ratio=%.4f dB\n",
         pairEnergyMin, pairEnergyMax,
         10 * log10(pairEnergyMax / pairEnergyMin));
  printf("  storedIR: per-channel peak L=%.8f R=%.8f\n", chanPeak[0],
         chanPeak[1]);

  /* query sweep over directions, incl. interpolated points */
  float *fl = malloc(N * sizeof(float));
  float *fr = malloc(N * sizeof(float));
  short *sl = malloc(N * sizeof(short));
  short *sr = malloc(N * sizeof(short));
  int dl, dr;
  double qpeak = 0;
  double over1 = 0;       /* any |coeff| > 1 */
  short shortMin = 0, shortMax = 0;
  int shortWrap = 0;
  unsigned qcount = 0, overcount = 0;
  for (int az = -180; az <= 180; az += 5)
    for (int el = -85; el <= 85; el += 5) {
      float sph[3] = {(float)az, (float)el, 1.0f};
      mysofa_s2c(sph);
      mysofa_getfilter_short(easy, sph[0], sph[1], sph[2], sl, sr, &dl, &dr);
      for (unsigned n = 0; n < N; n++) {
        if (sl[n] < shortMin) shortMin = sl[n];
        if (sl[n] > shortMax) shortMax = sl[n];
        if (sr[n] < shortMin) shortMin = sr[n];
        if (sr[n] > shortMax) shortMax = sr[n];
      }
      /* float query to see pre-cast values */
      float dLf, dRf;
      mysofa_getfilter_float(easy, sph[0], sph[1], sph[2], fl, fr, &dLf,
                             &dRf);
      float pk = 0;
      for (unsigned n = 0; n < N; n++) {
        if (fabs(fl[n]) > pk)
          pk = fabs(fl[n]);
        if (fabs(fr[n]) > pk)
          pk = fabs(fr[n]);
      }
      if (pk > qpeak)
        qpeak = pk;
      if (pk > 1.0f) {
        over1 = pk;
        overcount++;
        /* detect wrap: short output sign/magnitude inconsistent with clamp */
        for (unsigned n = 0; n < N && !shortWrap; n++) {
          long idealL = lroundf(fl[n] * 32767.0f);
          long idealR = lroundf(fr[n] * 32767.0f);
          if ((idealL > 32767 || idealL < -32768 ||
               idealR > 32767 || idealR < -32768))
            shortWrap = 1;
        }
      }
      qcount++;
    }
  printf("  query sweep: %d points, peak|h_query|=%.8f -> *32767=%.4f\n",
         qcount, qpeak, qpeak * 32767.0);
  printf("  query sweep: points with any |coeff|>1: %u (worst %.8f)\n",
         overcount, over1);
  printf("  query sweep: observed short range [%d,%d], out-of-range cast hit=%d\n",
         (int)shortMin, (int)shortMax, shortWrap);

  /* no-interp queries on the stored grid: peak must equal stored peak */
  double qpkNi = 0;
  for (unsigned m = 0; m < M; m++) {
    float x = easy->hrtf->SourcePosition.values[m * 3];
    float y = easy->hrtf->SourcePosition.values[m * 3 + 1];
    float z = easy->hrtf->SourcePosition.values[m * 3 + 2];
    float dLf, dRf;
    mysofa_getfilter_float_nointerp(easy, x, y, z, fl, fr, &dLf, &dRf);
    for (unsigned n = 0; n < N; n++) {
      if (fabs(fl[n]) > qpkNi)
        qpkNi = fabs(fl[n]);
      if (fabs(fr[n]) > qpkNi)
        qpkNi = fabs(fr[n]);
    }
  }
  printf("  no-interp grid queries: peak=%.8f\n", qpkNi);

  free(fl);
  free(fr);
  free(sl);
  free(sr);
  mysofa_close(easy);
}

/* demonstrate C short cast wrap for out-of-range floats */
static void cast_demo(void) {
  float vals[] = {1.0f, 1.0001f, 1.5f, 2.0f, -1.0001f, -1.5f};
  printf("  (short)(x*32767):\n");
  for (unsigned i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
    short s = (short)(vals[i] * 32767.0f);
    printf("   x=%8.4f -> %d\n", vals[i], (int)s);
  }
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: %s file.sofa [native_sr]\n", argv[0]);
    return 1;
  }
  int err = 0;
  struct MYSOFA_HRTF *h = mysofa_load(argv[1], &err);
  if (!h) {
    fprintf(stderr, "mysofa_load failed: %d\n", err);
    return 2;
  }
  g_native_sr = h->DataSamplingRate.values[0];
  printf("file=%s native_sr=%.0f M=%u N=%u R=%u\n", argv[1], g_native_sr, h->M,
         h->N, h->R);
  /* raw peak before any processing */
  double pk = 0;
  for (unsigned i = 0; i < h->DataIR.elements; i++)
    if (fabs(h->DataIR.values[i]) > pk)
      pk = fabs(h->DataIR.values[i]);
  printf("raw file Data.IR peak|h|=%.8f -> *32767=%.4f\n", pk, pk * 32767.0);
  mysofa_free(h);

  printf("\n[norm ON  (mysofa_open)]\n");
  measure(argv[1], 1);
  printf("\n[norm OFF (mysofa_open_no_norm)]\n");
  measure(argv[1], 0);
  printf("\n[integer cast semantics]\n");
  cast_demo();
  return 0;
}
