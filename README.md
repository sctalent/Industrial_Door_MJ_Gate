# MJ Endeavors Hydraulic Gate Controller — Rev 1.6

**Manufacturing Package (JLCPCB Turnkey)**  
**Date:** 2026-11-19  

> **Sourcing Policy:** Every component on this board is a standard LCSC catalog part.

---

## Overview

The **MJ Endeavors Hydraulic Gate Controller (Rev 1.6)** is a KiCad 8 turnkey PCB fabrication and assembly package for JLCPCB, featuring dual-row field terminals, modular receiver interfaces, an SMA antenna jack, and an on-board 3-digit 7-segment voltmeter driven by a CH32V003A4M6 MCU.

---

## Repository Contents

| Folder | Contents |
| :--- | :--- |
| **`01_JLCPCB_Upload/`** | Gerber & Excellon drill archive, JLCPCB BOM, and CPL files. |
| **`02_Firmware/`** | `DS1` voltmeter firmware for `U3` (`CH32V003A4M6`) including source and binaries. |
| **`03_Documentation/`** | Schematic, assembly, and coating mask PDFs, plus BOM notes and DRC/ERC reports. |
| **`04_KiCad_Project/`** | Native KiCad 8 project files and custom footprint library (`MJ_Gate.pretty`). |

---

## Board Specs & Key Highlights

* **PCB Dimensions:** 88.9 × 101.6 mm, 2-layer FR-4 (1.6 mm), 2 oz outer copper, ENIG finish, green solder mask, white silkscreen.
* **Terminals & Interfaces:** Includes dual-row field terminals and modular receiver blocks.
* **Firmware (`DS1`):** Monitors system voltage via internal reference, handling low-voltage thresholds, overrange indicators, and calibration.
