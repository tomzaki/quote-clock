#pragma once

#include <stdbool.h>
#include "buttons.h"

typedef enum {
    MENU_STATE_CLOSED = 0,
    MENU_STATE_LIST,
    MENU_STATE_EDIT
} menu_state_t;

bool menu_is_open(void);
void menu_open(void);

// Discards unsaved changes and closes the menu
void menu_cancel(void); 

// Feed a button event to the menu.
// Returns true when the menu closes and the caller should redraw the quote screen.
bool menu_handle_event(btn_event_t ev);