#include "../hrtf/mysofa.h"
#include "../hrtf/tools.h"
#include "tests.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static char *test_dup(const char *value) {
  size_t length = strlen(value) + 1;
  char *copy = malloc(length);
  if (copy)
    memcpy(copy, value, length);
  return copy;
}

static struct MYSOFA_ATTRIBUTE *
test_string_attribute(const char *name, const char *value) {
  struct MYSOFA_ATTRIBUTE *attribute =
      calloc(1, sizeof(struct MYSOFA_ATTRIBUTE));
  if (!attribute)
    return NULL;
  attribute->name = test_dup(name);
  attribute->value = test_dup(value);
  if (!attribute->name || !attribute->value) {
    free(attribute->name);
    free(attribute->value);
    free(attribute);
    return NULL;
  }
  return attribute;
}

/*
 * Build a small HRTF in which every measurement owns one unit impulse.
 * The sample index of an impulse is the measurement index, so the normalized
 * coefficient at that sample reveals how much that measurement contributed to
 * a binaural interpolation.  Expectations can therefore be derived from the
 * acoustic response instead of merely copying the neighborhood table.
 */
static struct MYSOFA_HRTF *
make_impulse_hrtf(const float polar[][3], int count) {
  struct MYSOFA_HRTF *hrtf = calloc(1, sizeof(struct MYSOFA_HRTF));
  int i, channel;
  size_t ir_count;

  if (!hrtf || count <= 0)
    return NULL;

  hrtf->I = 1;
  hrtf->C = 3;
  hrtf->R = 2;
  hrtf->E = 1;
  hrtf->N = (unsigned int)count;
  hrtf->M = (unsigned int)count;

  hrtf->SourcePosition.elements = (unsigned int)(count * 3);
  hrtf->SourcePosition.values = calloc((size_t)count * 3, sizeof(float));
  hrtf->SourcePosition.attributes =
      test_string_attribute("Type", "cartesian");
  if (!hrtf->SourcePosition.values || !hrtf->SourcePosition.attributes)
    goto error;

  for (i = 0; i < count; i++) {
    float coordinate[3] = {polar[i][0], polar[i][1], polar[i][2]};
    mysofa_s2c(coordinate);
    memcpy(hrtf->SourcePosition.values + i * 3, coordinate,
           sizeof(coordinate));
  }

  ir_count = (size_t)count * hrtf->R * hrtf->N;
  hrtf->DataIR.elements = (unsigned int)ir_count;
  hrtf->DataIR.values = calloc(ir_count, sizeof(float));
  if (!hrtf->DataIR.values)
    goto error;

  for (i = 0; i < count; i++) {
    for (channel = 0; channel < (int)hrtf->R; channel++) {
      size_t index = (size_t)i * hrtf->R * hrtf->N +
                     (size_t)channel * hrtf->N + (size_t)i;
      hrtf->DataIR.values[index] = 1.0f;
    }
  }

  hrtf->DataDelay.elements = hrtf->R;
  hrtf->DataDelay.values = calloc(hrtf->R, sizeof(float));
  hrtf->DataSamplingRate.elements = 1;
  hrtf->DataSamplingRate.values = calloc(1, sizeof(float));
  if (!hrtf->DataDelay.values || !hrtf->DataSamplingRate.values)
    goto error;
  hrtf->DataSamplingRate.values[0] = 48000.0f;

  return hrtf;

error:
  mysofa_free(hrtf);
  return NULL;
}

static struct MYSOFA_EASY *
make_impulse_easy(const float polar[][3], int count, float angle_step,
                 float radius_step) {
  struct MYSOFA_HRTF *hrtf = make_impulse_hrtf(polar, count);
  struct MYSOFA_EASY *easy;

  if (!hrtf)
    return NULL;

  easy = calloc(1, sizeof(struct MYSOFA_EASY));
  if (!easy) {
    mysofa_free(hrtf);
    return NULL;
  }

  easy->hrtf = hrtf;
  easy->lookup = mysofa_lookup_init(hrtf);
  if (easy->lookup)
    easy->neighborhood = mysofa_neighborhood_init_withstepdefine(
        hrtf, easy->lookup, angle_step, radius_step);
  easy->fir = calloc((size_t)hrtf->N * hrtf->R, sizeof(float));

  if (!easy->lookup || !easy->neighborhood || !easy->fir) {
    mysofa_close(easy);
    return NULL;
  }
  return easy;
}

