/*
 * shared.c
 *
 * Shared query sessions.
 *
 * The processing result of a SOFA data source (parsing, resampling to the
 * requested output sampling rate, optional loudness normalization, cartesian
 * conversion, kd-tree construction and neighbourhood table) is expensive and
 * purely read-only afterwards.  Instead of repeating it for every playback
 * client, the result is stored once per (data source, output sampling rate,
 * processing parameters) and shared by all clients through a reference count.
 *
 * Every client still gets its own struct MYSOFA_EASY with a private FIR
 * scratch buffer, so binaural queries of different clients do not interfere.
 * Closing one client only drops its reference; the shared resources are freed
 * after the last reference is gone.  Results for different output sampling
 * rates are distinct registry entries and therefore never mix.
 */

#include "mysofa.h"
#include "mysofa_export.h"
#include "shared.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
static SRWLOCK shared_registry_lock = SRWLOCK_INIT;
static void shared_lock(void) { AcquireSRWLockExclusive(&shared_registry_lock); }
static void shared_unlock(void) {
  ReleaseSRWLockExclusive(&shared_registry_lock);
}
#else
#include <pthread.h>
static pthread_mutex_t shared_registry_lock = PTHREAD_MUTEX_INITIALIZER;
static void shared_lock(void) { pthread_mutex_lock(&shared_registry_lock); }
static void shared_unlock(void) { pthread_mutex_unlock(&shared_registry_lock); }
#endif

/* Results that are currently referenced by at least one session. */
static struct MYSOFA_SHARED *shared_registry = NULL;

/*
 * FNV-1a content hash over the in-memory SOFA data.  Together with the size it
 * identifies an in-memory data source without keeping a borrowed pointer to
 * the caller's buffer.
 */
static uint64_t shared_data_hash(const char *data, size_t size) {
  uint64_t hash = 1469598103934665603ULL;
  size_t i;
  for (i = 0; i < size; i++) {
    hash ^= (uint64_t)(unsigned char)data[i];
    hash *= 1099511628211ULL;
  }
  return hash;
}

static void shared_destroy(struct MYSOFA_SHARED *shared) {
  if (!shared)
    return;
  if (shared->neighborhood)
    mysofa_neighborhood_free(shared->neighborhood);
  if (shared->lookup)
    mysofa_lookup_free(shared->lookup);
  if (shared->hrtf)
    mysofa_free(shared->hrtf);
  free(shared->filename);
  free(shared);
}

static int shared_filenames_equal(const char *a, const char *b) {
  if (a == b)
    return 1;
  if (a == NULL || b == NULL)
    return 0;
  return strcmp(a, b) == 0;
}

static char *shared_strdup(const char *str) {
  size_t size = strlen(str) + 1;
  char *copy = (char *)malloc(size);
  if (copy)
    memcpy(copy, str, size);
  return copy;
}

static int shared_same_source(const struct MYSOFA_SHARED *shared,
                              const char *filename, uint64_t data_hash,
                              size_t size, int is_data) {
  if (shared->is_data != is_data)
    return 0;
  if (is_data)
    return shared->data_hash == data_hash && shared->size == size;
  return shared_filenames_equal(shared->filename, filename);
}

static int shared_same_parameters(const struct MYSOFA_SHARED *shared,
                                  float samplerate, bool norm,
                                  float angle_step, float radius_step) {
  return shared->samplerate == samplerate && shared->norm == norm &&
         shared->angle_step == angle_step &&
         shared->radius_step == radius_step;
}

/* Must be called with the registry lock held. */
static struct MYSOFA_SHARED *shared_find(const char *filename,
                                         uint64_t data_hash, size_t size,
                                         int is_data, float samplerate,
                                         bool norm, float angle_step,
                                         float radius_step) {
  struct MYSOFA_SHARED *p = shared_registry;
  while (p) {
    if (shared_same_source(p, filename, data_hash, size, is_data) &&
        shared_same_parameters(p, samplerate, norm, angle_step, radius_step))
      return p;
    p = p->next;
  }
  return NULL;
}

