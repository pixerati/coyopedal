# Perfboard layout for the MCP6022 guitar preamp, with a netlist check.
# Coordinates: (x, y) holes on a 0.1" grid, x to the right, y down, seen from the component side.
W, H = 28, 18
# components: name -> (value, [(pin_name,(x,y),net_expected)], kind)
C = {}


def comp(name, value, kind, *pins):
    C[name] = (value, kind, list(pins))


# rails / wires on the underside: list of polylines (bare tinned wire / solder bridges)
WIRES = []
JUMPERS = []


def wire(*pts):
    WIRES.append(list(pts))


def jumper(a, b):
    JUMPERS.append((a, b))


# ---- rails ----
wire((0, 0), (27, 0))  # GND top
wire((0, 0), (0, 17))  # GND left
wire((0, 17), (27, 17))  # GND bottom
wire((27, 0), (27, 17))  # GND right
wire((15, 3), (24, 3))  # +5V filtered rail

# ---- power in ----
comp("PWR", "2-pin header", "hdr", ("5V", (26, 6), "V5IN"), ("GND", (27, 6), "GND"))
comp("R10", "47R", "res", ("1", (21, 6), "V5F"), ("2", (25, 6), "V5IN"))
wire((25, 6), (26, 6))
wire((21, 6), (21, 3))
comp("C7", "100u 16V", "ecap", ("+", (23, 3), "V5F"), ("-", (23, 1), "GND"))
wire((23, 1), (23, 0))
comp("C8", "100n", "cap", ("1", (17, 3), "V5F"), ("2", (17, 1), "GND"))
wire((17, 1), (17, 0))

# ---- U1 MCP6022, DIP-8: pin1 top-left (12,7), pins 1-4 down x=12, pins 5-8 up x=15 ----
U = {
    1: (12, 7),
    2: (12, 8),
    3: (12, 9),
    4: (12, 10),
    5: (15, 10),
    6: (15, 9),
    7: (15, 8),
    8: (15, 7),
}
UN = {1: "OUT", 2: "INN", 3: "INP", 4: "GND", 5: "BIAS", 6: "B6", 7: "B6", 8: "V5F"}
comp("U1", "MCP6022", "dip", *[(str(k), v, UN[k]) for k, v in U.items()])
wire(U[8], (15, 3))  # pin 8 to +5V
wire(U[6], U[7])  # U1B as a follower (pin 6 to 7)
wire(U[4], (13, 10), (13, 4), (14, 4), (14, 0))  # pin 4 under the chip to GND top

# ---- bias: R4 / R5 / C3, bus on row 14 ----
wire((5, 14), (22, 14))
wire(U[5], (15, 14))
comp("R4", "100k", "res", ("1", (19, 3), "V5F"), ("2", (19, 7), "BIAS"))
wire((19, 7), (19, 14))
comp("R5", "100k", "res", ("1", (21, 14), "BIAS"), ("2", (21, 17), "GND"))
comp("C3", "10u 16V", "ecap", ("+", (18, 14), "BIAS"), ("-", (18, 16), "GND"))
wire((18, 16), (18, 17))

# ---- input ----
comp("IN", '2-pin header (to 1/4" jack)', "hdr", ("TIP", (1, 9), "TIP"), ("GND", (0, 9), "GND"))
wire((1, 9), (3, 9))
comp("R1", "10M", "res", ("1", (2, 10), "TIP"), ("2", (2, 14), "GND"))
wire((2, 9), (2, 10))
wire((2, 14), (1, 14), (1, 17))
comp("C1", "47n film", "cap", ("1", (3, 9), "TIP"), ("2", (5, 9), "A"))
wire((5, 9), (6, 9))
comp("R2", "1M", "res", ("1", (6, 10), "A"), ("2", (6, 14), "BIAS"))
wire((6, 9), (6, 10))
wire((5, 14), (6, 14))
comp("R3", "1k", "res", ("1", (7, 9), "A"), ("2", (11, 9), "INP"))
wire((6, 9), (7, 9))
wire((11, 9), U[3])
comp("C2", "100p", "cap", ("1", (10, 10), "INP"), ("2", (10, 12), "GND"))
wire((11, 9), (11, 10), (10, 10))
wire((10, 12), (9, 12), (9, 13), (3, 13), (3, 16), (3, 17))

# ---- feedback: R6 || C4, J1 -> R7 -> C5 ----
wire(U[1], (11, 7))  # OUT
wire(U[2], (10, 8))  # INN
comp("R6", "10k", "res", ("1", (7, 7), "INN"), ("2", (11, 7), "OUT"))
wire((10, 8), (7, 8), (7, 7))
comp("C4", "100p", "cap", ("1", (8, 6), "INN"), ("2", (10, 6), "OUT"))
wire((8, 8), (8, 6))
wire((11, 7), (11, 6), (10, 6))
comp("J1", "2-pin header + jumper (gain)", "hdr", ("1", (6, 8), "INN"), ("2", (5, 8), "FBN"))
wire((7, 8), (6, 8))
comp("R7", "10k", "res", ("1", (5, 7), "FBN"), ("2", (5, 3), "CGN"))
wire((5, 8), (5, 7))
comp("C5", "10u 16V", "ecap", ("+", (5, 2), "CGN"), ("-", (5, 1), "GND"))
wire((5, 3), (5, 2))
wire((5, 1), (5, 0))

# ---- output ----
wire(U[1], (12, 6), (12, 5))  # OUT up to C6
comp("C6", "10u 16V", "ecap", ("+", (12, 5), "OUT"), ("-", (10, 5), "OUTC"))
wire((10, 5), (9, 5), (9, 4))
comp("R8", "100k", "res", ("1", (9, 4), "OUTC"), ("2", (9, 0), "GND"))
comp("R9", "100R", "res", ("1", (7, 1), "OUTC"), ("2", (7, 5), "OUTJ"))
wire((9, 4), (8, 4), (8, 1), (7, 1))
comp(
    "OUT", "2-pin header (to ADC 3.5 mm IN)", "hdr", ("SIG", (1, 4), "OUTJ"), ("GND", (0, 4), "GND")
)
wire((7, 5), (6, 5), (6, 4), (1, 4))
