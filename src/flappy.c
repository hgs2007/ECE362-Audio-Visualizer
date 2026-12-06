#include "flappy.h"

#include <math.h>
#include <string.h>

#include "pico/rand.h"
#include "pico/stdlib.h"

#define PIPE_COUNT 4 // enough pipes to fill the 64 columns with spacing to spare

const uint8_t YELLOW = RGB_MATRIX_RED | RGB_MATRIX_GREEN;
const uint8_t CYAN = RGB_MATRIX_GREEN | RGB_MATRIX_BLUE;

// layout, in matrix pixels
const int BIRD_X = 12; // column of the bird's left edge
const int BIRD_SIZE = 2; // the bird is a 2 x 2 square
const int PIPE_WIDTH = 4;
const int PIPE_GAP = 12; // rows of open space to fly through
const int PIPE_SPACING = 24; // columns from one pipe to the next
const int GAP_MARGIN = 2; // keep each gap at least this far from the top and bottom
const int GAP_MAX_JUMP = 10; // the next gap moves at most this many rows, so it stays reachable
const int COIN_SIZE = 3; // a coin is a 3 x 3 plus sign
const int COIN_LEAD = 12; // columns from a coin to the pipe after it, about halfway between pipes
const uint32_t COIN_CHANCE = 2; // 1 in 2 pipes has a coin in front of it
const int COIN_POINTS = 2; // a coin is worth two pipes

// motion, in pixels and seconds
const float START_SPEED = 12.0f; // columns per second
const float SPEED_PER_PIPE = 0.5f; // speed up a little after every pipe, coins don't change the speed
const float MAX_SPEED = 24.0f;
const float GRAVITY = 40.0f; // rows per second per second, pulls the bird down when it's quiet
const float FOLLOW_RATE = 8.0f; // how quickly the bird moves toward the height set by the whistle
const float MAX_STEP_S = 0.05f; // treat a long pause (like an LCD update) as 50 ms so nothing jumps

// whistle pitch to height: this pitch or lower holds the bird at the bottom, the high one at the top
const float PITCH_LOW_HZ = 600.0f;
const float PITCH_HIGH_HZ = 1600.0f;

const uint32_t RESTART_DELAY_US = 1500000; // wait 1.5 s after a crash before a whistle restarts

typedef struct {
    float x; // left edge, can go past either side of the screen
    int gap_top; // first open row
    bool scored; // true once the bird has passed it
    bool has_coin; // true while an uncollected coin waits in front of this pipe
    int coin_top; // top row of the coin, inside this pipe's gap so the bird can still fit through after it
} pipe_t;

static pipe_t pipes[PIPE_COUNT];
static flappy_state_t state;
static float bird_y; // top row of the bird, a float so it can move smoothly
static float bird_speed; // rows per second, positive is down
static int score; // pipes plus coins
static int pipes_passed; // sets the speed
static uint64_t last_update_us;
static uint64_t crash_time_us;
static uint8_t top_scores[FLAPPY_TOP_COUNT]; // best first, 0 for an empty place
static int rank; // place on the board for the last game, or -1

// pick a new gap near the previous one
// choose evenly among the allowed rows, because clamping a random jump would pile gaps up at the edges
static int next_gap(int previous)
{
    int lowest_top = RGB_MATRIX_HEIGHT - GAP_MARGIN - PIPE_GAP; // 32 - 2 - 12 = 18
    int low = previous - GAP_MAX_JUMP;
    int high = previous + GAP_MAX_JUMP;
    if(low < GAP_MARGIN)
    {
        low = GAP_MARGIN;
    }
    if(high > lowest_top)
    {
        high = lowest_top;
    }
    return low + (int)(get_rand_32() % (uint32_t)(high - low + 1));
}

// maybe put a coin in front of a pipe, near the top or bottom of its gap
// flying through the middle misses it, so grabbing one means flying close to the pipe
static void add_coin(pipe_t *pipe)
{
    pipe->has_coin = get_rand_32() % COIN_CHANCE == 0;
    if(get_rand_32() % 2 == 0)
    {
        pipe->coin_top = pipe->gap_top + 1; // one free row below the top pipe
    }
    else
    {
        pipe->coin_top = pipe->gap_top + PIPE_GAP - COIN_SIZE - 1; // one free row above the bottom pipe
    }
}

// line the pipes up off the right edge of the screen
static void place_pipes(void)
{
    int gap = (RGB_MATRIX_HEIGHT - PIPE_GAP) / 2; // the first gap is centered
    for(int i = 0; i < PIPE_COUNT; ++i)
    {
        pipes[i].x = RGB_MATRIX_WIDTH + i * PIPE_SPACING;
        pipes[i].gap_top = gap;
        pipes[i].scored = false;
        add_coin(&pipes[i]);
        gap = next_gap(gap);
    }
}

