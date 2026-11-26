/*
 * trim.c
 *
 * Regression tests for trimming SOFA binaural impulse responses and for the
 * spatial query chain that follows. They cover both Data.Delay layouts
 * (I,R shared delays and M,R per-measurement delays), the preservation of
 * the absolute arrival time (original delay + trim displacement), order
 * independence, and diagnostic errors that leave the original data usable.
 */

#include "../hrtf/mysofa.h"
#include "../hrtf/tools.h"
#include "tests.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI (3.14159265358979323846)
#endif

static char *dupStr(const char *s) {
  char *r = malloc(strlen(s) + 1);
  CU_ASSERT_FATAL(r != NULL);
  strcpy(r, s);
  return r;
}

static struct MYSOFA_ATTRIBUTE *mkAttr(const char *name, const char *value) {
  struct MYSOFA_ATTRIBUTE *a = calloc(1, sizeof(*a));
  CU_ASSERT_FATAL(a != NULL);
  a->name = dupStr(name);
  a->value = dupStr(value);
  return a;
}

static void freeAttr(struct MYSOFA_ATTRIBUTE *a) {
  while (a) {
    struct MYSOFA_ATTRIBUTE *n = a->next;
    free(a->name);
    free(a->value);
    free(a);
    a = n;
  }
}

/* synthetic HRTF: M points on a unit circle, R receivers, N samples.
 * Filter m has lead[m] leading zero samples. delayLayout 0 => I,R, 1 => M,R. */
static struct MYSOFA_HRTF *mkHrtf(int M, int N, int R, const int *lead,
                                  int delayLayout) {
  struct MYSOFA_HRTF *h = calloc(1, sizeof(*h));
  CU_ASSERT_FATAL(h != NULL);
  h->I = 1;
  h->C = 3;
  h->R = R;
  h->E = 1;
  h->N = N;
  h->M = M;

  h->DataSamplingRate.elements = 1;
  h->DataSamplingRate.values = calloc(1, sizeof(float));
  h->DataSamplingRate.values[0] = 48000.f;

  h->SourcePosition.elements = M * 3;
  h->SourcePosition.values = calloc(h->SourcePosition.elements, sizeof(float));
  h->SourcePosition.attributes = mkAttr("Type", "cartesian");
  for (int m = 0; m < M; m++) {
    double ang = 2.0 * M_PI * m / M;
    h->SourcePosition.values[m * 3 + 0] = (float)cos(ang);
    h->SourcePosition.values[m * 3 + 1] = (float)sin(ang);
  }

  h->DataIR.elements = M * R * N;
  h->DataIR.values = calloc(h->DataIR.elements, sizeof(float));
  for (int m = 0; m < M; m++)
    for (int r = 0; r < R; r++) {
      float *ir = h->DataIR.values + (m * R + r) * N;
      for (int k = lead[m]; k < N; k++)
        ir[k] = 1.f + 0.01f * r + 0.0001f * (k - lead[m]);
    }

  if (delayLayout == 0) {
    h->DataDelay.elements = R;
    h->DataDelay.values = calloc(R, sizeof(float));
    for (int r = 0; r < R; r++)
      h->DataDelay.values[r] = 0.001f * (r + 1);
    h->DataDelay.attributes = mkAttr("DIMENSION_LIST", "I,R");
  } else {
    h->DataDelay.elements = M * R;
    h->DataDelay.values = calloc(h->DataDelay.elements, sizeof(float));
    for (int m = 0; m < M; m++)
      for (int r = 0; r < R; r++)
        h->DataDelay.values[m * R + r] = 0.0002f * (m + 1) + 0.0001f * r;
    h->DataDelay.attributes = mkAttr("DIMENSION_LIST", "M,R");
  }
  return h;
}

static void freeHrtf(struct MYSOFA_HRTF *h) {
  if (!h)
    return;
  freeAttr(h->SourcePosition.attributes);
  freeAttr(h->DataDelay.attributes);
  free(h->SourcePosition.values);
  free(h->DataIR.values);
  free(h->DataDelay.values);
  free(h->DataSamplingRate.values);
  free(h);
}

