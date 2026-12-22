# Bode analyzer on the MiSKo3 board (STM32G474)

A frequency response (Bode) analyzer built on the MiSKo3 student development board with an STM32G474, written in C with STM32CubeIDE.

## How it works

- TIM6 drives the DAC with a 100-point sine wave using DMA.
- TIM2 triggers both ADCs together, 20 samples per period, so input and output are sampled at the same instant.
- One ADC reads the input of the circuit under test and the other reads its output.
- Sine and cosine correlation gives the amplitude and phase of each signal, and from them the gain and phase shift.

## Test circuit

A first-order RC low-pass filter, R = 1 kOhm (measured 974 Ohm) and C = 1 uF.

The calculated cutoff frequency is 1 / (2 pi R C) = 163 Hz. There the gain is 3 dB down (half power) and the phase lags by 45 degrees.

## Results

I swept from 50 Hz to 1 kHz.

| Frequency | Gain | Phase |
|---|---|---|
| 50 Hz | 0.953 | -18.5 deg |
| 100 Hz | 0.849 | -29.4 deg |
| 160 Hz | 0.711 | -45.3 deg |
| 300 Hz | 0.479 | -60.8 deg |
| 500 Hz | 0.314 | -68.8 deg |
| 1000 Hz | 0.165 | -77.7 deg |

![Measured Bode plot](docs/bode_plot.png)

I also simulated the circuit with an AC sweep in LTspice. At 160 Hz LTspice gives -3 dB (gain 0.708) and -45 degrees, and the board measured 0.711 and -45.3 degrees.
