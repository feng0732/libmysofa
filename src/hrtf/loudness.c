/*
 * loudness.c
 *
 *  Created on: 17.01.2017
 *      Author: hoene
 */

#include "../resampler/speex_resampler.h"
#include "mysofa.h"
#include "mysofa_export.h"
#include "tools.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * The loudness normalization of a SOFA file has to use ONE single gain for
 * the whole set of measurements (all directions, distances and receivers).
 * Scaling measurements individually would change their relative levels and
 * destroy the binaural image when the listener turns the head and the
 * interpolated measurement changes.
 *
 * The common gain is derived from the measurement pointing into the
 * listener's frontal direction.  Its selection must only depend on the
 * direction (not on the coordinate representation or the measured radius)
 * and must follow the listener orientation given by ListenerView.
 */

#define FRONT_EPS 1e-12f

/*
 * Return the listener's frontal unit direction in cartesian coordinates.
 * Defaults to the SOFA front axis (1, 0, 0) when no valid ListenerView is
 * present.
 */
static void listenerFrontDirection(struct MYSOFA_HRTF *hrtf, float front[3]) {
  front[0] = 1.f;
  front[1] = 0.f;
  front[2] = 0.f;

  if (hrtf->ListenerView.values == NULL || hrtf->ListenerView.elements < 3)
    return;

  float v[3];
  v[0] = hrtf->ListenerView.values[0];
  v[1] = hrtf->ListenerView.values[1];
  v[2] = hrtf->ListenerView.values[2];

  /* ListenerView has its own coordinate type. */
  if (verifyAttribute(hrtf->ListenerView.attributes, "Type", "spherical"))
    mysofa_s2c(v);

  float r = radius(v);
  if (r > FRONT_EPS && isfinite(r)) {
    front[0] = v[0] / r;
    front[1] = v[1] / r;
    front[2] = v[2] / r;
  }
}

/*
 * Convert a SourcePosition triplet to a unit direction in cartesian
 * coordinates.  Returns 0 for positions whose direction is undefined
 * (missing values or a source located at the listener position).
 */
static int sourceUnitDirection(struct MYSOFA_HRTF *hrtf, unsigned int offset,
                               int cartesian, float dir[3]) {
  float c[3];
  c[0] = hrtf->SourcePosition.values[offset];
  c[1] = hrtf->SourcePosition.values[offset + 1];
  c[2] = hrtf->SourcePosition.values[offset + 2];

  if (!isfinite(c[0]) || !isfinite(c[1]) || !isfinite(c[2]))
    return 0;

  if (!cartesian) {
    /* spherical (azimuth, elevation, radius in degrees/meter) -> vector */
    mysofa_s2c(c);
  }
  /* For cartesian input c already is the (x, y, z) vector. */

  float r = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
  if (!(r > FRONT_EPS) || !isfinite(r))
    return 0;

  dir[0] = c[0] / r;
  dir[1] = c[1] / r;
  dir[2] = c[2] / r;
  return 1;
}

/*
 * Find the measurement index (M index, not the SourcePosition float offset)
 * whose source direction is closest to the listener's frontal direction.
 * Returns -1 if no measurement could be evaluated.
 */
MYSOFA_EXPORT int mysofa_loudness_reference(struct MYSOFA_HRTF *hrtf) {
  if (hrtf == NULL || hrtf->SourcePosition.values == NULL || hrtf->C < 3 ||
      hrtf->SourcePosition.elements < hrtf->C)
    return -1;

  int cartesian =
      verifyAttribute(hrtf->SourcePosition.attributes, "Type", "cartesian");

  float front[3];
  listenerFrontDirection(hrtf, front);

  int best = -1;
  float bestScore = -FLT_MAX;

  unsigned int i = 0;
  int index = 0;
  for (i = 0; i + 2 < hrtf->SourcePosition.elements; i += hrtf->C) {
    float dir[3];
    if (!sourceUnitDirection(hrtf, i, cartesian, dir)) {
      index++;
      continue;
    }

    /*
     * Maximizing the dot product is equivalent to minimizing the angular
     * distance but avoids acosf().  It is independent of the measured
     * radius and works for cartesian as well as spherical coordinates.
     */
    float score = dir[0] * front[0] + dir[1] * front[1] + dir[2] * front[2];

    if (best < 0 || score > bestScore) {
      bestScore = score;
      best = index;
    }
    index++;
  }

  return best;
}