/* Must be called with the registry lock held. */
static void shared_unlink(struct MYSOFA_SHARED *shared) {
  struct MYSOFA_SHARED **p = &shared_registry;
  while (*p) {
    if (*p == shared) {
      *p = shared->next;
      shared->next = NULL;
      shared->registered = 0;
      return;
    }
    p = &(*p)->next;
  }
}

size_t mysofa_shared_count(void) {
  struct MYSOFA_SHARED *p;
  size_t count = 0;

  shared_lock();
  for (p = shared_registry; p; p = p->next)
    count++;
  shared_unlock();
  return count;
}

struct MYSOFA_SHARED *mysofa_shared_create(struct MYSOFA_HRTF *hrtf,
                                           float samplerate,
                                           int *filterlength, int *err,
                                           bool norm, float angle_step,
                                           float radius_step) {
  struct MYSOFA_SHARED *shared;

  if (!hrtf)
    return NULL;

  shared = (struct MYSOFA_SHARED *)calloc(1, sizeof(struct MYSOFA_SHARED));
  if (!shared) {
    *err = MYSOFA_NO_MEMORY;
    mysofa_free(hrtf);
    return NULL;
  }
  shared->hrtf = hrtf;
  /* the caller's reference; the registry itself holds no extra reference */
  shared->references = 1;
  shared->samplerate = samplerate;
  shared->norm = norm;
  shared->angle_step = angle_step;
  shared->radius_step = radius_step;

  *err = mysofa_check(shared->hrtf);
  if (*err != MYSOFA_OK) {
    shared_destroy(shared);
    return NULL;
  }

  *err = mysofa_resample(shared->hrtf, samplerate);
  if (*err != MYSOFA_OK) {
    shared_destroy(shared);
    return NULL;
  }

  if (norm)
    mysofa_loudness(shared->hrtf);

  mysofa_tocartesian(shared->hrtf);

  if (shared->hrtf->SourcePosition.elements !=
      shared->hrtf->C * shared->hrtf->M) {
    *err = MYSOFA_INVALID_FORMAT;
    shared_destroy(shared);
    return NULL;
  }

  shared->lookup = mysofa_lookup_init(shared->hrtf);
  if (shared->lookup == NULL) {
    *err = MYSOFA_INTERNAL_ERROR;
    shared_destroy(shared);
    return NULL;
  }

  shared->neighborhood = mysofa_neighborhood_init_withstepdefine(
      shared->hrtf, shared->lookup, angle_step, radius_step);
  if (shared->neighborhood == NULL) {
    *err = MYSOFA_NO_MEMORY;
    shared_destroy(shared);
    return NULL;
  }

  if (filterlength)
    *filterlength = shared->hrtf->N;
  *err = MYSOFA_OK;
  return shared;
}

/*
 * Register a freshly created processing result (or adopt an identical result
 * that another thread registered in the meantime).  Returns a reference that
 * belongs to the caller.
 */
static struct MYSOFA_SHARED *shared_publish(struct MYSOFA_SHARED *shared,
                                            const char *filename,
                                            uint64_t data_hash, size_t size,
                                            int is_data, float samplerate,
                                            bool norm, float angle_step,
                                            float radius_step,
                                            int *filterlength, int *err) {
  struct MYSOFA_SHARED *existing;

  shared->is_data = is_data;
  shared->data_hash = data_hash;
  shared->size = size;
  if (filename != NULL) {
    shared->filename = shared_strdup(filename);
    if (shared->filename == NULL) {
      shared_destroy(shared);
      *err = MYSOFA_NO_MEMORY;
      return NULL;
    }
  }

  shared_lock();
  existing = shared_find(filename, data_hash, size, is_data, samplerate, norm,
                         angle_step, radius_step);
  if (existing) {
    existing->references++;
    shared_unlock();
    shared_destroy(shared);
    if (filterlength)
      *filterlength = existing->hrtf->N;
    *err = MYSOFA_OK;
    return existing;
  }

  shared->registered = 1;
  shared->next = shared_registry;
  shared_registry = shared;
  shared_unlock();

  if (filterlength)
    *filterlength = shared->hrtf->N;
  *err = MYSOFA_OK;
  return shared;
}

