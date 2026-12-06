#include "eeprom.h"

#include <string.h>

#include "hardware/i2c.h"
#include "pico/stdlib.h"

#define VIEW_SLOT 0 // first byte in the chip holds the view
#define SENSITIVITY_SLOT 1 // second byte holds the mic sensitivity level
#define COLOR_SLOT 2 // third byte holds the color
#define TOP_SCORE_SLOT 3 // bytes 3, 4, and 5 hold the game's top three scores, best first
#define BLANK_BYTE 0xFF // what an erased EEPROM byte reads as

const int EEPROM_SDA_GPIO = 4;
const int EEPROM_SCL_GPIO = 5;
const uint8_t EEPROM_I2C_ADDR = 0x50; // 7-bit address of the chip on the bus
const int EEPROM_I2C_HZ = 100000; // standard mode
const int I2C_TIMEOUT_US = 10000; // stop waiting for a transfer after 10 ms
const int EEPROM_WRITE_MS = 5; // time the chip needs to finish a write
const uint8_t SAVED_BAND_MIX = 3; // keep the value from older saves

// set up I2C0 on GP4 and GP5, both lines have external pull-ups
void eeprom_init(void)
{
    i2c_init(i2c0, EEPROM_I2C_HZ);
    gpio_set_function(EEPROM_SDA_GPIO, GPIO_FUNC_I2C); // data goes both ways on SDA
    gpio_set_function(EEPROM_SCL_GPIO, GPIO_FUNC_I2C); // use SCL for the clock from the Proton
}

// send the memory address, then read from that spot
static bool eeprom_read(uint16_t slot, uint8_t *data, int length)
{
    // the chip wants a two-byte memory address, so slot 2 is sent as 00 02
    const uint8_t address[] = {slot >> 8, slot & 0xff}; // shift the high byte down, then mask to get the low byte

    // point the chip at the address without ending the transfer (true), so we can switch to reading
    // the read only runs if both address bytes got through, and false sends STOP after the last byte
    bool ok = i2c_write_timeout_us(i2c0, EEPROM_I2C_ADDR, address, sizeof(address), true,
                                   I2C_TIMEOUT_US) == (int)sizeof(address) &&
              i2c_read_timeout_us(i2c0, EEPROM_I2C_ADDR, data, length, false, I2C_TIMEOUT_US) == length;
    if(!ok)
    {
        i2c_init(i2c0, EEPROM_I2C_HZ); // reset I2C so we can try again later
        return false;
    }

    return true;
}

// start with Waveform, Medium sensitivity, and RGB, then check for saved choices
// return true if the saved view is valid
bool eeprom_load_choices(uint8_t *view, bool *band_mix_on, uint8_t *sensitivity)
{
    *view = 0; // default to Waveform if the read fails
    *sensitivity = SENSITIVITY_DEFAULT; // default to Medium if the read fails
    *band_mix_on = false; // default to RGB if the read fails
    uint8_t saved[COLOR_SLOT + 1]; // read bytes 0, 1, and 2 in one transfer
    if(!eeprom_read(VIEW_SLOT, saved, sizeof(saved)))
    {
        return false;
    }

    bool view_saved = saved[VIEW_SLOT] < VIEW_COUNT; // a blank chip reads 0xFF, so keep Waveform
    if(view_saved)
    {
        *view = saved[VIEW_SLOT];
    }
    *band_mix_on = saved[COLOR_SLOT] == SAVED_BAND_MIX;
    if(saved[SENSITIVITY_SLOT] < SENSITIVITY_LEVEL_COUNT) // a blank chip reads 0xFF, so keep the default
    {
        *sensitivity = saved[SENSITIVITY_SLOT];
    }
    return view_saved;
}

// save one byte and read it back to check it
static bool eeprom_write_byte(uint16_t slot, uint8_t value)
{
    const uint8_t packet[] = {slot >> 8, slot & 0xff, value}; // same address split as the read, then the value to store
    // the EEPROM starts saving when it sees STOP
    int bytes_written = i2c_write_timeout_us(i2c0, EEPROM_I2C_ADDR, packet, sizeof(packet),
                                            false, I2C_TIMEOUT_US);
    if(bytes_written != (int)sizeof(packet)) // two address bytes plus the value
    {
        i2c_init(i2c0, EEPROM_I2C_HZ);
        return false;
    }

    // give the chip its 5 ms to finish the write
    sleep_ms(EEPROM_WRITE_MS);
    uint8_t saved;
    return eeprom_read(slot, &saved, 1) && saved == value; // compare only if we got a byte back
}

// fill in the saved top scores, with 0 for a blank byte or a failed read
void eeprom_load_top_scores(uint8_t *scores, int count)
{
    if(!eeprom_read(TOP_SCORE_SLOT, scores, count))
    {
        memset(scores, 0, count);
        return;
    }
    for(int i = 0; i < count; ++i)
    {
        if(scores[i] == BLANK_BYTE)
        {
            scores[i] = 0;
        }
    }
}

// save 0 for Waveform, 1 for Spectrum, or 2 for Game
bool eeprom_save_view(uint8_t view)
{
    if(view >= VIEW_COUNT)
    {
        return false; // don't store a view the load code would ignore
    }
    return eeprom_write_byte(VIEW_SLOT, view);
}

// save 0 for Low, 1 for Medium, or 2 for High
bool eeprom_save_sensitivity(uint8_t sensitivity)
{
    if(sensitivity >= SENSITIVITY_LEVEL_COUNT)
    {
        return false; // don't store a level the load code would ignore
    }
    return eeprom_write_byte(SENSITIVITY_SLOT, sensitivity);
}

// save 0 for RGB or 3 for Band Mix
bool eeprom_save_color(bool band_mix_on)
{
    return eeprom_write_byte(COLOR_SLOT, band_mix_on ? SAVED_BAND_MIX : 0);
}

// save the top scores one byte at a time, 0xFF is left unused because it means blank
bool eeprom_save_top_scores(const uint8_t *scores, int count)
{
    for(int i = 0; i < count; ++i)
    {
        if(scores[i] == BLANK_BYTE || !eeprom_write_byte(TOP_SCORE_SLOT + i, scores[i]))
        {
            return false;
        }
    }
    return true;
}
