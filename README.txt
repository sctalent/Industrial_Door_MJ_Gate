MJ ENDEAVORS HYDRAULIC GATE CONTROLLER - REV 1.6 MANUFACTURING PACKAGE (JLCPCB TURNKEY)
Date: 2026-11-19
This package replaces all earlier packages completely. Archive the old folders and upload only these files.
Every part on this board is now an LCSC part: no Global Sourcing and no consigned parts.

CHANGES FROM REV 1.5
  1. Receiver connection: JLCPCB cannot source the Samtec 0.600in right-angle pins, so the 16-way receiver header is now
     8 interlocking 2-pole screw terminal blocks J_HDR1-J_HDR8 (MAX MX126-5.0-02P-GN01-Cu-S-A, LCSC C5188434). They sit
     on the same 16 holes (5.00 mm pitch, 6.0 mm gap after position 12), with the wire entry facing the top board edge.
     The receiver is connected with short jumper wires.
     - Hole drill 1.1 -> 1.3 mm, pads 2.0 -> 2.2 mm round; no traces moved.
     - Coating keep-out added over the terminal bodies.
     - TPA1 label moved left of its pad. TP4 and TP14 labels moved 0.05 mm.
  2. Schematic: J_HDR1-J_HDR16 single pins replaced by J_HDR1-J_HDR8 2-pole terminals (same nets).
  3. Board revision text is REV 1.6. Everything else is identical to Rev 1.5 (J3 right-angle SMA, silkscreen, firmware).

RECEIVER SCREW TERMINALS J_HDR1-J_HDR8 (top board edge, left to right as seen from the top)
  Block    left screw         right screw        silkscreen labels under the test pads
  J_HDR1   ANT                SW1                ANT, SW1
  J_HDR2   SW2                SNS1               SW2, SNS1
  J_HDR3   COM1 (COM1_NC)     SNS2               COM1, SNS2
  J_HDR4   U-LIM              D-LIM              U-LIM, D-LIM
  J_HDR5   COM2 (COM2_NC)     UP                 COM2, UP
  J_HDR6   STP                DN                 STP, DN
  J_HDR7   VLV UP (in)        VLV DN (in)        VLV UP, VLV DN   (after the 6.0 mm gap)
  J_HDR8   +12V               GND                +12V, GND
  Every screw is in line with its test pad (TPA1, TP2-TP16) and its silkscreen label, in the same order as the old header.
  In schematic terms, block k pin 1 = header position 2k (right screw) and pin 2 = position 2k-1 (left screw).
  Part data (datasheet):
    - Wire 26-14 AWG (0.5-2.5 mm2), strip 6-7 mm.
    - M2.5 screw, 0.4 N.m max.
    - UL 300 V / 10 A, -40..+105 C, 10.3 mm tall.
  Alternative on the same footprint: Cixi Kefa KF126-5.0-2P (LCSC C474900, -40..+105 C).
  ANT: the antenna signal on a screw terminal and jumper wire is fine for a short run. For a proper antenna feed use the
  J3 SMA jack.

CONTENTS
  01_JLCPCB_Upload/
    MJ_Gate_Rev1_6_gerber_drill.zip   Gerbers (F/B Cu, mask, paste, silk, Edge.Cuts; Protel extensions) + Excellon drill (mm, PTH/NPTH)
    MJ_Gate_Rev1_6_BOM_JLCPCB.csv     Comment, Designator, Footprint, LCSC Part #, Manufacturer, MPN, Quantity, Notes
    MJ_Gate_Rev1_6_CPL_JLCPCB.csv     Designator, Mid X, Mid Y, Layer, Rotation (all parts top side)
  02_Firmware/       DS1 voltmeter firmware for U3 (CH32V003A4M6): .hex, .bin, source, tests, README (unchanged from Rev 1.4)
  03_Documentation/  Schematic PDF, assembly PDF, conformal-coating mask PDF, BOM sourcing notes, DRC/ERC reports, images
  04_KiCad_Project/  Native KiCad 8 project (schematic, board, project file, MJ_Gate.pretty footprint library)

