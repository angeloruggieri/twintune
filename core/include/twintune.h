/* Twintune engine - C API, usable from any language. All strings are UTF-8.
 * Pointers inside tt_track / tt_pair arrays stay valid until the next tt_scan, tt_analyse or
 * tt_close on the same engine. One scan at a time per engine. While it runs, other threads may call
 * tt_cancel, tt_ignore, tt_automark, tt_file_moved, tt_write_tags and tt_unchanged. SPDX-License-Identifier: MIT */
#ifndef TWINTUNE_H
#define TWINTUNE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct tt_engine tt_engine;

typedef struct {
    int64_t id, size, mtime;
    const char *path, *format, *error;           /* error is empty when the analysis succeeded */
    const char *artist, *title, *album, *year, *track, *genre, *comment;
    double duration;
    int32_t sample_rate, channels, bitrate, bits, clicks, group;
    int32_t origin;                              /* kbit/s it was probably re-encoded from, 0 = nothing suspicious */
    float clipping, silence, abs_mean, abs_max, max_freq, rating;
    uint8_t lossless, transcode, ready;          /* ready 0 = not analysed yet, only in partial results */
    uint8_t spectrum[48];
} tt_track;

typedef struct {
    int32_t a, b;
    float content, precise, tags;                /* -1 = not computed; tags is always computed */
    float speed;                                 /* 1.03 = b is the same recording as a, 3% faster */
    float offset;                                /* seconds: moment x of b is moment offset + x * speed of a */
    int32_t repitched;                           /* 1 = same recording and speed, in another key */
} tt_pair;
typedef struct { int32_t group, track, pair; } tt_row;                    /* pair -1 = reference */

typedef struct {
    int32_t use_content, use_precise, use_tags, use_duration, use_speed;
    float content, precise, tags, duration_pct;
    int32_t threads;                             /* 0 = all cores */
} tt_options;

typedef struct { const char *path; int32_t group; } tt_root;  /* same non-zero group = not compared */

/* stage: 0 listing files, 1 analysing, 2 comparing. */
typedef void (*tt_progress)(void *ctx, int32_t stage, int64_t done, int64_t total, const char *file);

/* Results so far, sent every few seconds from a thread of the engine while tt_scan or tt_analyse is
 * still analysing. The arrays are valid only during the call. `tracks` always lists every file found, in
 * the final order: an index means the same song in all the partial results and in the final one. */
typedef void (*tt_partial)(void *ctx, const tt_track *tracks, int32_t count, const tt_pair *pairs, int32_t pair_count);

tt_engine *tt_open(const char *cache_file, char *error, int32_t error_size);
void tt_close(tt_engine *);
void tt_default_options(tt_options *);
void tt_set_partial(tt_engine *, tt_partial, void *ctx);   /* set before a scan; NULL = no partial results */

/* Return 1 when finished, 0 when cancelled. */
int32_t tt_scan(tt_engine *, const tt_root *roots, int32_t count, const tt_options *, tt_progress, void *ctx);
int32_t tt_analyse(tt_engine *, const tt_root *roots, int32_t count, const tt_options *, tt_progress, void *ctx);
void tt_cancel(tt_engine *);

int32_t tt_track_count(const tt_engine *);
const tt_track *tt_tracks(const tt_engine *);
int32_t tt_pair_count(const tt_engine *);
const tt_pair *tt_pairs(const tt_engine *);
int32_t tt_row_count(const tt_engine *);
const tt_row *tt_rows(const tt_engine *);

void tt_ignore(tt_engine *, int64_t id_a, int64_t id_b);
int64_t tt_ignore_count(tt_engine *);
void tt_clear_ignores(tt_engine *);
int64_t tt_cache_count(tt_engine *);
int64_t tt_cache_bytes(tt_engine *);
void tt_clear_cache(tt_engine *);                /* keeps the ignored pairs */
int64_t tt_prune_cache(tt_engine *);             /* forgets files that no longer exist */
void tt_file_moved(tt_engine *, const char *old_path, const char *new_path);   /* keeps its analysis */

/* 1 when the file on disk is still the one that was analysed (same size and date). */
int32_t tt_unchanged(const tt_track *);

enum { TT_BY_FOLDER, TT_BY_FORMAT, TT_BY_RATING, TT_BY_BITRATE, TT_BY_DURATION, TT_BY_SIZE,
       TT_BY_OLDEST, TT_BY_NEWEST, TT_BY_SAMPLE_RATE, TT_BY_TAGS };
typedef struct {
    float content, precise, tags;                /* <0 disables the method */
    const char *const *folders; int32_t folder_count;     /* best first */
    const char *const *formats; int32_t format_count;     /* best first, e.g. "flac" */
    const int32_t *priorities; int32_t priority_count;
} tt_automark_options;
/* Works on the latest results, partial or final. skip (may be NULL) flags tracks already gone; it and
 * marks hold `count` bytes, one per track. Returns 0, without marking, when count is not the current one. */
int32_t tt_automark(tt_engine *, const tt_automark_options *, const uint8_t *skip, uint8_t *marks, int32_t count);

/* Tags: order artist, title, album, year, track, genre, comment. */
int32_t tt_write_tags(tt_engine *, int64_t id, const char *path, const char *const tags[7], char *error, int32_t error_size);

/* dB values, column major (width * height floats); release with tt_free. */
float *tt_spectrogram(const char *path, int32_t fft_size, int32_t width, int32_t *out_width, int32_t *out_height,
                      int32_t *out_rate, double *out_duration, char *error, int32_t error_size);
void tt_free(void *);
int32_t tt_has_ffmpeg(void);

#ifdef __cplusplus
}
#endif
#endif
