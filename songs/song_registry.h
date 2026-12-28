#pragma once
#include <stdint.h>
#include "song_types.h"

typedef struct {
    const char   *name;
    const song_t *song;
} song_entry_t;

extern const song_entry_t SONG_LIST[];
extern const size_t       SONG_COUNT;