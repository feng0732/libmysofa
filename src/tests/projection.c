/*
 * projection.c
 *
 * Unit tests for the query chain in which an out-of-range listening position
 * is projected onto the radial interval that is actually covered by the
 * measurement data before the spatial index (kd-tree) is consulted.
 *
 * The expected geometry is derived independently from the physical layout of
 * the measurements (incidence direction, radial shell, Euclidean nearest
 * neighbour); the on-disk coordinate representation of the SOFA data set
 * (spherical in the files used here) is converted by the library itself and
 * does not change any of the conclusions.
 */

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../hrtf/mysofa.h"
#include "../hrtf/tools.h"
#include "tests.h"

#ifndef M_PI
#define M_PI (3.14159265358979323846)
#endif

/* Numerical tolerance used throughout these tests. */
#define PROJ_EPS 1e-5f

/*
 * Measurement data used by these tests:
 *  - the TU-Berlin data set covers four radial shells (0.5, 1, 2 and 3 m) on
 *    the horizontal plane with one degree azimuth resolution,
 *  - Pulse.sofa places every measurement on a single one-metre sphere.
 * Both files store SourcePosition in spherical coordinates, which exercises
 * the spherical -> cartesian conversion as part of the chain.
 */
#define MULTI_SHELL_FILE "tests/TU-Berlin_QU_KEMAR_anechoic_radius_0.5_1_2_3_m.sofa"
#define SINGLE_SHELL_FILE "tests/Pulse.sofa"

static float vector_radius(const float c[3]) {
  return sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
}

/* Independent brute-force nearest neighbour over the raw measurement grid. */
static int brute_force_nearest(const struct MYSOFA_HRTF *hrtf,
                               const float coordinate[3]) {
  int index = -1;
  float best = FLT_MAX;
  unsigned int i;
  for (i = 0; i < hrtf->M; i++) {
    const float *candidate = hrtf->SourcePosition.values + i * hrtf->C;
    float d = distance(coordinate, candidate);
    if (d < best) {
      best = d;
      index = (int)i;
    }
  }
  return index;
}

/*
 * Independent radial extent of the measurement grid, computed from the
 * cartesian source positions rather than from the lookup structure.
 */
static void grid_radial_extent(const struct MYSOFA_HRTF *hrtf, float *r_min,
                               float *r_max) {
  float lo = FLT_MAX, hi = 0.f;
  unsigned int i;
  for (i = 0; i < hrtf->M; i++) {
    float r = radius(hrtf->SourcePosition.values + i * hrtf->C);
    if (r < lo)
      lo = r;
    if (r > hi)
      hi = r;
  }
  *r_min = lo;
  *r_max = hi;
}

/* The largest finite distance between a query and any measurement point. */
static float max_grid_distance(const struct MYSOFA_HRTF *hrtf,
                               const float coordinate[3]) {
  float best = 0.f;
  unsigned int i;
  for (i = 0; i < hrtf->M; i++) {
    float d = distance(coordinate,
                       hrtf->SourcePosition.values + i * hrtf->C);
    if (d > best)
      best = d;
  }
  return best;
}

/*
 * A direction is "incident from the same direction" when the unit vectors of
 * the query and of the projected point are identical.
 */
static void assert_direction_preserved(const float query[3],
                                       const float projected[3]) {
  float rq = vector_radius(query);
  float rp = vector_radius(projected);
  int k;
  CU_ASSERT_FATAL(rq > PROJ_EPS);
  CU_ASSERT_FATAL(rp > PROJ_EPS);
  for (k = 0; k < 3; k++) {
    CU_ASSERT_DOUBLE_EQUAL((double)(query[k] / rq),
                           (double)(projected[k] / rp), PROJ_EPS);
  }
}

/*
 * 1. Projection of positions outside the measured radial shell.
 *
 * A query that is farther away than the outermost measurement is shortened,
 * a query that is closer than the innermost measurement is lengthened; in
 * both cases the incidence direction must be retained and the resulting
 * point must lie on the radial extent actually supported by the data. The
 * nearest measurement reported by the spatial index must agree with an
 * independent brute-force nearest-neighbour search, and the Euclidean
 * distance relations of the returned point must be consistent with that
 * result.
 */