BOARD / FABRICATION SETTINGS FOR THE ORDER
  88.9 x 101.6 mm (3.50 x 4.00 in), 2 layers, FR-4 1.6 mm, 2 oz copper on the outer layers, ENIG, green mask, white silk.
  PCB Assembly: Standard PCBA, top side, SMD + through-hole (field terminal blocks, receiver screw terminals J_HDR1-8,
  fuse holder, capacitors C1/C2, RV1, J3, TP18).
  Conformal coating (if ordered or done afterwards): keep the areas on layer User.Coating_Mask clear
  (03_Documentation/MJ_Gate_Rev1_6_coating_mask.pdf): all terminal blocks, J3 (body and barrel), F1, RV1, RV2, SW1, DS1.

ORDER NOTES FOR JLCPCB (please paste into the order remarks)
  1. All parts are LCSC parts. J_HDR1-J_HDR8 are 8 x MX126-5.0-02P-GN01-Cu-S-A (C5188434) 2-pole screw terminals.
     They interlock side by side along the top edge at a continuous 5.00 mm pitch, all facing the same way, with the
     wire entry toward the board edge. Please press them together before soldering.
  2. U3 CH32V003A4M6 must be programmed AFTER assembly with 02_Firmware/MJ_DS1_voltmeter.hex (or .bin, load address
     0x08000000), through the on-board pads TP19 = +5V, TP20 = SWIO, TP21 = GND (WCH-LinkE, single-wire SWIO).
     Choose "Programming" under Advanced Options (Standard PCBA) and attach the firmware.
  3. RV1 (Bourns 3386P-1-254LF, C6083778): LCSC had only 24 in stock on 2026-11-17, enough for this prototype batch only.
  4. Please check component rotations and polarity in the placement preview.
     - KiCad -> JLC rotation corrections already applied: SOT-23 +180 deg (Q1,Q2,Q4,Q6,Q7,Q8,Q9,Z2,Z3),
       SOIC/SOP +270 deg (U1,U2,U3), and J3 +90 deg (CPL 270). For J3, JLC's 3D model starts at a different zero angle
       than KiCad's: at 180 the preview showed the barrel pointing off the left edge.
     - Not corrected, please verify in the preview: SOT-89 (U4), TO-252 (Q3,Q5), TO-277A (D1,D10,D12), SMA/SMB diodes (TVS, Z1),
       LEDs, DS1, J_HDR1-J_HDR8.
     - J3: the barrel must point DOWN, toward the terminal-block end (away from the J_HDR edge), as the silkscreen arrow
       on the board shows. If the preview shows it pointing up instead, set J3 to 90 deg.
     - J_HDR1-J_HDR8: the wire openings must face the top board edge (outward). If the preview shows them facing into the
       board, add 180 deg to all eight.

J3 RIGHT-ANGLE SMA: MECHANICAL NOTES (please read before final assembly in the enclosure)
  - Part: BAT Wireless BWSMA-KWE-Z001 (LCSC C496551), 50 ohm, -45..+85 C, 118k in stock. Second source on the same
    footprint: Lian Xin SMA-KWE (C7498154).
  - Geometry (datasheet):
    - Coax centre about 6.4 mm above the board.
    - Barrel end 11.5 mm from the J3 centre pin, toward the terminal end.
    - Body top about 9.5 mm above the board.
  - With the pigtail's SMA plug screwed on:
    - The plug nut clears the board by about 1.8 mm.
    - The top of the nut is about 11 mm above the board.
    - The plug body reaches about 29 mm along the board from the J3 pin.
    - The board's F.Fab layer and the assembly PDF show this keep-clear area.
  - TOP-LEFT MOUNTING HOLE (H1): the plug nut passes directly over H1, and a standard pan-head screw (about 2 mm tall)
    would catch it.
    Customer-confirmed: H1 uses a low-profile countersunk flat-head fastener (head under 1.5 mm), or a screw from below.
    The other three mounting holes are not affected.
  - The jack barrel itself (underside about 3.3 mm above the board) clears a screw head. KiCad's courtyard check flags the
    J3/H1 outline overlap, so it is recorded as a documented DRC exclusion in the project file (see VERIFICATION).

