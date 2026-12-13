# Urban Flood Mitigation on QNX (SDG 11)

SCSE3143 Ubiquitous Computing, Group YAY, Section 02.

A software-in-the-loop (SIL) simulation of a smart drainage and flood alert system on QNX Neutrino RTOS (SDP 8.0). Sensors and actuators are simulated, so no hardware is needed.

Based on: W. N. S. F. Wan Ariffin et al., "Sustainable Urban Flood Mitigation Using Smart Sensors and Autonomous Drainage Mechanism," ICoMMS 2025. https://doi.org/10.1109/ICOMMS66553.2025.11200261

## Files

| File | What it does |
|---|---|
| `shared_ipc.h` | Shared message formats and settings |
| `sensor_node.c` | Simulates and filters sensor readings |
| `ipc_security_broker.c` | Checks messages and decides the actuator command |
| `actuator_ctrl.c` | Drives the simulated conveyor and buzzer, with a watchdog |
| `telemetry_genai_client.c` | Sends data to the host computer by UDP (`10.0.2.2:5005`) |

## Build

```sh
qcc -Vgcc_ntox86_64 -Wall -o sensor_node sensor_node.c
qcc -Vgcc_ntox86_64 -Wall -o ipc_security_broker ipc_security_broker.c
qcc -Vgcc_ntox86_64 -Wall -o actuator_ctrl actuator_ctrl.c
qcc -Vgcc_ntox86_64 -Wall -o telemetry_genai_client telemetry_genai_client.c -lsocket
```

## Run

Start each program in its own terminal, in this order:

```sh
runon -c 0 ./actuator_ctrl baseline
./telemetry_genai_client
./ipc_security_broker
./sensor_node baseline
```

Replace `baseline` with `resolution` to turn the fixes on. Add `stress` after `./telemetry_genai_client` to add extra CPU load.

## Concurrency problems studied

| Problem | Baseline | Resolution |
|---|---|---|
| Race condition on the sensor ring buffer | No lock | Mutex |
| Priority inversion on the log mutex | No priority inheritance | Priority inheritance |

## Team

- Jeremy Geafri
- Nur Alya Binti Abd Rani
- Muhammad Amirul Hady Bin Zainol Hady
- Irfan Syahmi Bin Azman
