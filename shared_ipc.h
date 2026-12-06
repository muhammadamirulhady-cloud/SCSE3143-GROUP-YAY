#ifndef SHARED_IPC_H
#define SHARED_IPC_H

#include <stdint.h>
#include <stdbool.h>

// UNIVERSAL QNX IPC CHANNEL NAMES & SECURITY TOKEN
#define IPC_BROKER_CHANNEL      "flood_mitigation_broker"
#define IPC_ACTUATOR_CHANNEL    "flood_actuator_ctrl"
#define IPC_TELEMETRY_CHANNEL   "flood_telemetry_genai"

#define IPC_SECURITY_MAGIC      0x53444731  // "SDG1"

// UNIVERSAL QNX IPC MESSAGE STRUCTURES

// 1. Sensor Data Payload (Member 1 -> Member 3 -> Member 4)
typedef struct {
    uint32_t auth_token;        // Must match IPC_SECURITY_MAGIC
    int node_id;

    bool is_raining;            // Rain sensor (YL-83)
    float water_dist_cm;        // Ultrasonic 1: distance to water surface
    float trash_dist_cm;        // Ultrasonic 2: distance to bin contents
    float temperature_c;        // DHT11 temperature
    float humidity_pct;         // DHT11 humidity

    int water_status;           // 0 = Safe, 1 = Warning, 2 = Danger
    int bin_status;             // 0 = Empty, 1 = Warning, 2 = Attention, 3 = Full
    bool request_conveyor_run;  // True if raining & bin not full
    uint64_t timestamp_ms;
} sensor_msg_t;

// 2. Actuator Command Payload (Member 3 -> Member 2 -> Member 4)
typedef struct {
    uint32_t auth_token;        // Must match IPC_SECURITY_MAGIC
    int servo_cmd;              // 0 = OFF, 1 = SLOW, 2 = NORMAL
    int water_alert_level;      // 0 = Safe, 1 = Warning, 2 = Danger
    int bin_alert_level;        // 0 = Empty, 1 = Warning, 2 = Attention, 3 = Full
    int buzzer_sec;             // 0, 3, or 5 seconds
} actuator_msg_t;

// 3. Telemetry Bundle Payload (Member 3 -> Member 4)
typedef struct {
    sensor_msg_t sensor;
    actuator_msg_t actuator;
    bool integrity_verified;
} telemetry_msg_t;

// 4. Universal IPC Reply
typedef struct {
    int status_code;            // 0 = OK, -1 = Rejected
    int applied_servo;          // Echoes active servo state
    int applied_buzzer_sec;     // Echoes active buzzer duration
} ipc_reply_t;

#endif // SHARED_IPC_H