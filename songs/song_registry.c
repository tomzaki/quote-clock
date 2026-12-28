#include "song_registry.h"
#include "song_mardy_bum.h"    // SONG_MARDY_BUM
#include "song_song2.h"        // SONG_SONG2
#include "song_oot_theme.h"    // SONG_OOT_THEME
#include "song_oot_kakariko.h" // SONG_OOT_KAKARIKO
#include "song_wnstl.h"        // SONG_WNSTL

const song_entry_t SONG_LIST[] = {
    { "Mardy Bum",                  &SONG_MARDY_BUM    },
    { "Song 2",                     &SONG_SONG2        },
    { "Ocarina of Time Theme",      &SONG_OOT_THEME    },
    { "Kakariko Village",           &SONG_OOT_KAKARIKO },
    { "We're No Strangers to Love", &SONG_WNSTL        },
};

const size_t SONG_COUNT = sizeof(SONG_LIST) / sizeof(SONG_LIST[0]);