struct MYSOFA_SHARED *mysofa_shared_ref_file(const char *filename,
                                             float samplerate,
                                             int *filterlength, int *err,
                                             bool norm, float angle_step,
                                             float radius_step) {
  struct MYSOFA_SHARED *shared;
  struct MYSOFA_HRTF *hrtf;

  if (!err)
    return NULL;

  shared_lock();
  shared = shared_find(filename, 0, 0, 0, samplerate, norm, angle_step,
                       radius_step);
  if (shared) {
    shared->references++;
    shared_unlock();
    if (filterlength)
      *filterlength = shared->hrtf->N;
    *err = MYSOFA_OK;
    return shared;
  }
  shared_unlock();

  hrtf = mysofa_load(filename, err);
  if (!hrtf)
    return NULL;

  shared = mysofa_shared_create(hrtf, samplerate, filterlength, err, norm,
                                angle_step, radius_step);
  if (!shared)
    return NULL;

  return shared_publish(shared, filename, 0, 0, 0, samplerate, norm,
                        angle_step, radius_step, filterlength, err);
}

struct MYSOFA_SHARED *mysofa_shared_ref_data(const char *data, size_t size,
                                             float samplerate,
                                             int *filterlength, int *err,
                                             bool norm, float angle_step,
                                             float radius_step) {
  struct MYSOFA_SHARED *shared;
  struct MYSOFA_HRTF *hrtf;
  uint64_t data_hash;

  if (!err || data == NULL)
    return NULL;

  data_hash = shared_data_hash(data, size);

  shared_lock();
  shared = shared_find(NULL, data_hash, size, 1, samplerate, norm, angle_step,
                       radius_step);
  if (shared) {
    shared->references++;
    shared_unlock();
    if (filterlength)
      *filterlength = shared->hrtf->N;
    *err = MYSOFA_OK;
    return shared;
  }
  shared_unlock();

  hrtf = mysofa_load_data(data, size, err);
  if (!hrtf)
    return NULL;

  shared = mysofa_shared_create(hrtf, samplerate, filterlength, err, norm,
                                angle_step, radius_step);
  if (!shared)
    return NULL;

  return shared_publish(shared, NULL, data_hash, size, 1, samplerate, norm,
                        angle_step, radius_step, filterlength, err);
}

void mysofa_shared_unref(struct MYSOFA_SHARED *shared) {
  int last = 0;

  if (!shared)
    return;

  shared_lock();
  if (shared->references > 0)
    shared->references--;
  if (shared->references == 0) {
    if (shared->registered)
      shared_unlink(shared);
    last = 1;
  }
  shared_unlock();

  if (last)
    shared_destroy(shared);
}

struct MYSOFA_EASY *mysofa_easy_from_shared(struct MYSOFA_SHARED *shared,
                                            int *filterlength, int *err) {
  struct MYSOFA_EASY *easy;
  float *fir;
  size_t samples;

  if (!err)
    return NULL;

  if (!shared || !shared->hrtf || !shared->lookup) {
    *err = MYSOFA_INTERNAL_ERROR;
    return NULL;
  }

  easy = (struct MYSOFA_EASY *)calloc(1, sizeof(struct MYSOFA_EASY));
  if (!easy) {
    *err = MYSOFA_NO_MEMORY;
    return NULL;
  }

  samples = (size_t)shared->hrtf->N * (size_t)shared->hrtf->R;
  fir = (float *)malloc(samples * sizeof(float));
  if (!fir) {
    free(easy);
    *err = MYSOFA_NO_MEMORY;
    return NULL;
  }

  /*
   * The handle borrows the read-only processing result and owns only its
   * private FIR scratch buffer.  It takes its own reference, so the shared
   * resources stay alive until the last session is closed.
   */
  easy->hrtf = shared->hrtf;
  easy->lookup = shared->lookup;
  easy->neighborhood = shared->neighborhood;
  easy->fir = fir;
  easy->shared = shared;

  shared_lock();
  shared->references++;
  shared_unlock();

  if (filterlength)
    *filterlength = shared->hrtf->N;
  *err = MYSOFA_OK;
  return easy;
}
