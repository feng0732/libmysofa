/*
 * shared.c (tests)
 *
 * Tests for the shared query sessions:
 *  - clients using the same data source and output sampling rate reuse one
 *    processing result (detected via the private session pointer),
 *  - binaural outputs of different clients stay identical to a plain
 *    mysofa_open() handle, so each client keeps its own playback time scale,
 *  - querying or closing one client does not affect the others,
 *  - after the last client is closed the shared resources are released,
 *  - different output sampling rates are isolated from each other,
 *  - the existing open/query API keeps working unchanged.
 */

#include "../hrtf/mysofa.h"
#include "tests.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SHARED_FILE "tests/tester.sofa"
#define SHARED_OTHER_FILE "tests/MIT_KEMAR_normal_pinna.sofa"

/* Coordinates used for the binaural queries below (cartesian, ~unit). */
#define QUERY_X 0.5f
#define QUERY_Y 0.5f
#define QUERY_Z 0.70710678f

static void queryFloat(struct MYSOFA_EASY *easy, float *left, float *right,
                       float *delayLeft, float *delayRight) {
  mysofa_getfilter_float(easy, QUERY_X, QUERY_Y, QUERY_Z, left, right,
                         delayLeft, delayRight);
}

/* Compare the binaural output of two handles with the same filter length. */
static void assert_same_output(struct MYSOFA_EASY *a, struct MYSOFA_EASY *b) {
  int n = (int)a->hrtf->N;
  float *leftA = malloc(sizeof(float) * n);
  float *rightA = malloc(sizeof(float) * n);
  float *leftB = malloc(sizeof(float) * n);
  float *rightB = malloc(sizeof(float) * n);
  float dlA, drA, dlB, drB;
  int i;

  CU_ASSERT_PTR_NOT_NULL_FATAL(leftA);
  CU_ASSERT_PTR_NOT_NULL_FATAL(rightA);
  CU_ASSERT_PTR_NOT_NULL_FATAL(leftB);
  CU_ASSERT_PTR_NOT_NULL_FATAL(rightB);

  queryFloat(a, leftA, rightA, &dlA, &drA);
  queryFloat(b, leftB, rightB, &dlB, &drB);

  CU_ASSERT_DOUBLE_EQUAL((double)dlA, (double)dlB, 1e-6);
  CU_ASSERT_DOUBLE_EQUAL((double)drA, (double)drB, 1e-6);
  for (i = 0; i < n; i++) {
    CU_ASSERT_DOUBLE_EQUAL((double)leftA[i], (double)leftB[i], 1e-6);
    CU_ASSERT_DOUBLE_EQUAL((double)rightA[i], (double)rightB[i], 1e-6);
  }

  free(leftA);
  free(rightA);
  free(leftB);
  free(rightB);
}

void test_shared_reuse() {
  struct MYSOFA_EASY *a, *b, *c;
  int err = 0;
  int filterlength = 0;
  float *left, *right;
  float dl, dr;

  a = mysofa_open_shared(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(a);
  CU_ASSERT_EQUAL(err, MYSOFA_OK);
  CU_ASSERT_PTR_NOT_NULL_FATAL(a->shared);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 1);

  b = mysofa_open_shared(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(b);
  CU_ASSERT_EQUAL(err, MYSOFA_OK);
  /* the second client reuses the very same processing result */
  CU_ASSERT_PTR_EQUAL(a->shared, b->shared);
  CU_ASSERT_PTR_EQUAL(a->hrtf, b->hrtf);
  CU_ASSERT_PTR_EQUAL(a->lookup, b->lookup);
  CU_ASSERT_PTR_EQUAL(a->neighborhood, b->neighborhood);
  /* but owns its own scratch buffer */
  CU_ASSERT_PTR_NOT_EQUAL(a->fir, b->fir);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 1);

  c = mysofa_open_shared(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(c);
  CU_ASSERT_PTR_EQUAL(a->shared, c->shared);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 1);

  /* the shared handle produces the same binaural output as a plain handle */
  {
    struct MYSOFA_EASY *plain =
        mysofa_open(SHARED_FILE, 48000., &filterlength, &err);
    CU_ASSERT_PTR_NOT_NULL_FATAL(plain);
    CU_ASSERT_PTR_NULL(plain->shared);
    assert_same_output(a, plain);
    mysofa_close(plain);
  }

  mysofa_close(c);
  mysofa_close(b);
  /* closing intermediate clients must not release the shared result */
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 1);

  left = malloc(sizeof(float) * a->hrtf->N);
  right = malloc(sizeof(float) * a->hrtf->N);
  CU_ASSERT_PTR_NOT_NULL_FATAL(left);
  CU_ASSERT_PTR_NOT_NULL_FATAL(right);
  queryFloat(a, left, right, &dl, &dr);
  CU_ASSERT(isfinite(dl));
  CU_ASSERT(isfinite(dr));
  free(left);
  free(right);

  mysofa_close(a);
  /* last client closed: shared resources released */
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 0);
}