PART DECISIONS (customer-approved)
  Field terminals : DORABO DB142V-5.08 top-entry push-button spring blocks (2P C2898699, 6P C2898703), two rows, 22 poles.
                    Front row (board edge): CONTROLS (UP STP DN SW1 SW2 GND) + SENSORS (SNS1 SNS2 +12V +12V GND GND).
                    Rear row: LIMITS (D-LIM U-LIM / COM2 COM1), VALVES (VLV DN VLV UP / GND GND), POWER (GND BATT+).
                    Labels in the strip between the rows: upper line = rear row, lower line = front row.
                    Wire 0.2-1.5 mm2 (24-14 AWG), strip 10 mm, 15 A IEC / 10 A UL, -40..+105 C.
  Receiver wiring : J_HDR1-J_HDR8 screw terminals, see "RECEIVER SCREW TERMINALS" above (customer request 2026-11-19:
                    screw terminals, not push-button; jumper wires to the receiver board).
  J3              : BAT Wireless BWSMA-KWE-Z001 right-angle SMA (see above).
  F1              : XFCN XF-508P-B-B mini-blade holder (C19727305, -40 C); holes enlarged to 2.0 mm (Keystone 3568 also fits).
                    10 A ATM fuse (Littelfuse 0297010.WXNV, LCSC C151094) is a loose item.
  DS1             : XINGLIGHT XL-SB3391SRWC, footprint checked against the datasheet; rated -30 C (approved for this build).
  Other parts     : see 03_Documentation/MJ_Gate_Rev1_6_BOM_sourcing_notes.csv (stock, temperature range, fit check,
                    alternatives). TVS2-TVS10 are standard (non-AEC) SMAJ24A, because no AEC-Q101 SMAJ24A was in stock at LCSC.

FIRMWARE (02_Firmware, unchanged since Rev 1.4)
  MJ_DS1_voltmeter.bin  2156 bytes  sha256 7d381095ee1552d3a6e94c71d9c0cd4e88136bfe757950e92c5a219f53d20a65
  MJ_DS1_voltmeter.hex              sha256 c00494d1cfc875a6da7aa86a25e0105954bac32519c8865c88bd94da178971ff
  Display behaviour:
    - Reads the battery against the MCU's internal 1.20 V reference and shows XX.X V.
    - Correct down to about 5 V battery, including when the 5 V regulator drops out below about 7 V.
    - Shows "LO" below 5.0 V and "HI" at input overrange; the display goes dark below about 4.8 V.
  Calibration: apply exactly 12.00 V and turn RV2 until the display reads 12.0.
  Status: builds clean, host unit tests and instruction-level simulation pass; NOT yet tested on hardware.

BRING-UP CHECKLIST (first board)
  1. Power from a bench supply at 12.0 V with a current limit. DS1 shows a lamp test (8.8.8.), then a reading.
  2. Calibrate with RV2 at 12.00 V, then check the 10.0 V and 15.0 V readings. Below 5 V it should show LO.
  3. If DS1 shows "---" and the lamp test keeps repeating, the internal-reference enable (ADC_CTLR2 bit 23) needs
     checking. Report it and we will adjust the firmware.
  4. Check all 22 field terminals and the 16 receiver screw terminals against the schematic and the table above with a
     meter before connecting field wiring.
  5. Wire the receiver with short jumpers, using the table above. Fit the pigtail on J3 (check the H1 fastener clearance)
     before closing the enclosure.

VERIFICATION (KiCad 8.0.9)
  DRC (schematic parity on, all severities): 0 active violations, 0 unconnected pads, 0 footprint errors.
    1 documented exclusion: courtyards_overlap J3/H1. The J3 barrel overhangs the H1 screw-head area about 3.3 mm above the
    board; see "J3 RIGHT-ANGLE SMA" above.
  ERC: 0 errors (warnings are symbol library notices and off-grid wire ends, cosmetic).
  Silkscreen: all board legends 1.0 mm / 0.16 mm stroke. None are over pads (0.15 mm), courtyards or other legends.
  BOM designators = CPL designators; every BOM line has an LCSC part number. Gerber outline 88.9 x 101.6 mm.

OPEN ITEMS
  - 3D renders (contract Milestone 2) are not included: the KiCad 8 command-line tools used here cannot render 3D.
  - Stock figures are a snapshot from 2026-11-17/19. Re-check RV1 and D1/D10/D12 (SS8PH10, 1080 pcs) before larger orders.
