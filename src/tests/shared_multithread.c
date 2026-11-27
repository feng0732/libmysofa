/*
 * shared_multithread.c
 *
 * Concurrency test for the shared query sessions.
 *
 * Several threads behave like independent playback clients: they open shared
 * sessions for the same SOFA file at the same output sampling rate, run
 * binaural queries, and close their sessions again.  The threads must end up
 * sharing a single processing result (per sampling rate), a closing client
 * must not disturb the others, and the last close must release everything.
 */

#include "../hrtf/mysofa.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CLIENTS (12)
#define ROUNDS (8)
/* filter length of tests/tester.sofa; the test asserts it below */
#define SAMPLES 256

static int failed = 0;

static float expected_delay_left;
static float expected_delay_right;
static float expected_left[SAMPLES];
static float expected_right[SAMPLES];

/* Small deterministic PRNG, so the test does not depend on rand_r(). */
static unsigned next_random(unsigned *state) {
  *state = *state * 1103515245u + 12345u;
  return (*state >> 16) & 0x7fffu;
}

static void *client(void *arg) {
  int round;
  unsigned seed = (unsigned)(size_t)arg * 2654435761u + 1u;

  for (round = 0; round < ROUNDS; round++) {
    int err = 0;
    int filterlength = 0;
    int i;
    float left[SAMPLES];
    float right[SAMPLES];
    float delayLeft, delayRight;
    struct MYSOFA_EASY *easy;

    easy = mysofa_open_shared("tests/tester.sofa", 48000., &filterlength, &err);
    if (!easy || err != MYSOFA_OK) {
      failed = 1;
      return NULL;
    }
    if (easy->shared == NULL) {
      failed = 1;
      mysofa_close(easy);
      return NULL;
    }

    for (i = 0; i < 8; i++) {
      /* a deterministic but thread-specific sequence of queries in spherical
       * coordinates (azimuth, elevation, radius) */
      float azimuth = (float)(next_random(&seed) % 3600) / 10.f;
      float elevation = (float)(next_random(&seed) % 1800) / 10.f - 90.f;
      float c[3];
      c[0] = azimuth;
      c[1] = elevation;
      c[2] = 1.f;
      mysofa_s2c(c);
      mysofa_getfilter_float(easy, c[0], c[1], c[2], left, right, &delayLeft,
                             &delayRight);
      if (!isfinite(delayLeft) || !isfinite(delayRight)) {
        failed = 1;
        break;
      }
    }

    /* the same query must always give the same result for this client, and
     * it must match the reference computed before the threads started, so
     * that other clients' queries cannot leak into this client's output */
    {
      float left2[SAMPLES];
      float right2[SAMPLES];
      float dl2, dr2;
      mysofa_getfilter_float(easy, 1.f, 0.f, 0.f, left2, right2, &dl2, &dr2);
      if (fabs(dl2 - expected_delay_left) > 1e-6 ||
          fabs(dr2 - expected_delay_right) > 1e-6) {
        failed = 1;
        break;
      }
      for (i = 0; i < SAMPLES; i++) {
        if (fabs(left2[i] - expected_left[i]) > 1e-6 ||
            fabs(right2[i] - expected_right[i]) > 1e-6) {
          failed = 1;
          break;
        }
      }
    }

    mysofa_close(easy);
  }
  return NULL;
}

int main() {
  int err = 0;
  int filterlength = 0;
  struct MYSOFA_EASY *probe;
  pthread_t threads[CLIENTS];
  int t;

  /* reference delays of the canonical frontal query */
  probe = mysofa_open_shared("tests/tester.sofa", 48000., &filterlength, &err);
  if (!probe) {
    abort();
  }
  if (filterlength > SAMPLES) {
    fprintf(stderr, "filter length %d exceeds test buffer\n", filterlength);
    abort();
  }
  {
    float left[SAMPLES];
    float right[SAMPLES];
    mysofa_getfilter_float(probe, 1.f, 0.f, 0.f, left, right,
                           &expected_delay_left, &expected_delay_right);
    memcpy(expected_left, left, sizeof(expected_left));
    memcpy(expected_right, right, sizeof(expected_right));
  }
  mysofa_close(probe);

  for (t = 0; t < CLIENTS; t++) {
    if (pthread_create(threads + t, NULL, client, (void *)(size_t)t))
      abort();
  }
  for (t = 0; t < CLIENTS; t++) {
    if (pthread_join(threads[t], NULL))
      abort();
  }

  if (mysofa_shared_sessions() != 0) {
    fprintf(stderr, "shared sessions still alive: %d\n",
            mysofa_shared_sessions());
    abort();
  }
  if (failed) {
    fprintf(stderr, "client failure\n");
    abort();
  }

  printf("ALL GOOD\n");
  return 0;
}