MYSOFA_EXPORT int mysofa_front_index(struct MYSOFA_HRTF *hrtf) {
  return mysofa_loudness_reference(hrtf);
}

MYSOFA_EXPORT int mysofa_find_front(struct MYSOFA_HRTF *hrtf) {
  return mysofa_loudness_reference(hrtf);
}

/*
 * Common linear gain derived from the frontal measurement response.
 * The HRTF data is not modified.  The loudness convention is identical to
 * the historical mysofa_loudness() normalization (both receivers combined,
 * normalized to an energy of two).
 */
MYSOFA_EXPORT float mysofa_loudness_gain(struct MYSOFA_HRTF *hrtf) {
  if (hrtf == NULL || hrtf->DataIR.values == NULL || hrtf->N == 0 ||
      hrtf->R == 0)
    return 1.f;

  int ref = mysofa_loudness_reference(hrtf);
  if (ref < 0)
    return 1.f;

  size_t filterSamples = (size_t)hrtf->N * (size_t)hrtf->R;
  size_t offset = (size_t)ref * filterSamples;
  if (offset + filterSamples > (size_t)hrtf->DataIR.elements)
    return 1.f;

  float energy = loudness(hrtf->DataIR.values + offset, (int)filterSamples);
  if (!isfinite(energy) || energy <= 0.f)
    return 1.f;

  float factor = sqrtf(2.f / energy);
  if (!isfinite(factor))
    return 1.f;

  return factor;
}

MYSOFA_EXPORT float mysofa_common_gain(struct MYSOFA_HRTF *hrtf) {
  return mysofa_loudness_gain(hrtf);
}

MYSOFA_EXPORT float mysofa_front_gain(struct MYSOFA_HRTF *hrtf) {
  return mysofa_loudness_gain(hrtf);
}

MYSOFA_EXPORT float mysofa_get_common_gain(struct MYSOFA_HRTF *hrtf) {
  return mysofa_loudness_gain(hrtf);
}

/*
 * Apply one common linear gain to every IR sample of the file.  Relative
 * levels between directions and between the two ears are preserved.
 */
MYSOFA_EXPORT float mysofa_loudness_apply(struct MYSOFA_HRTF *hrtf,
                                          float gain) {
  if (hrtf == NULL || hrtf->DataIR.values == NULL || !isfinite(gain))
    return 1.f;

  scaleArray(hrtf->DataIR.values, (int)hrtf->DataIR.elements, gain);
  return gain;
}

MYSOFA_EXPORT float mysofa_apply_common_gain(struct MYSOFA_HRTF *hrtf,
                                            float gain) {
  return mysofa_loudness_apply(hrtf, gain);
}

/*
 * Determine the common gain from the frontal measurement and apply it to the
 * whole DataIR array.  Returns the applied gain.
 */
MYSOFA_EXPORT float mysofa_normalize_front(struct MYSOFA_HRTF *hrtf) {
  float factor = mysofa_loudness_gain(hrtf);
  if (fequals(factor, 1.f))
    return 1.f;

  mysofa_loudness_apply(hrtf, factor);
  return factor;
}

MYSOFA_EXPORT float mysofa_normalize_loudness(struct MYSOFA_HRTF *hrtf) {
  return mysofa_normalize_front(hrtf);
}

MYSOFA_EXPORT float mysofa_normalize(struct MYSOFA_HRTF *hrtf) {
  return mysofa_normalize_front(hrtf);
}

MYSOFA_EXPORT float mysofa_loudness(struct MYSOFA_HRTF *hrtf) {
  if (hrtf == NULL)
    return 1.f;

  return mysofa_normalize_front(hrtf);
}
