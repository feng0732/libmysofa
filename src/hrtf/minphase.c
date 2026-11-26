/*
 * loudness.c
 *
 *  Created on: 17.01.2017
 *      Author: hoene
 */

#include "mysofa.h"
#include "mysofa_export.h"
#include "tools.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void trunk(float *in, int size, int *start, int *end, float threshold) {
  float energy = 0;
  int s = 0;
  int e = size - 1;
  float ss, ee;

  float l = loudness(in, size);
  threshold = threshold * l;

  ss = in[s] * in[s];
  ee = in[e] * in[e];
  while (s < e) {
    if (ss <= ee) {
      if (energy + ss > threshold)
        break;
      energy += ss;
      s++;
      ss = in[s] * in[s];
    } else {
      if (energy + ee > threshold)
        break;
      energy += ee;
      e--;
      ee = in[e] * in[e];
    }
  }
  *start = s;
  *end = e + 1;
}

/*
 * Trim every FIR filter to the common active interval. The original onset of
 * each measurement is preserved by adding the number of removed leading
 * samples to its delay. Both supported Data.Delay layouts are handled:
 *
 *   DIMENSION_LIST "I,R": one delay pair is shared by every measurement
 *   DIMENSION_LIST "M,R": every measurement carries its own delay pair
 *
 * The returned value is the new common filter length on success and a
 * negative MYSOFA_* error code on failure. On failure the HRTF structure is
 * left completely untouched, so the caller may keep using the original data.
 */
MYSOFA_EXPORT int mysofa_minphase(struct MYSOFA_HRTF *hrtf, float threshold) {
  int i;
  int max = 0;
  int filters;
  int *start;
  int *end;
  float samplerate;
  float *newIR = NULL;
  float *newDelay = NULL;
  int sharedDelay;

  if (hrtf == NULL)
    return MYSOFA_INTERNAL_ERROR;

  /* the impulse and delay dimensions must be complete */
  if (hrtf->M == 0 || hrtf->R == 0 || hrtf->N == 0 ||
      hrtf->DataIR.values == NULL ||
      hrtf->DataIR.elements != hrtf->M * hrtf->R * hrtf->N ||
      hrtf->DataSamplingRate.values == NULL ||
      hrtf->DataSamplingRate.elements < 1 ||
      hrtf->DataDelay.values == NULL ||
      (hrtf->DataDelay.elements != hrtf->R &&
       hrtf->DataDelay.elements != hrtf->M * hrtf->R))
    return MYSOFA_INVALID_DIMENSIONS;

  sharedDelay = (hrtf->DataDelay.elements == hrtf->R);

  filters = hrtf->M * hrtf->R;
  start = malloc(filters * sizeof(int));
  end = malloc(filters * sizeof(int));
  if (start == NULL || end == NULL) {
    free(start);
    free(end);
    return MYSOFA_NO_MEMORY;
  }

  /*
   * find maximal length of a filter
   */
  for (i = 0; i < filters; i++) {
    trunk(hrtf->DataIR.values + i * hrtf->N, hrtf->N, start + i, end + i,
          threshold);
    if (end[i] - start[i] > max)
      max = end[i] - start[i];
  }

  /* data that does not need trimming keeps its original output */
  if (max == hrtf->N) {
    free(start);
    free(end);
    return max;
  }

  /*
   * build the trimmed filters and adjusted delays in freshly allocated
   * buffers first. Only after every allocation succeeded are the HRTF
   * structure fields replaced, which keeps the original data usable if this
   * function fails.
   */
  newIR = malloc((size_t)max * filters * sizeof(float));
  newDelay = malloc((size_t)filters * sizeof(float));
  if (newIR == NULL || newDelay == NULL) {
    free(newIR);
    free(newDelay);
    free(start);
    free(end);
    return MYSOFA_NO_MEMORY;
  }

  samplerate = hrtf->DataSamplingRate.values[0];

  for (i = 0; i < filters; i++) {
    int measurement = i / hrtf->R;
    int receiver = i % hrtf->R;
    int offset;

    if (start[i] + max > hrtf->N)
      start[i] = hrtf->N - max;

    /* the filters share one common length, copy each filter's samples */
    memcpy(newIR + (size_t)i * max,
           hrtf->DataIR.values + (size_t)i * hrtf->N + start[i],
           (size_t)max * sizeof(float));

    /*
     * the absolute arrival time is the original delay plus the time shift
     * introduced by removing the leading samples
     */
    offset = sharedDelay ? receiver : measurement * hrtf->R + receiver;
    newDelay[i] = hrtf->DataDelay.values[offset] +
                  (float)start[i] / samplerate;
  }

  /*
   * update hrtf structure
   */
  free(hrtf->DataIR.values);
  hrtf->DataIR.values = newIR;
  hrtf->DataIR.elements = (unsigned int)(max * filters);

  free(hrtf->DataDelay.values);
  hrtf->DataDelay.values = newDelay;
  hrtf->DataDelay.elements = (unsigned int)filters;
  /* the trimmed data carries one delay pair per measurement now */
  if (sharedDelay)
    changeAttribute(hrtf->DataDelay.attributes, "DIMENSION_LIST", "I,R",
                    "M,R");

  hrtf->N = max;

  free(start);
  free(end);
  return max;
}
