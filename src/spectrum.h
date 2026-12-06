#ifndef SPECTRUM_H
#define SPECTRUM_H

#include <stdint.h>

#define SPECTRUM_SAMPLE_COUNT 256 // a power of two lets the FFT double its group size each pass
#define SPECTRUM_BAR_COUNT 16 // one value for each bar on the matrix
#define SPECTRUM_SAMPLE_RATE_HZ 16000 // the ADC rate, so bin n is n * 16000 / 256 = n * 62.5 Hz

// fill the tables once before taking audio readings
void spectrum_init(void);
// use the given block average to center the samples and fill the bar strengths
void spectrum_measure(const uint16_t samples[SPECTRUM_SAMPLE_COUNT], int mean,
                      float amplitudes[SPECTRUM_BAR_COUNT]);
// after spectrum_measure, find the strongest single frequency between low_hz and high_hz
// returns that frequency in Hz, sets *strength to how loud it is (same units as the bars)
// and *tonality to how many times stronger it is than the average in that range
float spectrum_peak_frequency(float low_hz, float high_hz, float *strength, float *tonality);

#endif
