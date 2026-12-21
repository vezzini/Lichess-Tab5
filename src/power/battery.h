// The Tab5's battery: a 2-cell Li-ion pack (NP-F550 type, 7.4 V), full at
// about 8.2 V; the Tab5 shuts down at 6.0 V.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/** Charge left (0..100) from the pack voltage in mV, along a typical Li-ion
 *  discharge curve; -1 if mv is not a plausible pack voltage (no battery). */
int battery_percent_from_mv(int mv);

#ifdef __cplusplus
}
#endif
