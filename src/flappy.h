#ifndef FLAPPY_H
#define FLAPPY_H

#include <stdbool.h>
#include <stdint.h>

#include "rgb_matrix.h"

#define FLAPPY_MAX_SCORE 254 // each saved score fits in one EEPROM byte, and 0xFF means blank
#define FLAPPY_TOP_COUNT 3 // the scoreboard keeps the three best scores

typedef enum {
    FLAPPY_READY, // the bird waits in the middle until someone whistles
    FLAPPY_PLAYING,
    FLAPPY_OVER, // crashed, a whistle starts a new game after a short pause
} flappy_state_t;

// what happened during one update, so main knows when to refresh the LCD or save a high score
typedef enum {
    FLAPPY_NOTHING,
    FLAPPY_STARTED,
    FLAPPY_SCORED,
    FLAPPY_CRASHED,
} flappy_event_t;

// go back to the waiting screen
void flappy_reset(void);
// move the game forward, whistling is true while a clear whistle is heard at pitch_hz
flappy_event_t flappy_update(bool whistling, float pitch_hz);
// draw the pipes, the coins, and the bird into the picture
void flappy_draw(uint8_t pixels[][RGB_MATRIX_WIDTH]);
flappy_state_t flappy_state(void);
int flappy_score(void);
// set the scoreboard from saved scores, best first
void flappy_load_top_scores(const uint8_t scores[FLAPPY_TOP_COUNT]);
// the scoreboard, best first, with 0 for an empty place
const uint8_t *flappy_top_scores(void);
// place on the scoreboard for the game that just ended, 0 is first, -1 if it didn't make the board
int flappy_rank(void);

#endif
