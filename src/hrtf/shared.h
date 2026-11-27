/*
 * shared.h
 *
 * Internal interface of the shared query sessions.
 *
 * A shared query session holds the read-only processing result of a SOFA
 * data source for one output sampling rate: the loaded (and optionally
 * resampled / normalized) HRTF, the kd-tree based spatial index and the
 * precomputed neighbourhood table.  The result is reference counted and can
 * be used by any number of independent client handles (struct MYSOFA_EASY)
 * in parallel.  Every client handle owns its own binaural scratch buffer, so
 * the filter/delay output of one client never interferes with another one.
 *
 * This header is internal to the library; it is not installed.
 */

#ifndef MYSOFA_SHARED_H_INCLUDED
#define MYSOFA_SHARED_H_INCLUDED

#include "mysofa.h"

struct MYSOFA_SHARED {
  /* registry linkage (only used for registered, i.e. reusable results) */
  struct MYSOFA_SHARED *next;

  /* read-only processing result, shared by all client handles */
  struct MYSOFA_HRTF *hrtf;
  struct MYSOFA_LOOKUP *lookup;
  struct MYSOFA_NEIGHBORHOOD *neighborhood;

  /* number of live references (client handles plus pending opens) */
  int references;

  /* non-zero if this result is reachable through the registry */
  int registered;

  /* identity of the data source, used to reuse the processing result */
  int is_data;       /* 0: filename based, 1: in-memory data based */
  char *filename;    /* owned copy, NULL for data based results */
  uint64_t data_hash;/* content hash of the in-memory data, if is_data */
  size_t size;       /* size of the in-memory data */

  /* parameters that determine the processing result */
  float samplerate;
  bool norm;
  float angle_step;
  float radius_step;
};

/*
 * Turn a freshly loaded HRTF into a shareable processing result.  On success
 * the returned result owns the HRTF and holds one reference.  On failure the
 * HRTF is freed and NULL is returned.  The result is not registered, i.e. it
 * is not shared with other callers until it is inserted into the registry.
 */
struct MYSOFA_SHARED *mysofa_shared_create(struct MYSOFA_HRTF *hrtf,
                                           float samplerate,
                                           int *filterlength, int *err,
                                           bool norm, float angle_step,
                                           float radius_step);

/*
 * Obtain a reference to the processing result for the given data source and
 * parameters.  If an identical result is already alive, its reference count
 * is incremented and the existing (already processed) result is returned.
 * Otherwise the file/data is loaded and processed.  Thread-safe.
 *
 * A borrowed reference to in-memory data is compared by address and size: the
 * caller must keep the buffer alive and unchanged for as long as any session
 * that was opened from it is alive.
 */
struct MYSOFA_SHARED *mysofa_shared_ref_file(const char *filename,
                                             float samplerate,
                                             int *filterlength, int *err,
                                             bool norm, float angle_step,
                                             float radius_step);
struct MYSOFA_SHARED *mysofa_shared_ref_data(const char *data, size_t size,
                                             float samplerate,
                                             int *filterlength, int *err,
                                             bool norm, float angle_step,
                                             float radius_step);

/*
 * Drop one reference.  The processing result (and thereby all shared
 * resources) is freed as soon as the last reference is gone.  Thread-safe.
 */
void mysofa_shared_unref(struct MYSOFA_SHARED *shared);

/*
 * Create an independent client handle borrowing the given processing result.
 * The handle takes its own reference on the result.  The caller keeps the
 * reference it passed in and has to release it with mysofa_shared_unref().
 */
struct MYSOFA_EASY *mysofa_easy_from_shared(struct MYSOFA_SHARED *shared,
                                            int *filterlength, int *err);

/* Number of registered processing results; only used by the tests. */
size_t mysofa_shared_count(void);

#endif /* MYSOFA_SHARED_H_INCLUDED */
