#ifndef EEPROM_H
#define EEPROM_H

#include <stdbool.h>
#include <stdint.h>

#define VIEW_COUNT 3 // saved views are 0 (Waveform), 1 (Spectrum), and 2 (Game)
#define SENSITIVITY_LEVEL_COUNT 3 // saved levels are 0 (Low), 1 (Medium), and 2 (High)
#define SENSITIVITY_DEFAULT 1 // Medium, used when nothing valid is saved

// set up SDA, SCL, and the I2C clock
void eeprom_init(void);
// fill the three choices through the pointers, return true for a valid saved view
bool eeprom_load_choices(uint8_t *view, bool *band_mix_on, uint8_t *sensitivity);
// fill in the game's top scores, best first, with 0 for an empty place or a failed read
void eeprom_load_top_scores(uint8_t *scores, int count);
// each save returns true once the byte reads back correctly
bool eeprom_save_view(uint8_t view);
bool eeprom_save_sensitivity(uint8_t sensitivity);
bool eeprom_save_color(bool band_mix_on);
bool eeprom_save_top_scores(const uint8_t *scores, int count);

#endif