static float wrap_signed_degrees(float angle) {
  angle = fmodf(angle, 360.0f);
  if (angle >= 180.0f)
    angle -= 360.0f;
  if (angle < -180.0f)
    angle += 360.0f;
  return angle;
}

static float azimuth_distance_degrees(float a, float b) {
  return fabsf(wrap_signed_degrees(a - b));
}

static int find_polar_measurement(const float polar[][3], int count,
                                  float azimuth, float elevation,
                                  float radius) {
  int i;
  for (i = 0; i < count; i++) {
    if (azimuth_distance_degrees(polar[i][0], azimuth) < 0.01f &&
        fabsf(polar[i][1] - elevation) < 0.01f &&
        fabsf(polar[i][2] - radius) < 0.001f)
      return i;
  }
  return -1;
}

/*
 * Extract the normalized contribution of each uniquely tagged measurement.
 * The two binaural channels are checked separately because the neighborhood
 * must be valid for both ears.
 */
static void acoustic_source_masses(struct MYSOFA_EASY *easy, int count,
                                   float azimuth, float elevation,
                                   float radius, float *left_mass,
                                   float *right_mass) {
  float coordinate[3] = {azimuth, elevation, radius};
  float *left = calloc(easy->hrtf->N, sizeof(float));
  float *right = calloc(easy->hrtf->N, sizeof(float));
  float delay_left, delay_right;
  float left_total = 0.0f, right_total = 0.0f;
  int i;

  CU_ASSERT_FATAL(left != NULL && right != NULL);
  mysofa_s2c(coordinate);
  mysofa_getfilter_float(easy, coordinate[0], coordinate[1], coordinate[2],
                         left, right, &delay_left, &delay_right);

  for (i = 0; i < count; i++) {
    CU_ASSERT(isfinite(left[i]));
    CU_ASSERT(isfinite(right[i]));
    left_total += left[i];
    right_total += right[i];
  }
  CU_ASSERT(left_total > 0.5f);
  CU_ASSERT(right_total > 0.5f);

  for (i = 0; i < count; i++) {
    left_mass[i] = left[i] / left_total;
    right_mass[i] = right[i] / right_total;
    CU_ASSERT(fabsf(left_mass[i] - right_mass[i]) < 0.02f);
  }

  free(left);
  free(right);
}

static float decoded_radius(const float polar[][3], int count,
                            const float *mass) {
  float radius = 0.0f;
  int i;
  for (i = 0; i < count; i++)
    radius += mass[i] * polar[i][2];
  return radius;
}

static float decoded_azimuth(const float polar[][3], int count,
                             const float *mass) {
  double x = 0.0, y = 0.0;
  int i;
  for (i = 0; i < count; i++) {
    double angle = polar[i][0] * M_PI / 180.0;
    x += (double)mass[i] * cos(angle);
    y += (double)mass[i] * sin(angle);
  }
  return wrap_signed_degrees((float)(atan2(y, x) * 180.0 / M_PI));
}