void test_lookup_projection() {
  int err = 0;
  struct MYSOFA_HRTF *hrtf;
  struct MYSOFA_LOOKUP *lookup;
  float grid_min, grid_max;

  hrtf = mysofa_load(MULTI_SHELL_FILE, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  if (!hrtf)
    return;

  /* The file is stored with spherical source positions; the lookup chain is
   * specified on cartesian coordinates, so convert first. */
  mysofa_tocartesian(hrtf);
  grid_radial_extent(hrtf, &grid_min, &grid_max);

  lookup = mysofa_lookup_init(hrtf);
  CU_ASSERT_PTR_NOT_NULL_FATAL(lookup);
  if (!lookup) {
    mysofa_free(hrtf);
    return;
  }

  /* Bounds advertised by the spatial index must be the ones supported by the
   * actual measurement geometry. */
  CU_ASSERT_DOUBLE_EQUAL((double)lookup->radius_min, (double)grid_min,
                         PROJ_EPS);
  CU_ASSERT_DOUBLE_EQUAL((double)lookup->radius_max, (double)grid_max,
                         PROJ_EPS);

  /* Several genuinely three-dimensional incidence directions. */
  const float directions[][3] = {
      {1.f, 0.f, 0.f},
      {0.f, 1.f, 0.f},
      {-0.6f, 0.8f, 0.f},
      {0.301511f, 0.301511f, 0.904534f}, /* azimuth 45 deg, elevation ~65 deg */
      {-0.514496f, -0.685994f, 0.514496f}};
  const int num_directions = (int)(sizeof(directions) / sizeof(directions[0]));
  int d;

  for (d = 0; d < num_directions; d++) {
    float unit[3];
    float query[3], projected[3];
    float expected_radius;
    int indexed, brute;
    unsigned int i;
    float nearest_distance, furthest_distance;

    /* Normalise the requested direction independently. */
    {
      float n = vector_radius(directions[d]);
      unit[0] = directions[d][0] / n;
      unit[1] = directions[d][1] / n;
      unit[2] = directions[d][2] / n;
    }

    /* ---- query beyond the outermost radial shell ---- */
    expected_radius = grid_max;
    query[0] = unit[0] * 100.f;
    query[1] = unit[1] * 100.f;
    query[2] = unit[2] * 100.f;
    memcpy(projected, query, sizeof(query));

    indexed = mysofa_lookup(lookup, projected);
    CU_ASSERT_FATAL(indexed >= 0);

    /* Direction preserved and radius clamped to the supported maximum. */
    assert_direction_preserved(query, projected);
    CU_ASSERT_DOUBLE_EQUAL((double)vector_radius(projected),
                           (double)expected_radius, PROJ_EPS);
    CU_ASSERT_TRUE(isfinite(projected[0]) && isfinite(projected[1]) &&
                   isfinite(projected[2]));

    /* Spatial index and an independent nearest search must report the same
     * measurement point for the projected position. */
    brute = brute_force_nearest(hrtf, projected);
    CU_ASSERT_EQUAL(indexed, brute);

    /* The returned measurement point is the closest one to the projected
     * query and is not farther than any other measurement point. */
    nearest_distance =
        distance(projected, hrtf->SourcePosition.values + indexed * hrtf->C);
    furthest_distance = max_grid_distance(hrtf, projected);
    CU_ASSERT_TRUE(nearest_distance <= furthest_distance + PROJ_EPS);
    for (i = 0; i < hrtf->M; i++) {
      float di =
          distance(projected, hrtf->SourcePosition.values + i * hrtf->C);
      CU_ASSERT_TRUE(nearest_distance <= di + PROJ_EPS);
    }

    /* ---- query inside the innermost radial shell ---- */
    expected_radius = grid_min;
    query[0] = unit[0] * 0.01f;
    query[1] = unit[1] * 0.01f;
    query[2] = unit[2] * 0.01f;
    memcpy(projected, query, sizeof(query));

    indexed = mysofa_lookup(lookup, projected);
    CU_ASSERT_FATAL(indexed >= 0);

    assert_direction_preserved(query, projected);
    CU_ASSERT_DOUBLE_EQUAL((double)vector_radius(projected),
                           (double)expected_radius, PROJ_EPS);
    CU_ASSERT_TRUE(isfinite(projected[0]) && isfinite(projected[1]) &&
                   isfinite(projected[2]));

    brute = brute_force_nearest(hrtf, projected);
    CU_ASSERT_EQUAL(indexed, brute);
    nearest_distance =
        distance(projected, hrtf->SourcePosition.values + indexed * hrtf->C);
    for (i = 0; i < hrtf->M; i++) {
      float di =
          distance(projected, hrtf->SourcePosition.values + i * hrtf->C);
      CU_ASSERT_TRUE(nearest_distance <= di + PROJ_EPS);
    }

    /* ---- a query on an interior shell must be left untouched ---- */
    query[0] = unit[0] * 2.f;
    query[1] = unit[1] * 2.f;
    query[2] = unit[2] * 2.f;
    memcpy(projected, query, sizeof(query));

    indexed = mysofa_lookup(lookup, projected);
    CU_ASSERT_FATAL(indexed >= 0);
    CU_ASSERT_DOUBLE_EQUAL((double)projected[0], (double)query[0], PROJ_EPS);
    CU_ASSERT_DOUBLE_EQUAL((double)projected[1], (double)query[1], PROJ_EPS);
    CU_ASSERT_DOUBLE_EQUAL((double)projected[2], (double)query[2], PROJ_EPS);
    brute = brute_force_nearest(hrtf, projected);
    CU_ASSERT_EQUAL(indexed, brute);
  }

  mysofa_lookup_free(lookup);
  mysofa_free(hrtf);

  /* Single-shell data set: both inner and outer projection collapse onto the
   * only supported radius, and the same geometric conclusions hold. */
  hrtf = mysofa_load(SINGLE_SHELL_FILE, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(hrtf);
  if (!hrtf)
    return;
  mysofa_tocartesian(hrtf);
  grid_radial_extent(hrtf, &grid_min, &grid_max);
  CU_ASSERT_DOUBLE_EQUAL((double)grid_min, (double)grid_max, PROJ_EPS);

  lookup = mysofa_lookup_init(hrtf);
  CU_ASSERT_PTR_NOT_NULL_FATAL(lookup);
  if (!lookup) {
    mysofa_free(hrtf);
    return;
  }

  const float single_directions[][3] = {
      {1.f, 0.f, 0.f}, {0.5f, 0.5f, 0.70710678f}, {-0.2f, -0.3f, 0.932738f}};
  const int num_single =
      (int)(sizeof(single_directions) / sizeof(single_directions[0]));
  for (d = 0; d < num_single; d++) {
    float unit[3], query[3], projected[3];
    int indexed, brute;
    float n = vector_radius(single_directions[d]);
    unit[0] = single_directions[d][0] / n;
    unit[1] = single_directions[d][1] / n;
    unit[2] = single_directions[d][2] / n;

    /* far and near queries both end up on the single supported sphere */
    query[0] = unit[0] * 50.f;
    query[1] = unit[1] * 50.f;
    query[2] = unit[2] * 50.f;
    memcpy(projected, query, sizeof(query));
    indexed = mysofa_lookup(lookup, projected);
    CU_ASSERT_FATAL(indexed >= 0);
    assert_direction_preserved(query, projected);
    CU_ASSERT_DOUBLE_EQUAL((double)vector_radius(projected),
                           (double)lookup->radius_max, PROJ_EPS);
    brute = brute_force_nearest(hrtf, projected);
    CU_ASSERT_EQUAL(indexed, brute);

    query[0] = unit[0] * 0.001f;
    query[1] = unit[1] * 0.001f;
    query[2] = unit[2] * 0.001f;
    memcpy(projected, query, sizeof(query));
    indexed = mysofa_lookup(lookup, projected);
    CU_ASSERT_FATAL(indexed >= 0);
    assert_direction_preserved(query, projected);
    CU_ASSERT_DOUBLE_EQUAL((double)vector_radius(projected),
                           (double)lookup->radius_min, PROJ_EPS);
    brute = brute_force_nearest(hrtf, projected);
    CU_ASSERT_EQUAL(indexed, brute);
  }

  mysofa_lookup_free(lookup);
  mysofa_free(hrtf);
}

/*
 * 2. The nearest-point lookup and the binaural playback query must use the
 *    same projected position.
 *
 * The response returned by mysofa_getfilter_float must be exactly the
 * interpolation produced from the projected coordinate and the nearest
 * measurement reported by mysofa_lookup for that coordinate; the reported
 * coordinate therefore represents the same incidence as the acoustic
 * response. Inputs for which no incidence direction can be defined must be
 * rejected with an explicit failure result.
 */
void test_lookup_easy_projection() {
  int err = 0;
  int filterlength = 0;
  struct MYSOFA_EASY *easy;
  float grid_min, grid_max;
  float *ir_left, *ir_right;
  float *fir;
  float delay_left, delay_right, manual_delays[2];
  const float queries[][3] = {
      {100.f, 0.f, 0.f},
      {0.f, 100.f, 0.f},
      {-60.f, 80.f, 0.f},
      {15.07555f, 15.07555f, 45.2267f}, /* far, azimuth 45, elevation ~65 */
      {0.15f, 0.2f, 0.25f},             /* inside the innermost shell */
      {2.12132f, 2.12132f, 0.f}         /* inside the supported interval */
  };
  const int num_queries = (int)(sizeof(queries) / sizeof(queries[0]));
  int q;

  easy = mysofa_open(MULTI_SHELL_FILE, 48000.f, &filterlength, &err);
  CU_ASSERT_PTR_NOT_NULL_FATAL(easy);
  if (!easy)
    return;

  grid_radial_extent(easy->hrtf, &grid_min, &grid_max);
  CU_ASSERT_DOUBLE_EQUAL((double)easy->lookup->radius_min, (double)grid_min,
                         PROJ_EPS);
  CU_ASSERT_DOUBLE_EQUAL((double)easy->lookup->radius_max, (double)grid_max,
                         PROJ_EPS);

  ir_left = malloc((size_t)filterlength * sizeof(float));
  ir_right = malloc((size_t)filterlength * sizeof(float));
  fir = malloc((size_t)filterlength * easy->hrtf->R * sizeof(float));
  CU_ASSERT_PTR_NOT_NULL_FATAL(ir_left);
  CU_ASSERT_PTR_NOT_NULL_FATAL(ir_right);
  CU_ASSERT_PTR_NOT_NULL_FATAL(fir);

  for (q = 0; q < num_queries; q++) {
    float projected[3];
    float original_radius, projected_radius;
    int nearest, brute, *neighbors;
    int k;

    memcpy(projected, queries[q], sizeof(projected));
    original_radius = vector_radius(projected);

    /* Path A: the spatial index used by the playback entry point. */
    nearest = mysofa_lookup(easy->lookup, projected);
    CU_ASSERT_FATAL(nearest >= 0);
    projected_radius = vector_radius(projected);

    /* The projection rule of the lookup chain, independently derived:
     * shorten to the outer shell, lengthen to the inner shell, otherwise
     * keep the radius. */
    if (original_radius > grid_max) {
      CU_ASSERT_DOUBLE_EQUAL((double)projected_radius, (double)grid_max,
                             PROJ_EPS);
    } else if (original_radius < grid_min) {
      CU_ASSERT_DOUBLE_EQUAL((double)projected_radius, (double)grid_min,
                             PROJ_EPS);
    } else {
      CU_ASSERT_DOUBLE_EQUAL((double)projected_radius,
                             (double)original_radius, PROJ_EPS);
    }
    assert_direction_preserved(queries[q], projected);

    /* The spatial index reports the geometrically nearest measurement. */
    brute = brute_force_nearest(easy->hrtf, projected);
    CU_ASSERT_EQUAL(nearest, brute);

    /* Path B: the binaural playback query. It must consult the same lookup
     * with the same (projected) coordinate. */
    mysofa_getfilter_float(easy, queries[q][0], queries[q][1], queries[q][2],
                           ir_left, ir_right, &delay_left, &delay_right);

    neighbors = mysofa_neighborhood(easy->neighborhood, nearest);
    CU_ASSERT_PTR_NOT_NULL_FATAL(neighbors);
    mysofa_interpolate(easy->hrtf, projected, nearest, neighbors, fir,
                       manual_delays);

    /* Coordinate and acoustic response describe the same incidence: the
     * playback output equals the interpolation at the projected point. */
    for (k = 0; k < filterlength; k++) {
      CU_ASSERT_DOUBLE_EQUAL((double)ir_left[k], (double)fir[k], PROJ_EPS);
      CU_ASSERT_DOUBLE_EQUAL((double)ir_right[k],
                             (double)fir[filterlength + k], PROJ_EPS);
    }
    CU_ASSERT_DOUBLE_EQUAL((double)delay_left, (double)manual_delays[0],
                           PROJ_EPS);
    CU_ASSERT_DOUBLE_EQUAL((double)delay_right, (double)manual_delays[1],
                           PROJ_EPS);

    /* The nearest measurement carries the response of a single, well defined
     * incidence. Bypassing interpolation must return exactly that stored
     * measurement, which again is the point found above. */
    {
      float *ni_left = malloc((size_t)filterlength * sizeof(float));
      float *ni_right = malloc((size_t)filterlength * sizeof(float));
      float ni_dl = 0.f, ni_dr = 0.f;
      CU_ASSERT_PTR_NOT_NULL_FATAL(ni_left);
      CU_ASSERT_PTR_NOT_NULL_FATAL(ni_right);

      mysofa_getfilter_float_nointerp(
          easy, queries[q][0], queries[q][1], queries[q][2], ni_left,
          ni_right, &ni_dl, &ni_dr);
      for (k = 0; k < filterlength; k++) {
        CU_ASSERT_DOUBLE_EQUAL(
            (double)ni_left[k],
            (double)easy->hrtf->DataIR
                .values[(size_t)nearest * filterlength * easy->hrtf->R + k],
            PROJ_EPS);
        CU_ASSERT_DOUBLE_EQUAL(
            (double)ni_right[k],
            (double)easy->hrtf->DataIR
                .values[(size_t)nearest * filterlength * easy->hrtf->R +
                        filterlength + k],
            PROJ_EPS);
      }
      free(ni_left);
      free(ni_right);
    }
  }

  /* Incidence directions that cannot be defined must fail explicitly instead
   * of silently producing NaN coordinates or an arbitrary measurement. */
  {
    const float invalid[][3] = {{0.f, 0.f, 0.f},
                                {NAN, 1.f, 0.f},
                                {1.f, NAN, 0.f},
                                {INFINITY, 0.f, 0.f},
                                {0.f, INFINITY, 0.f}};
    const int num_invalid = (int)(sizeof(invalid) / sizeof(invalid[0]));
    int i;
    for (i = 0; i < num_invalid; i++) {
      float c[3];
      int result;
      memcpy(c, invalid[i], sizeof(c));
      result = mysofa_lookup(easy->lookup, c);
      CU_ASSERT_EQUAL(result, MYSOFA_INTERNAL_ERROR);
    }

    /* The primary degenerate case, a zero vector, must not be turned into
     * non-finite coordinates before the spatial index is consulted. */
    {
      float zero[3] = {0.f, 0.f, 0.f};
      int result = mysofa_lookup(easy->lookup, zero);
      CU_ASSERT_EQUAL(result, MYSOFA_INTERNAL_ERROR);
      CU_ASSERT_DOUBLE_EQUAL((double)zero[0], 0.0, PROJ_EPS);
      CU_ASSERT_DOUBLE_EQUAL((double)zero[1], 0.0, PROJ_EPS);
      CU_ASSERT_DOUBLE_EQUAL((double)zero[2], 0.0, PROJ_EPS);
    }
  }

  free(fir);
  free(ir_right);
  free(ir_left);
  mysofa_close(easy);
}