void flappy_reset(void)
{
    state = FLAPPY_READY;
    bird_y = (RGB_MATRIX_HEIGHT - BIRD_SIZE) / 2.0f;
    bird_speed = 0.0f;
    score = 0;
    pipes_passed = 0;
    rank = -1;
    place_pipes();
    last_update_us = time_us_64();
}

flappy_state_t flappy_state(void)
{
    return state;
}

int flappy_score(void)
{
    return score;
}

void flappy_load_top_scores(const uint8_t scores[FLAPPY_TOP_COUNT])
{
    memcpy(top_scores, scores, sizeof(top_scores));
}

const uint8_t *flappy_top_scores(void)
{
    return top_scores;
}

int flappy_rank(void)
{
    return rank;
}

// put the score on the board if it beats one of the top three, pushing the lower ones down
// a tie goes below the older score, so a place has to be beaten to take it
static void add_to_board(void)
{
    rank = -1;
    if(score == 0)
    {
        return; // don't fill the board with zeros
    }
    for(int i = 0; i < FLAPPY_TOP_COUNT; ++i)
    {
        if(score > top_scores[i])
        {
            for(int j = FLAPPY_TOP_COUNT - 1; j > i; --j)
            {
                top_scores[j] = top_scores[j - 1];
            }
            top_scores[i] = score;
            rank = i;
            return;
        }
    }
}

// map the whistle pitch to a row, using a log scale so each musical step moves the bird the same amount
static float pitch_to_row(float pitch_hz)
{
    float position = logf(pitch_hz / PITCH_LOW_HZ) / logf(PITCH_HIGH_HZ / PITCH_LOW_HZ); // 0 low, 1 high
    if(position < 0.0f)
    {
        position = 0.0f;
    }
    else if(position > 1.0f)
    {
        position = 1.0f;
    }
    return (1.0f - position) * (RGB_MATRIX_HEIGHT - BIRD_SIZE); // high pitch means a small row, near the top
}

// whistling pulls the bird toward its pitch, silence lets it fall
static void move_bird(bool whistling, float pitch_hz, float step_s)
{
    if(whistling)
    {
        float follow = FOLLOW_RATE * step_s; // fraction of the distance to cover this step
        if(follow > 1.0f)
        {
            follow = 1.0f;
        }
        bird_y += (pitch_to_row(pitch_hz) - bird_y) * follow;
        bird_speed = 0.0f; // start falling from rest when the whistle stops
    }
    else
    {
        bird_speed += GRAVITY * step_s;
        bird_y += bird_speed * step_s;
    }
    if(bird_y < 0.0f)
    {
        bird_y = 0.0f; // the top edge is a ceiling, not a crash
    }
}

// true if the bird's square overlaps a pipe outside its gap, or hits the bottom
static bool bird_crashed(void)
{
    int top = (int)(bird_y + 0.5f);
    int bottom = top + BIRD_SIZE - 1;
    if(bottom >= RGB_MATRIX_HEIGHT)
    {
        return true;
    }
    for(int i = 0; i < PIPE_COUNT; ++i)
    {
        int left = (int)floorf(pipes[i].x);
        bool same_columns = left < BIRD_X + BIRD_SIZE && left + PIPE_WIDTH > BIRD_X;
        bool outside_gap = top < pipes[i].gap_top || bottom >= pipes[i].gap_top + PIPE_GAP;
        if(same_columns && outside_gap)
        {
            return true;
        }
    }
    return false;
}

// add points without going past the most one EEPROM byte can save
static void add_points(int points)
{
    score += points;
    if(score > FLAPPY_MAX_SCORE)
    {
        score = FLAPPY_MAX_SCORE;
    }
}

// left column of the coin in front of a pipe
static int coin_left(const pipe_t *pipe)
{
    return (int)floorf(pipe->x) - COIN_LEAD;
}

// collect any coin the bird's square touches, return true if it got one
static bool grab_coins(void)
{
    int top = (int)(bird_y + 0.5f);
    bool grabbed = false;
    for(int i = 0; i < PIPE_COUNT; ++i)
    {
        int left = coin_left(&pipes[i]);
        bool same_columns = left < BIRD_X + BIRD_SIZE && left + COIN_SIZE > BIRD_X;
        bool same_rows = pipes[i].coin_top < top + BIRD_SIZE && pipes[i].coin_top + COIN_SIZE > top;
        if(pipes[i].has_coin && same_columns && same_rows)
        {
            pipes[i].has_coin = false;
            add_points(COIN_POINTS);
            grabbed = true;
        }
    }
    return grabbed;
}

