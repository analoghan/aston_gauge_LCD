BS = pcbnew.B_SilkS
# bare side: everything a person needs when wiring the board
for i, s in enumerate(['12V', 'GND', 'CAN1 H', 'CAN1 L', 'CAN2 H', 'CAN2 L']): txt(s, 22 - 2 * i, 7.9, 0.9, BS, 90)
txt('J1', 24.2, 7.9, 0.9, BS)
for i, s in enumerate(['NEXT', 'RESET', 'TRIP', 'AUX', 'GND']): txt(s, 4.7, 1.4 + 2 * i, 0.9, BS)
txt('GAUGE S31', 14, 2.0, 1.3, BS); txt('REV A', 14, 4.0, 1.0, BS)
txt('USB-C', 1.3, 16.1, 0.9, BS, 90)
txt('CAN1 120R: BRIDGE JP1', 15.5, 15.6, 0.8, BS); txt('CAN2 120R: BRIDGE JP2', 15.5, 19.0, 0.8, BS)
txt('S1', 23.9, 30.2, 0.9, BS); txt('RESET', 23.0, 31.6, 0.8, BS); txt('S2', 23.9, 36.4, 0.9, BS); txt('BOOT', 23.2, 37.8, 0.8, BS)
txt('PANEL SIDE', 11, 43.0, 1.2, BS); txt('INSULATE FROM PANEL', 11, 45.0, 0.8, BS)
txt('PANEL PIN 1', 21.0, 60.5, 0.8, BS); txt('PIN 40', 3.4, 60.5, 0.8, BS)
