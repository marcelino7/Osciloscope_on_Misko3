import numpy as np
x = np.loadtxt("capture.txt")
ch0 = x[0::2]  # every even element of x
ch1 = x[1::2]  # every odd element of x


# Assume the captured record spans one full period.
angle = 2 * np.pi * 0.05 * np.arange(len(ch1))
a = 2 * np.mean(ch1 * np.sin(angle))
b = 2 * np.mean(ch1 * np.cos(angle))
print(a, b)
amplitude = np.sqrt(a**2 + b**2)
phase = np.arctan2(b, a)
print(amplitude, phase)
degrees = np.degrees(phase)
print(degrees)

def measure(y):
    y = y - y.mean()                           # remove the offset
    angle = 2 * np.pi * 0.05 * np.arange(len(y))
    a = 2 * np.mean(y * np.sin(angle))
    b = 2 * np.mean(y * np.cos(angle))
    amp = np.sqrt(a**2 + b**2)
    phase_deg = np.degrees(np.arctan2(b, a))
    return amp, phase_deg

amp0, phase0 = measure(ch0)
amp1, phase1 = measure(ch1)
print(measure(ch0[:80]))
print(measure(ch1[:80]))
gain = amp0 / amp1
phase_diff = phase0 - phase1
print("gain =", gain, "phase difference =", phase_diff)