// slide the pipes left, recycle the ones that leave the screen, and count the ones we passed
static bool move_pipes(float step_s)
{
    float speed = START_SPEED + pipes_passed * SPEED_PER_PIPE;
    if(speed > MAX_SPEED)
    {
        speed = MAX_SPEED;
    }
    float rightmost = pipes[0].x;
    int rightmost_gap = pipes[0].gap_top;
    for(int i = 0; i < PIPE_COUNT; ++i)
    {
        pipes[i].x -= speed * step_s;
        if(pipes[i].x > rightmost)
        {
            rightmost = pipes[i].x;
            rightmost_gap = pipes[i].gap_top;
        }
    }

    bool scored = false;
    for(int i = 0; i < PIPE_COUNT; ++i)
    {
        if(!pipes[i].scored && pipes[i].x + PIPE_WIDTH <= BIRD_X)
        {
            pipes[i].scored = true;
            pipes_passed++;
            add_points(1);
            scored = true;
        }
        if(pipes[i].x + PIPE_WIDTH < 0.0f) // fully off the left edge, so move it behind the last pipe
        {
            pipes[i].x = rightmost + PIPE_SPACING;
            pipes[i].gap_top = next_gap(rightmost_gap);
            pipes[i].scored = false;
            add_coin(&pipes[i]);
            rightmost = pipes[i].x;
            rightmost_gap = pipes[i].gap_top;
        }
    }
    return scored;
}

flappy_event_t flappy_update(bool whistling, float pitch_hz)
{
    uint64_t now = time_us_64();
    float step_s = (now - last_update_us) / 1e6f; // seconds since the last update
    last_update_us = now;
    if(step_s > MAX_STEP_S)
    {
        step_s = MAX_STEP_S;
    }

    if(state == FLAPPY_READY)
    {
        if(!whistling)
        {
            return FLAPPY_NOTHING; // keep hovering until someone whistles
        }
        state = FLAPPY_PLAYING;
        return FLAPPY_STARTED;
    }
    if(state == FLAPPY_OVER)
    {
        if(whistling && now - crash_time_us >= RESTART_DELAY_US)
        {
            flappy_reset();
            state = FLAPPY_PLAYING;
            return FLAPPY_STARTED;
        }
        return FLAPPY_NOTHING; // freeze the crash on screen
    }

    move_bird(whistling, pitch_hz, step_s);
    bool scored = move_pipes(step_s);
    if(grab_coins())
    {
        scored = true;
    }
    if(bird_crashed())
    {
        state = FLAPPY_OVER;
        crash_time_us = now;
        add_to_board();
        return FLAPPY_CRASHED;
    }
    return scored ? FLAPPY_SCORED : FLAPPY_NOTHING;
}

void flappy_draw(uint8_t pixels[][RGB_MATRIX_WIDTH])
{
    // pipes are green everywhere except their gap
    for(int i = 0; i < PIPE_COUNT; ++i)
    {
        int left = (int)floorf(pipes[i].x);
        for(int x = left; x < left + PIPE_WIDTH; ++x)
        {
            if(x < 0 || x >= RGB_MATRIX_WIDTH)
            {
                continue; // this part of the pipe is off the screen
            }
            for(int row = 0; row < RGB_MATRIX_HEIGHT; ++row)
            {
                if(row < pipes[i].gap_top || row >= pipes[i].gap_top + PIPE_GAP)
                {
                    pixels[row][x] = RGB_MATRIX_GREEN;
                }
            }
        }
    }

    // coins are cyan plus signs, and they're drawn before the bird so the bird stays on top
    for(int i = 0; i < PIPE_COUNT; ++i)
    {
        if(!pipes[i].has_coin)
        {
            continue;
        }
        int left = coin_left(&pipes[i]);
        for(int r = 0; r < COIN_SIZE; ++r)
        {
            for(int c = 0; c < COIN_SIZE; ++c)
            {
                int x = left + c;
                bool corner = (r != 1) && (c != 1); // leave the corners off to make a plus sign
                if(!corner && x >= 0 && x < RGB_MATRIX_WIDTH)
                {
                    pixels[pipes[i].coin_top + r][x] = CYAN;
                }
            }
        }
    }

    // the bird is yellow while flying and turns red after a crash
    uint8_t bird_color = state == FLAPPY_OVER ? RGB_MATRIX_RED : YELLOW;
    int top = (int)(bird_y + 0.5f);
    for(int row = top; row < top + BIRD_SIZE; ++row)
    {
        if(row < 0 || row >= RGB_MATRIX_HEIGHT)
        {
            continue;
        }
        for(int x = BIRD_X; x < BIRD_X + BIRD_SIZE; ++x)
        {
            pixels[row][x] = bird_color;
        }
    }
}