void test_neighbor_coordinate_semantics() {
  /*
   * The 45-degree angular ring exists at exactly 1 m.  The front direction
   * additionally has near and far measurements, making it a partially sampled
   * multi-distance direction.
   */
  const float polar[][3] = {
      {0.0f, 0.0f, 0.5f},   {0.0f, 0.0f, 1.0f},
      {0.0f, 0.0f, 2.0f},   {45.0f, 0.0f, 1.0f},
      {90.0f, 0.0f, 1.0f},  {135.0f, 0.0f, 1.0f},
      {180.0f, 0.0f, 1.0f}, {225.0f, 0.0f, 1.0f},
      {270.0f, 0.0f, 1.0f}, {315.0f, 0.0f, 1.0f}};
  const int count = (int)(sizeof(polar) / sizeof(polar[0]));
  struct MYSOFA_EASY *easy = make_impulse_easy(polar, count, 1.0f, 0.01f);
  int front_1m, i, j;

  CU_ASSERT_FATAL(easy != NULL);

  front_1m = find_polar_measurement(polar, count, 0.0f, 0.0f, 1.0f);
  CU_ASSERT_FATAL(front_1m >= 0);
  int *front_neighbors = mysofa_neighborhood(easy->neighborhood, front_1m);
  CU_ASSERT_PTR_NOT_NULL_FATAL(front_neighbors);
  CU_ASSERT_EQUAL(
      front_neighbors[4],
      find_polar_measurement(polar, count, 0.0f, 0.0f, 2.0f));
  CU_ASSERT_EQUAL(
      front_neighbors[5],
      find_polar_measurement(polar, count, 0.0f, 0.0f, 0.5f));

  for (i = 0; i < count; i++) {
    float origin_sph[3];
    memcpy(origin_sph,
           easy->hrtf->SourcePosition.values + (size_t)i * easy->hrtf->C,
           sizeof(origin_sph));
    mysofa_c2s(origin_sph);

    int *neighbors = mysofa_neighborhood(easy->neighborhood, i);
    CU_ASSERT_PTR_NOT_NULL_FATAL(neighbors);

    for (j = 0; j < 6; j++) {
      float neighbor_sph[3];
      float azimuth_delta;
      int has_matching_radius_ring;
      if (neighbors[j] < 0)
        continue;

      memcpy(neighbor_sph,
             easy->hrtf->SourcePosition.values +
                 (size_t)neighbors[j] * easy->hrtf->C,
             sizeof(neighbor_sph));
      mysofa_c2s(neighbor_sph);
      azimuth_delta =
          wrap_signed_degrees(neighbor_sph[0] - origin_sph[0]);
      has_matching_radius_ring = fabsf(origin_sph[2] - 1.0f) < 0.01f;

      switch (j) {
      case 0: /* positive azimuth */
        CU_ASSERT(azimuth_delta > 0.05f);
        CU_ASSERT(azimuth_delta <= 45.5f);
        if (has_matching_radius_ring)
          CU_ASSERT(fabsf(neighbor_sph[2] - 1.0f) < 0.02f);
        break;
      case 1: /* negative azimuth */
        CU_ASSERT(azimuth_delta < -0.05f);
        CU_ASSERT(azimuth_delta >= -45.5f);
        if (has_matching_radius_ring)
          CU_ASSERT(fabsf(neighbor_sph[2] - 1.0f) < 0.02f);
        break;
      case 2: /* positive elevation */
        CU_ASSERT(neighbor_sph[1] > origin_sph[1] + 0.05f);
        if (has_matching_radius_ring)
          CU_ASSERT(fabsf(neighbor_sph[2] - 1.0f) < 0.02f);
        break;
      case 3: /* negative elevation */
        CU_ASSERT(neighbor_sph[1] < origin_sph[1] - 0.05f);
        if (has_matching_radius_ring)
          CU_ASSERT(fabsf(neighbor_sph[2] - 1.0f) < 0.02f);
        break;
      case 4: /* larger radius, same direction */
        CU_ASSERT(neighbor_sph[2] > origin_sph[2] + 0.001f);
        CU_ASSERT(azimuth_distance_degrees(neighbor_sph[0],
                                           origin_sph[0]) < 1.0f);
        CU_ASSERT(fabsf(neighbor_sph[1] - origin_sph[1]) < 1.0f);
        break;
      case 5: /* smaller radius, same direction */
        CU_ASSERT(neighbor_sph[2] < origin_sph[2] - 0.001f);
        CU_ASSERT(azimuth_distance_degrees(neighbor_sph[0],
                                           origin_sph[0]) < 1.0f);
        CU_ASSERT(fabsf(neighbor_sph[1] - origin_sph[1]) < 1.0f);
        break;
      }
    }
  }

  mysofa_close(easy);
}

