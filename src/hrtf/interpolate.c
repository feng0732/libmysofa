/*
 * neighbor.c
 *
 *  Created on: 17.01.2017
 *      Author: hoene
 */

#include "mysofa.h"
#include "mysofa_export.h"
#include "tools.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* #define VDEBUG */

/*
 * Delay of measurement 'measurement' for receiver 'receiver'. Works for both
 * supported Data.Delay layouts:
 *   I,R  - one delay pair shared by all measurements
 *   M,R  - every measurement carries its own delay pair
 */
static float getDelay(const struct MYSOFA_HRTF *hrtf, int measurement,
                      int receiver) {
  if (hrtf->DataDelay.elements > hrtf->R)
    return hrtf->DataDelay.values[measurement * hrtf->R + receiver];
  return hrtf->DataDelay.values[receiver];
}

static int validNeighbor(const struct MYSOFA_HRTF *hrtf, int index) {
  return index >= 0 && (unsigned int)index < hrtf->M;
}

MYSOFA_EXPORT float *mysofa_interpolate(struct MYSOFA_HRTF *hrtf,
                                        float *cordinate, int nearest,
                                        int *neighborhood, float *fir,
                                        float *delays) {
  int i, r, use[6];
  float d, d6[6];
  float weight;
  int size;

  /* the impulse and delay dimensions must be complete */
  if (hrtf == NULL || cordinate == NULL || neighborhood == NULL ||
      fir == NULL || delays == NULL || hrtf->M == 0 || hrtf->R == 0 ||
      hrtf->N == 0 || hrtf->SourcePosition.values == NULL ||
      hrtf->DataIR.values == NULL ||
      hrtf->DataIR.elements != hrtf->M * hrtf->R * hrtf->N ||
      hrtf->DataDelay.values == NULL ||
      (hrtf->DataDelay.elements != hrtf->R &&
       hrtf->DataDelay.elements != hrtf->M * hrtf->R) ||
      nearest < 0 || (unsigned int)nearest >= hrtf->M)
    return NULL;

  size = hrtf->N * hrtf->R;

  d = distance(cordinate, hrtf->SourcePosition.values + nearest * hrtf->C);
  if (fequals(d, 0)) {
    /* exact measurement point: return the original data unchanged */
    for (r = 0; r < hrtf->R; r++)
      delays[r] = getDelay(hrtf, nearest, r);
    float *ret = hrtf->DataIR.values + nearest * size;
    copyFromFloat(fir, ret, size);
    return ret;
  }

  for (i = 0; i < 6; i++) {
    use[i] = 0;
    d6[i] = 1;
  }

  if (validNeighbor(hrtf, neighborhood[0]) &&
      validNeighbor(hrtf, neighborhood[1])) {
    d6[0] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[0] * hrtf->C);
    d6[1] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[1] * hrtf->C);

    if (!fequals(d6[0], d6[1])) {
      if (d6[0] < d6[1])
        use[0] = 1;
      else
        use[1] = 1;
    }
  } else if (validNeighbor(hrtf, neighborhood[0])) {
    d6[0] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[0] * hrtf->C);
    use[0] = 1;
  } else if (validNeighbor(hrtf, neighborhood[1])) {
    d6[1] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[1] * hrtf->C);
    use[1] = 1;
  }

  if (validNeighbor(hrtf, neighborhood[2]) &&
      validNeighbor(hrtf, neighborhood[3])) {
    d6[2] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[2] * hrtf->C);
    d6[3] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[3] * hrtf->C);
    if (!fequals(d6[2], d6[3])) {
      if (d6[2] < d6[3])
        use[2] = 1;
      else
        use[3] = 1;
    }
  } else if (validNeighbor(hrtf, neighborhood[2])) {
    d6[2] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[2] * hrtf->C);
    use[2] = 1;
  } else if (validNeighbor(hrtf, neighborhood[3])) {
    d6[3] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[3] * hrtf->C);
    use[3] = 1;
  }

  if (validNeighbor(hrtf, neighborhood[4]) &&
      validNeighbor(hrtf, neighborhood[5])) {
    d6[4] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[4] * hrtf->C);
    d6[5] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[5] * hrtf->C);
    if (!fequals(d6[4], d6[5])) {
      if (d6[4] < d6[5])
        use[4] = 1;
      else
        use[5] = 1;
    }
  } else if (validNeighbor(hrtf, neighborhood[4])) {
    d6[4] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[4] * hrtf->C);
    use[4] = 1;
  } else if (validNeighbor(hrtf, neighborhood[5])) {
    d6[5] = distance(cordinate,
                     hrtf->SourcePosition.values + neighborhood[5] * hrtf->C);
    use[5] = 1;
  }

  weight = 1 / d;
  copyArrayWeighted(fir, hrtf->DataIR.values + nearest * size, size, weight);
  for (r = 0; r < hrtf->R; r++)
    delays[r] = getDelay(hrtf, nearest, r) * weight;
#ifdef VDEBUG
  printf("%d ! %f ", nearest, d);
#endif
  for (i = 0; i < 6; i++) {
    if (use[i]) {
      float w = 1 / d6[i];
#ifdef VDEBUG
      printf("%d - %f ", neighborhood[i], d6[i]);
#endif
      addArrayWeighted(fir,
                       hrtf->DataIR.values + neighborhood[i] * size, size, w);
      weight += w;
      for (r = 0; r < hrtf->R; r++)
        delays[r] += getDelay(hrtf, neighborhood[i], r) * w;
    }
  }
#ifdef VDEBUG
  printf("\n");
#endif
  weight = 1 / weight;
  scaleArray(fir, size, weight);
  for (r = 0; r < hrtf->R; r++)
    delays[r] *= weight;
  return fir;
}