static void trimArrival(int delayLayout, const char *name) {
  const int M = 8, N = 64, R = 2;
  int lead[M];
  for (int m = 0; m < M; m++)
    lead[m] = 2 + 3 * m; /* forces trimming */
  struct MYSOFA_HRTF *h = mkHrtf(M, N, R, lead, delayLayout);
  float fs = h->DataSamplingRate.values[0];

  float *oldIR = malloc(h->DataIR.elements * sizeof(float));
  CU_ASSERT_FATAL(oldIR != NULL);
  memcpy(oldIR, h->DataIR.values, h->DataIR.elements * sizeof(float));
  float *oldDelay = malloc(h->DataDelay.elements * sizeof(float));
  CU_ASSERT_FATAL(oldDelay != NULL);
  memcpy(oldDelay, h->DataDelay.values, h->DataDelay.elements * sizeof(float));

  int expectedLen = 0;
  for (int m = 0; m < M; m++)
    if (N - lead[m] > expectedLen)
      expectedLen = N - lead[m];

  int rc = mysofa_minphase(h, 0.01f);
  CU_ASSERT(rc == expectedLen);
  CU_ASSERT((int)h->N == expectedLen);
  CU_ASSERT((int)h->DataIR.elements == M * R * expectedLen);
  CU_ASSERT((int)h->DataDelay.elements == M * R);
  CU_ASSERT(verifyAttribute(h->DataDelay.attributes, "DIMENSION_LIST", "M,R"));

  for (int m = 0; m < M; m++) {
    int start = lead[m];
    if (start + expectedLen > N)
      start = N - expectedLen;
    for (int r = 0; r < R; r++) {
      float *newir = h->DataIR.values + (m * R + r) * expectedLen;
      float *previr = oldIR + (m * R + r) * N;
      for (int k = 0; k < expectedLen; k++)
        CU_ASSERT(newir[k] == previr[start + k]);

      float base = delayLayout == 0 ? oldDelay[r] : oldDelay[m * R + r];
      float expect = base + (float)start / fs;
      CU_ASSERT(fequals(h->DataDelay.values[m * R + r], expect));
    }
  }

  free(oldIR);
  free(oldDelay);
  freeHrtf(h);
}

void test_trim_shared_delay() { trimArrival(0, "I,R"); }

void test_trim_permeasurement_delay() { trimArrival(1, "M,R"); }

void test_trim_nochange() {
  const int M = 6, N = 32, R = 2;
  int lead[M];
  for (int m = 0; m < M; m++)
    lead[m] = 0; /* nothing to trim */
  struct MYSOFA_HRTF *h = mkHrtf(M, N, R, lead, 0);
  float *oldIR = malloc(h->DataIR.elements * sizeof(float));
  CU_ASSERT_FATAL(oldIR != NULL);
  memcpy(oldIR, h->DataIR.values, h->DataIR.elements * sizeof(float));
  float d0 = h->DataDelay.values[0], d1 = h->DataDelay.values[1];

  int rc = mysofa_minphase(h, 0.01f);
  CU_ASSERT(rc == N);
  CU_ASSERT((int)h->N == N);
  CU_ASSERT((int)h->DataDelay.elements == R);
  CU_ASSERT(verifyAttribute(h->DataDelay.attributes, "DIMENSION_LIST", "I,R"));
  int same = 1;
  for (unsigned i = 0; i < h->DataIR.elements; i++)
    if (h->DataIR.values[i] != oldIR[i])
      same = 0;
  CU_ASSERT(same);
  CU_ASSERT(h->DataDelay.values[0] == d0);
  CU_ASSERT(h->DataDelay.values[1] == d1);

  free(oldIR);
  freeHrtf(h);
}

void test_trim_failures_keep_data() {
  const int M = 5, N = 20, R = 2;
  int lead[M];
  for (int m = 0; m < M; m++)
    lead[m] = m + 1;
  struct MYSOFA_HRTF *h = mkHrtf(M, N, R, lead, 1);

  unsigned saveIR = h->DataIR.elements;
  float *saveIRptr = h->DataIR.values;
  unsigned saveDelay = h->DataDelay.elements;
  float *saveDptr = h->DataDelay.values;
  unsigned saveN = h->N;

  h->DataIR.elements = saveIR - 1;
  CU_ASSERT(mysofa_minphase(h, 0.01f) == MYSOFA_INVALID_DIMENSIONS);
  CU_ASSERT(h->DataIR.elements == saveIR - 1);
  CU_ASSERT(h->DataIR.values == saveIRptr);
  CU_ASSERT(h->DataDelay.elements == saveDelay);
  CU_ASSERT(h->DataDelay.values == saveDptr);
  CU_ASSERT(h->N == saveN);

  h->DataIR.elements = saveIR;
  h->DataDelay.values = NULL;
  CU_ASSERT(mysofa_minphase(h, 0.01f) == MYSOFA_INVALID_DIMENSIONS);
  h->DataDelay.values = saveDptr;

  h->DataDelay.elements = R + 1; /* neither R nor M*R */
  CU_ASSERT(mysofa_minphase(h, 0.01f) == MYSOFA_INVALID_DIMENSIONS);
  h->DataDelay.elements = saveDelay;

  /* original data still serves the query chain */
  struct MYSOFA_LOOKUP *lk = mysofa_lookup_init(h);
  CU_ASSERT_FATAL(lk != NULL);
  struct MYSOFA_NEIGHBORHOOD *nb = mysofa_neighborhood_init(h, lk);
  float *fir = calloc(h->N * h->R, sizeof(float));
  CU_ASSERT_FATAL(fir != NULL);
  float delays[2];
  float c[3];
  memcpy(c, h->SourcePosition.values, sizeof(c));
  int near = mysofa_lookup(lk, c);
  CU_ASSERT(mysofa_interpolate(h, c, near, mysofa_neighborhood(nb, near), fir,
                               delays) != NULL);
  CU_ASSERT(fequals(delays[0], h->DataDelay.values[near * R]));

  /* interpolate reports diagnostic errors instead of crashing */
  CU_ASSERT(mysofa_interpolate(h, c, M + 10, mysofa_neighborhood(nb, near),
                               fir, delays) == NULL);
  CU_ASSERT(mysofa_interpolate(NULL, c, 0, mysofa_neighborhood(nb, near), fir,
                               delays) == NULL);

  free(fir);
  mysofa_neighborhood_free(nb);
  mysofa_lookup_free(lk);
  freeHrtf(h);
}