void test_azimuth_response_tracks_direction() {
  const float polar[][3] = {
      {0.0f, 0.0f, 1.0f},   {45.0f, 0.0f, 1.0f},
      {90.0f, 0.0f, 1.0f},  {135.0f, 0.0f, 1.0f},
      {180.0f, 0.0f, 1.0f}, {225.0f, 0.0f, 1.0f},
      {270.0f, 0.0f, 1.0f}, {315.0f, 0.0f, 1.0f}};
  const int count = (int)(sizeof(polar) / sizeof(polar[0]));
  struct MYSOFA_EASY *easy = make_impulse_easy(polar, count, 1.0f, 0.01f);
  float left_mass[8], right_mass[8];
  int az;

  CU_ASSERT_FATAL(easy != NULL);

  for (az = 5; az < 360; az += 10) {
    float decoded, error;
    acoustic_source_masses(easy, count, (float)az, 0.0f, 1.0f,
                           left_mass, right_mass);
    decoded = decoded_azimuth(polar, count, left_mass);
    error = fabsf(wrap_signed_degrees(decoded - (float)az));
    CU_ASSERT(error < 3.0f);
  }

  mysofa_close(easy);
}

void test_radial_response_tracks_distance() {
  const float polar[][3] = {
      {0.0f, 0.0f, 0.5f},
      {0.0f, 0.0f, 1.0f},
      {0.0f, 0.0f, 2.0f}};
  const int count = (int)(sizeof(polar) / sizeof(polar[0]));
  struct MYSOFA_EASY *easy = make_impulse_easy(polar, count, 1.0f, 0.01f);
  float left_mass[3], right_mass[3];
  float previous_radius = -1.0f;
  float r;

  CU_ASSERT_FATAL(easy != NULL);

  acoustic_source_masses(easy, count, 0.0f, 0.0f, 0.75f, left_mass,
                         right_mass);
  CU_ASSERT(left_mass[0] > 0.4f && left_mass[0] < 0.6f);
  CU_ASSERT(left_mass[1] > 0.4f && left_mass[1] < 0.6f);
  CU_ASSERT(left_mass[2] < 0.02f);
  CU_ASSERT_DOUBLE_EQUAL(decoded_radius(polar, count, left_mass), 0.75, 0.02);

  acoustic_source_masses(easy, count, 0.0f, 0.0f, 1.5f, left_mass,
                         right_mass);
  CU_ASSERT(left_mass[0] < 0.02f);
  CU_ASSERT(left_mass[1] > 0.4f && left_mass[1] < 0.6f);
  CU_ASSERT(left_mass[2] > 0.4f && left_mass[2] < 0.6f);
  CU_ASSERT_DOUBLE_EQUAL(decoded_radius(polar, count, left_mass), 1.5, 0.02);

  for (r = 0.55f; r <= 1.951f; r += 0.05f) {
    float decoded, change;
    acoustic_source_masses(easy, count, 0.0f, 0.0f, r, left_mass,
                           right_mass);
    decoded = decoded_radius(polar, count, left_mass);
    CU_ASSERT(fabsf(decoded - r) < 0.03f);
    if (previous_radius > 0.0f) {
      change = fabsf(decoded - previous_radius);
      CU_ASSERT(change < 0.08f);
    }
    previous_radius = decoded;
  }

  mysofa_close(easy);
}

