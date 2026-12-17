# MCP6022 guitar preamp: bill of materials

Goes with `preamp-perf-layout.png`. All values match the schematic in the LCD 1.69 wiring diagram.

| Ref          | Qty | Value                                           | Type / rating                                        | Pitch on the layout | Notes                                                                             |
| ------------ | --- | ----------------------------------------------- | ---------------------------------------------------- | ------------------- | --------------------------------------------------------------------------------- |
| U1           | 1   | MCP6022-I/P                                     | Dual rail-to-rail op-amp, 2.5–5.5 V                  | DIP-8               | Second half unused: pin 5 to bias, pin 6 to pin 7                                 |
| U1 socket    | 1   | DIP-8 IC socket                                 | Turned-pin or dual-wipe                              | DIP-8               | Notch toward the top (row 6)                                                      |
| R1           | 1   | 10 MΩ                                           | Metal film, 1/4 W, 1%                                | 0.4 in              | Input pulldown, stops a pop when plugging in                                      |
| R2           | 1   | 1 MΩ                                            | Metal film, 1/4 W, 1%                                | 0.4 in              | Sets the 1 MΩ input impedance                                                     |
| R3           | 1   | 1 kΩ                                            | Metal film, 1/4 W, 1%                                | 0.4 in              | Input stopper                                                                     |
| R4, R5       | 2   | 100 kΩ                                          | Metal film, 1/4 W, 1%                                | 0.4 in (R5 0.3 in)  | 2.5 V bias divider                                                                |
| R6, R7       | 2   | 10 kΩ                                           | Metal film, 1/4 W, 1%                                | 0.4 in              | Gain set (×2 with J1 fitted)                                                      |
| R8           | 1   | 100 kΩ                                          | Metal film, 1/4 W, 1%                                | 0.4 in              | Output bleed, keeps C6 discharged                                                 |
| R9           | 1   | 100 Ω                                           | Metal film, 1/4 W, 1%                                | 0.4 in              | Output isolation into the cable                                                   |
| R10          | 1   | 47 Ω                                            | Metal film, 1/4 W, 1%                                | 0.4 in              | Supply filter with C7                                                             |
| C1           | 1   | 47 nF                                           | Film (polyester / MKT), 50 V or more                 | 0.2 in (5 mm)       | Input coupling; film, not ceramic, for low noise                                  |
| C2, C4       | 2   | 100 pF                                          | Ceramic C0G / NP0, 50 V                              | 0.2 in (5 mm)       | RF filter and feedback stability                                                  |
| C3           | 1   | 10 µF                                           | Electrolytic, 16 V or more, radial 5 mm              | 0.2 in              | Bias decoupling; + on the bias bus                                                |
| C5           | 1   | 10 µF                                           | Electrolytic, 16 V or more, radial 5 mm              | 0.1 in              | Gain leg; + toward R7                                                             |
| C6           | 1   | 10 µF                                           | Electrolytic, 16 V or more, radial 5 mm              | 0.2 in              | Output coupling; + toward U1 pin 1                                                |
| C7           | 1   | 100 µF                                          | Electrolytic, 16 V or more, radial 6.3 mm            | 0.2 in              | Supply reservoir; + on the 5 V rail                                               |
| C8           | 1   | 100 nF                                          | Ceramic X7R, 50 V                                    | 0.2 in (5 mm)       | U1 decoupling, close to pin 8                                                     |
| J1           | 1   | 2-pin header + 1 jumper shunt                   | 2.54 mm male header                                  | 0.1 in              | Open = ×1, fitted = ×2 (+6 dB)                                                    |
| PWR, IN, OUT | 3   | 2-pin header                                    | 2.54 mm male header (or solder wires straight in)    | 0.1 in              | Off-board wiring                                                                  |
| Board        | 1   | Perfboard, pad per hole                         | FR4, 2.54 mm pitch                                   | 28 × 18 holes used  | A 7 × 9 cm board (24 × 30 holes) leaves a margin; 6 × 8 cm (20 × 28) fits exactly |
| Wire         | 1   | Bare tinned copper wire                         | 0.5–0.6 mm (22–24 AWG)                               |                     | Underside rails and links; resistor offcuts work for short links                  |
| Jack         | 1   | 1/4 in mono jack                                | Panel mount, e.g. Switchcraft 11 or Neutrik NMJ2HCD2 | Off board           | Tip to IN TIP, sleeve to IN GND                                                   |
| ADC lead     | 1   | 3.5 mm mono/stereo plug with lead               | Shielded                                             | Off board           | Tip to OUT SIG, sleeve to OUT GND; plugs into the WM8782 board's input            |
| Hookup wire  | 1   | Stranded hookup wire, plus shielded wire for IN | 26–28 AWG                                            | Off board           | Keep the IN lead short or shielded                                                |

Also needed for the rig, not on this board: a 5 V boost module (Pololu U1V11F5 or similar) fed from the board's 3V3. Its output feeds PWR 5V and the ADC's VCC. Never connect it to the board's 5V pin.

## Checks before inserting U1

1. With no power, beep 5 V to GND: it must not be a short.
2. Power up with the socket empty: pin 8 reads 5 V, pin 4 reads 0 V, pin 5 reads about 2.5 V.
3. Power down, insert the MCP6022 with its pin 1 dot at the top left (column 12, row 7 on the component side).
4. Power up: pin 1 should sit near 2.5 V with no guitar plugged in.