void test_shared_isolation() {
  struct MYSOFA_EASY *a, *b;
  int err = 0;
  int filterlength = 0;

  a = mysofa_open_shared(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(a);

  /* a different output sampling rate must not share the result */
  b = mysofa_open_shared(SHARED_FILE, 44100., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(b);
  CU_ASSERT_PTR_NOT_EQUAL(a->shared, b->shared);
  CU_ASSERT_PTR_NOT_EQUAL(a->hrtf, b->hrtf);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 2);
  /* each result keeps its own time scale */
  CU_ASSERT_DOUBLE_EQUAL((double)a->hrtf->DataSamplingRate.values[0], 48000.,
                         1e-6);
  CU_ASSERT_DOUBLE_EQUAL((double)b->hrtf->DataSamplingRate.values[0], 44100.,
                         1e-6);

  mysofa_close(a);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 1);
  mysofa_close(b);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 0);
}

void test_shared_different_source() {
  struct MYSOFA_EASY *a, *b;
  int err = 0;
  int filterlength = 0;

  a = mysofa_open_shared(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(a);
  b = mysofa_open_shared(SHARED_OTHER_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(b);

  /* different data sources stay isolated, even at the same sampling rate */
  CU_ASSERT_PTR_NOT_EQUAL(a->shared, b->shared);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 2);

  mysofa_close(a);
  mysofa_close(b);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 0);
}

void test_shared_independent_queries() {
  struct MYSOFA_EASY *a, *b;
  int err = 0;
  int filterlength = 0;
  int n;
  float *leftA, *rightA, *leftB, *rightB;
  float dlA, drA, dlB, drB;
  int i;

  a = mysofa_open_shared(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(a);
  b = mysofa_open_shared(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(b);

  n = (int)a->hrtf->N;
  leftA = malloc(sizeof(float) * n);
  rightA = malloc(sizeof(float) * n);
  leftB = malloc(sizeof(float) * n);
  rightB = malloc(sizeof(float) * n);
  CU_ASSERT_PTR_NOT_NULL_FATAL(leftA);
  CU_ASSERT_PTR_NOT_NULL_FATAL(rightA);
  CU_ASSERT_PTR_NOT_NULL_FATAL(leftB);
  CU_ASSERT_PTR_NOT_NULL_FATAL(rightB);

  /* interleaved queries with different coordinates must not disturb each
   * other: client b's result is identical to a fresh query */
  queryFloat(a, leftA, rightA, &dlA, &drA);

  mysofa_getfilter_float(b, -0.5f, 0.5f, 0.70710678f, leftB, rightB, &dlB,
                         &drB);
  queryFloat(a, leftA, rightA, &dlA, &drA);
  mysofa_getfilter_float(b, 0.0f, 1.0f, 0.0f, leftB, rightB, &dlB, &drB);

  {
    float *leftRef = malloc(sizeof(float) * n);
    float *rightRef = malloc(sizeof(float) * n);
    float dlRef, drRef;
    CU_ASSERT_PTR_NOT_NULL_FATAL(leftRef);
    CU_ASSERT_PTR_NOT_NULL_FATAL(rightRef);
    queryFloat(a, leftRef, rightRef, &dlRef, &drRef);
    CU_ASSERT_DOUBLE_EQUAL((double)dlA, (double)dlRef, 1e-6);
    CU_ASSERT_DOUBLE_EQUAL((double)drA, (double)drRef, 1e-6);
    for (i = 0; i < n; i++) {
      CU_ASSERT_DOUBLE_EQUAL((double)leftA[i], (double)leftRef[i], 1e-6);
      CU_ASSERT_DOUBLE_EQUAL((double)rightA[i], (double)rightRef[i], 1e-6);
    }
    free(leftRef);
    free(rightRef);
  }

  free(leftA);
  free(rightA);
  free(leftB);
  free(rightB);
  mysofa_close(a);
  mysofa_close(b);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 0);
}

void test_shared_data_reuse() {
  FILE *file;
  long size;
  char *buffer;
  struct MYSOFA_EASY *a, *b;
  int err = 0;
  int filterlength = 0;

  file = fopen(SHARED_FILE, "rb");
  CU_ASSERT_PTR_NOT_NULL_FATAL(file);
  fseek(file, 0, SEEK_END);
  size = ftell(file);
  fseek(file, 0, SEEK_SET);
  buffer = malloc((size_t)size);
  CU_ASSERT_PTR_NOT_NULL_FATAL(buffer);
  CU_ASSERT_EQUAL(fread(buffer, 1, (size_t)size, file), (size_t)size);
  fclose(file);

  a = mysofa_open_data_shared(buffer, size, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(a);
  b = mysofa_open_data_shared(buffer, size, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(b);

  /* same buffer address and size share the processing result */
  CU_ASSERT_PTR_EQUAL(a->shared, b->shared);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 1);

  mysofa_close(a);
  mysofa_close(b);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 0);
  free(buffer);
}

void test_shared_compat() {
  struct MYSOFA_EASY *easy;
  int err = 0;
  int filterlength = 0;

  /* the existing API keeps working as before */
  easy = mysofa_open(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(easy);
  CU_ASSERT_EQUAL(err, MYSOFA_OK);
  CU_ASSERT_PTR_NULL(easy->shared);
  CU_ASSERT(filterlength > 0);
  mysofa_close(easy);

  /* shared handles are closed with the normal mysofa_close() */
  easy = mysofa_open_shared(SHARED_FILE, 48000., &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(easy);
  CU_ASSERT_PTR_NOT_NULL(easy->shared);
  mysofa_close(easy);
  CU_ASSERT_EQUAL(mysofa_shared_sessions(), 0);
}