void test_sparse_radial_gap_avoids_back() {
  /*
   * Only the rear direction has a close measurement.  The front has one
   * measurement at 1 m, leaving a large radial gap.  A radial search must not
   * cross the listener and borrow the rear impulse response as a "near radial"
   * neighbor.
   */
  const float polar[][3] = {
      {0.0f, 0.0f, 1.0f},
      {180.0f, 0.0f, 0.3f},
      {180.0f, 0.0f, 1.0f}};
  const int count = (int)(sizeof(polar) / sizeof(polar[0]));
  struct MYSOFA_EASY *easy = make_impulse_easy(polar, count, 1.0f, 0.01f);
  int front = 0;
  int *front_neighbors;
  float left_mass[3], right_mass[3];
  float previous_front_mass = -1.0f;
  float r;

  CU_ASSERT_FATAL(easy != NULL);
  front_neighbors = mysofa_neighborhood(easy->neighborhood, front);
  CU_ASSERT_PTR_NOT_NULL_FATAL(front_neighbors);

  /* The front ray has no second distance, so neither radial slot may borrow
   * the rear measurements. */
  CU_ASSERT_EQUAL(front_neighbors[4], -1);
  CU_ASSERT_EQUAL(front_neighbors[5], -1);

  /*
   * On the positive-x ray the Euclidean Voronoi boundary with the close rear
   * measurement is at (1.0 - 0.3) / 2 = 0.35 m.  Above that coordinate the
   * front measurement is the legitimate nearest measurement.  Sweep through
   * that part of the missing radial interval: the rear response must not be
   * inserted and the decoded frontal contribution must remain continuous.
   */
  for (r = 0.40f; r <= 1.001f; r += 0.02f) {
    float change;
    acoustic_source_masses(easy, count, 0.0f, 0.0f, r, left_mass,
                           right_mass);

    CU_ASSERT(left_mass[front] > 0.90f);
    CU_ASSERT(left_mass[1] + left_mass[2] < 0.10f);
    CU_ASSERT(right_mass[front] > 0.90f);

    if (previous_front_mass >= 0.0f) {
      change = fabsf(left_mass[front] - previous_front_mass);
      CU_ASSERT(change < 0.10f);
    }
    previous_front_mass = left_mass[front];
  }

  mysofa_close(easy);
}

void test_neighbors() {
  struct MYSOFA_HRTF *hrtf = NULL;
  int err = 0;
  struct MYSOFA_LOOKUP *lookup;
  struct MYSOFA_NEIGHBORHOOD *neighborhood;
  int i, j, *res;
  float c[3], C[3];
#ifdef VDEBUG
  const char *dir = "RLUDFB";
#endif

  hrtf = mysofa_load("tests/MIT_KEMAR_normal_pinna.old.sofa", &err);
  if (!hrtf) {
    CU_FAIL_FATAL("Error reading file.");
    return;
  }

  mysofa_tocartesian(hrtf);

  lookup = mysofa_lookup_init(hrtf);
  if (lookup == NULL) {
    CU_FAIL("Error sorting HRTF.");
    mysofa_free(hrtf);
    return;
  }

  neighborhood = mysofa_neighborhood_init(hrtf, lookup);

  if (neighborhood == NULL) {
    CU_FAIL("Error getting neighborhood.");
    mysofa_lookup_free(lookup);
    mysofa_free(hrtf);
    return;
  }

  for (i = 0; i < hrtf->M; i++) {
    memcpy(c, hrtf->SourcePosition.values + i * hrtf->C,
           sizeof(float) * hrtf->C);
    mysofa_c2s(c);
#ifdef VDEBUG
    printf("%4.0f %4.0f %5.2f\t", c[0], c[1], c[2]);
#endif
    res = mysofa_neighborhood(neighborhood, i);
    CU_ASSERT(res != NULL);
    for (j = 0; j < 6; j++) {
      if (res[j] >= 0) {
        memcpy(C, hrtf->SourcePosition.values + res[j] * hrtf->C,
               sizeof(float) * hrtf->C);
        mysofa_c2s(C);
#ifdef VDEBUG
        printf("\t%c %4.0f %4.0f %5.2f", dir[j], C[0], C[1], C[2]);
#endif
        switch (j) {
        case 0:
          if (C[0] < c[0])
            C[0] += 360;
          CU_ASSERT_FATAL(c[0] < C[0] && c[0] + 45 > C[0]);
          break;
        case 1:
          if (C[0] > c[0])
            C[0] -= 360;
          CU_ASSERT_FATAL(c[0] > C[0] && c[0] - 45 < C[0]);
          break;
        case 2:
          CU_ASSERT_FATAL(c[1] < C[1] || fequals(c[1], 90.f));
          break;
        case 3:
          CU_ASSERT_FATAL(c[1] > C[1]);
          break;
        }
      }
    }
#ifdef VDEBUG
    printf("\n");
#endif
  }

  mysofa_neighborhood_free(neighborhood);
  mysofa_lookup_free(lookup);
  mysofa_free(hrtf);
}
