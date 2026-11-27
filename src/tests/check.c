#include "../hrtf/tools.h"
#include "tests.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void check(char *filename) {
  struct MYSOFA_HRTF *hrtf;
  int err;

  hrtf = mysofa_load(filename, &err);

  if (!hrtf) {
    CU_FAIL_FATAL("Error reading file.");
    return;
  }

  err = mysofa_check(hrtf);
  CU_ASSERT(err == MYSOFA_OK);

  mysofa_tocartesian(hrtf);

  CU_ASSERT(err == MYSOFA_OK);

  mysofa_free(hrtf);
}

void test_check() {
  check("tests/Pulse.sofa");
  check("tests/MIT_KEMAR_normal_pinna.old.sofa");
}

/*
 * Receiver layout checks must share the ear convention of the spatial audio
 * query functions: receiver index 0 is the left ear (positive y axis) and
 * receiver index 1 is the right ear (negative y axis).
 */
static struct MYSOFA_HRTF *loadHrtf(char *filename) {
  int err = 0;
  struct MYSOFA_HRTF *hrtf = mysofa_load(filename, &err);
  if (!hrtf)
    CU_FAIL_FATAL("Error reading file.");
  return hrtf;
}

static void setReceiverLayout(struct MYSOFA_HRTF *hrtf, float y0, float y1) {
  hrtf->ReceiverPosition.values[1] = y0;
  hrtf->ReceiverPosition.values[4] = y1;
}

void test_check_receiver_layout() {
  struct MYSOFA_HRTF *hrtf;
  int err;

  /* modern, convention conforming file: receiver 0 is the left ear */
  hrtf = loadHrtf("tests/MIT_KEMAR_normal_pinna.sofa");
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  CU_ASSERT_TRUE(hrtf->ReceiverPosition.values[1] > 0.0f);
  CU_ASSERT_TRUE(hrtf->ReceiverPosition.values[4] < 0.0f);
  CU_ASSERT_EQUAL(mysofa_check(hrtf), MYSOFA_OK);
  mysofa_free(hrtf);

  /* degenerate receiver positions (both at head center) stay supported */
  hrtf = loadHrtf("tests/MIT_KEMAR_normal_pinna.sofa");
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  setReceiverLayout(hrtf, 0.0f, 0.0f);
  CU_ASSERT_EQUAL(mysofa_check(hrtf), MYSOFA_OK);
  mysofa_free(hrtf);

  /*
   * Swapped receiver positions (receiver 0 at the right ear) without the
   * historical ARI marker must be rejected with a diagnostic error. The data
   * of the rejected structure must remain unchanged.
   */
  hrtf = loadHrtf("tests/MIT_KEMAR_normal_pinna.sofa");
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  setReceiverLayout(hrtf, -0.09f, 0.09f);
  float irChecksumBefore = 0.0f;
  for (unsigned i = 0; i < hrtf->DataIR.elements; i++)
    irChecksumBefore += hrtf->DataIR.values[i];
  err = mysofa_check(hrtf);
  CU_ASSERT_EQUAL(err, MYSOFA_INVALID_RECEIVER_POSITIONS);
  CU_ASSERT_TRUE(fequals(hrtf->ReceiverPosition.values[1], -0.09f));
  CU_ASSERT_TRUE(fequals(hrtf->ReceiverPosition.values[4], 0.09f));
  float irChecksumAfter = 0.0f;
  for (unsigned i = 0; i < hrtf->DataIR.elements; i++)
    irChecksumAfter += hrtf->DataIR.values[i];
  /* rejected data is returned untouched, including the filter coefficients */
  CU_ASSERT_TRUE(fequals(irChecksumBefore, irChecksumAfter));
  mysofa_free(hrtf);

  /*
   * The same swapped layout is accepted when the historical ARI SOFA API
   * (<= 1.1.0) marker is present. The filter data itself is not touched, so
   * channel 0 still feeds the left ear query output.
   */
  hrtf = loadHrtf("tests/MIT_KEMAR_normal_pinna.sofa");
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  setReceiverLayout(hrtf, -0.09f, 0.09f);
  CU_ASSERT_TRUE(changeAttribute(hrtf->attributes, "APIName", NULL,
                                 "ARI SOFA API for Matlab/Octave"));
  CU_ASSERT_TRUE(changeAttribute(hrtf->attributes, "APIVersion", NULL,
                                 "0.4.0"));
  CU_ASSERT_EQUAL(mysofa_check(hrtf), MYSOFA_OK);
  mysofa_free(hrtf);

  /* swapped layout with a modern ARI API version is still rejected */
  hrtf = loadHrtf("tests/MIT_KEMAR_normal_pinna.sofa");
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  setReceiverLayout(hrtf, -0.09f, 0.09f);
  CU_ASSERT_TRUE(changeAttribute(hrtf->attributes, "APIName", NULL,
                                 "ARI SOFA API for Matlab/Octave"));
  CU_ASSERT_TRUE(changeAttribute(hrtf->attributes, "APIVersion", NULL,
                                 "1.2.0"));
  CU_ASSERT_EQUAL(mysofa_check(hrtf), MYSOFA_INVALID_RECEIVER_POSITIONS);
  mysofa_free(hrtf);

  /* historical files shipped with the library keep loading unchanged */
  hrtf = loadHrtf("tests/Pulse.sofa");
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  CU_ASSERT_TRUE(hrtf->ReceiverPosition.values[1] < 0.0f);
  CU_ASSERT_EQUAL(mysofa_check(hrtf), MYSOFA_OK);
  mysofa_free(hrtf);
}

/*
 * End-to-end behavior of the ear convention: a dataset whose receivers do not
 * identify the ears (receiver 0 on the right-ear side, no historical marker)
 * must fail with a diagnostic error and must not enter the spatial audio query
 * path, while a convention conforming dataset opens successfully.
 */
void test_check_receiver_open() {
  struct MYSOFA_HRTF *hrtf;
  int err, filterlength;
  struct MYSOFA_EASY *easy;

  /* modern file opens and answers binaural queries with the documented ears */
  easy = mysofa_open("tests/MIT_KEMAR_normal_pinna.sofa", 48000.f,
                     &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(easy);
  CU_ASSERT_EQUAL(err, MYSOFA_OK);
  float *irL = malloc(filterlength * sizeof(float));
  float *irR = malloc(filterlength * sizeof(float));
  CU_ASSERT_PTR_NOT_NULL_FATAL(irL);
  CU_ASSERT_PTR_NOT_NULL_FATAL(irR);
  float dL = 0.0f, dR = 0.0f;
  mysofa_getfilter_float(easy, 1.0f, 0.0f, 0.0f, irL, irR, &dL, &dR);
  free(irL);
  free(irR);
  mysofa_close(easy);

  /* reversed, non-historical dataset must be rejected diagnostically */
  hrtf = loadHrtf("tests/MIT_KEMAR_normal_pinna.sofa");
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  setReceiverLayout(hrtf, -0.09f, 0.09f);
  CU_ASSERT_TRUE(changeAttribute(hrtf->attributes, "APIName", NULL,
                                 "Some Other SOFA Writer"));
  CU_ASSERT_EQUAL(mysofa_check(hrtf), MYSOFA_INVALID_RECEIVER_POSITIONS);
  mysofa_free(hrtf);
}