void test_query_order_independence() {
  const int M = 12, N = 48, R = 2;
  int lead[M];
  for (int m = 0; m < M; m++)
    lead[m] = 4 + (m % 7); /* forces trimming */
  struct MYSOFA_HRTF *a = mkHrtf(M, N, R, lead, 1);

  /* second dataset with the measurements in reverse slot order */
  int perm[M];
  for (int m = 0; m < M; m++)
    perm[m] = M - 1 - m;
  struct MYSOFA_HRTF *b = mkHrtf(M, N, R, lead, 1);
  for (int m = 0; m < M; m++) {
    memcpy(b->SourcePosition.values + m * 3,
           a->SourcePosition.values + perm[m] * 3, sizeof(float) * 3);
    for (int r = 0; r < R; r++) {
      memcpy(b->DataIR.values + (m * R + r) * N,
             a->DataIR.values + (perm[m] * R + r) * N,
             sizeof(float) * N);
      memcpy(b->DataDelay.values + m * R,
             a->DataDelay.values + perm[m] * R, sizeof(float) * R);
    }
  }

  CU_ASSERT(mysofa_minphase(a, 0.01f) > 0);
  CU_ASSERT(mysofa_minphase(b, 0.01f) == (int)a->N);

  struct MYSOFA_LOOKUP *la = mysofa_lookup_init(a);
  struct MYSOFA_LOOKUP *lb = mysofa_lookup_init(b);
  CU_ASSERT_FATAL(la && lb);
  struct MYSOFA_NEIGHBORHOOD *na = mysofa_neighborhood_init(a, la);
  struct MYSOFA_NEIGHBORHOOD *nb = mysofa_neighborhood_init(b, lb);
  float *fa = calloc(a->N * a->R, sizeof(float));
  float *fb = calloc(b->N * b->R, sizeof(float));
  CU_ASSERT_FATAL(fa && fb);
  float da[2], db[2];

  unsigned seed = 11;
  for (int t = 0; t < 200; t++) {
    seed = seed * 1103515245u + 12345u;
    float ang = 2.f * (float)M_PI * ((seed >> 8) & 0xffff) / 65536.f;
    float rad = 0.2f + 0.8f * (((seed >> 1) & 0xffff) / 65536.f);
    float ca[3] = {rad * cosf(ang), rad * sinf(ang), 0.f};
    float cb[3] = {ca[0], ca[1], ca[2]};
    int ia = mysofa_lookup(la, ca);
    int ib = mysofa_lookup(lb, cb);
    mysofa_interpolate(a, ca, ia, mysofa_neighborhood(na, ia), fa, da);
    mysofa_interpolate(b, cb, ib, mysofa_neighborhood(nb, ib), fb, db);
    CU_ASSERT(perm[ib] == ia);
    for (unsigned k = 0; k < a->N * a->R; k++)
      CU_ASSERT(fequals(fa[k], fb[k]));
    CU_ASSERT(fequals(da[0], db[0]));
    CU_ASSERT(fequals(da[1], db[1]));
  }

  free(fa);
  free(fb);
  mysofa_neighborhood_free(na);
  mysofa_neighborhood_free(nb);
  mysofa_lookup_free(la);
  mysofa_lookup_free(lb);
  freeHrtf(a);
  freeHrtf(b);
}
