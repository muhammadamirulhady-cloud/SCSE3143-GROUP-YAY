/*
 * shared_ipc.h - shared by ALL members (put a copy in every project's src folder)
 * SDG 11: Smart Urban Flood Mitigation & Autonomous Drainage (QNX SIL)
 *
 * Data flow:
 *   sensor_node (M1) --sensor_msg_t--> ipc_security_broker (M3)
 *   ipc_security_broker --actuator_msg_t--> actuator_ctrl (M2)
 *   ipc_security_broker --telemetry_msg_t--> telemetry_genai_client (M4) --UDP/JSON--> host
 */
#ifndef SHARED_IPC_H
#define SHARED_IPC_H

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/dispatch.h>

/* ---------- channel names + security token ---------- */
#define IPC_BROKER_CHANNEL     "flood_mitigation_broker"
#define IPC_ACTUATOR_CHANNEL   "flood_actuator_ctrl"
#define IPC_TELEMETRY_CHANNEL  "flood_telemetry_genai"
#define IPC_SECURITY_MAGIC     0x53444731      /* "SDG1" */

/* ---------- pulses (sensor -> broker anomaly interrupt) ---------- */
#define PULSE_CODE_TIMER       (_PULSE_CODE_MINAVAIL + 1)
#define PULSE_CODE_ANOMALY     (_PULSE_CODE_MINAVAIL + 2)
#define ANOMALY_FAULT          1               /* pulse value: bad sensor reading */
#define ANOMALY_DANGER         2               /* pulse value: flood danger       */

/* ---------- real-time parameters ---------- */
#define PERIOD_MS              100             /* sensor period Ti            */
#define DEADLINE_US            20000           /* actuator relative deadline Di */

/* ---------- message structures ---------- */
typedef struct {                               /* M1 -> M3 */
    uint32_t auth_token;                       /* must be IPC_SECURITY_MAGIC */
    int      node_id;
    bool     is_raining;
    float    water_dist_cm;                    /* smaller = higher water */
    float    trash_dist_cm;                    /* smaller = fuller bin   */
    float    temperature_c;
    float    humidity_pct;
    int      water_status;                     /* 0 Safe, 1 Warning, 2 Danger */
    int      bin_status;                       /* 0 Empty, 1 Warning, 2 Attention, 3 Full */
    bool     request_conveyor_run;
    uint64_t timestamp_ms;
} sensor_msg_t;

typedef struct {                               /* M3 -> M2 */
    uint32_t auth_token;
    int      servo_cmd;                        /* 0 OFF, 1 SLOW, 2 NORMAL */
    int      water_alert_level;
    int      bin_alert_level;
    int      buzzer_sec;                       /* 0, 3 or 5 */
} actuator_msg_t;

typedef struct {                               /* M3 -> M4 */
    sensor_msg_t   sensor;
    actuator_msg_t actuator;
    bool           integrity_verified;
} telemetry_msg_t;

typedef struct {                               /* reply from broker / actuator / telemetry */
    int status_code;                           /* 0 = OK, -1 = rejected */
    int applied_servo;
    int applied_buzzer_sec;
} ipc_reply_t;

/* receive buffer big enough for any message or pulse */
typedef union {
    uint16_t        type;
    struct _pulse   pulse;
    sensor_msg_t    sensor;
    actuator_msg_t  act;
    telemetry_msg_t tel;
} ipc_buf_t;

/* ---------- helpers ---------- */
#define MODE_BASELINE    0                     /* concurrency problem present */
#define MODE_RESOLUTION  1                     /* QNX fix applied             */

/* usage: ./program [baseline|resolution]  (default = baseline) */
static inline int get_mode(int argc, char *argv[])
{
    return (argc > 1 && strcmp(argv[1], "resolution") == 0) ? MODE_RESOLUTION : MODE_BASELINE;
}

static inline uint64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + ts.tv_nsec / 1000;
}

/* keep trying until the other process has started */
static inline int connect_retry(const char *name)
{
    int coid;
    while ((coid = name_open(name, 0)) == -1) {
        printf("waiting for %s ...\n", name);
        sleep(1);
    }
    return coid;
}

/* Handles QNX housekeeping messages for name_attach servers.
   Returns 1 if the message was housekeeping (already handled -> 'continue'). */
static inline int ipc_housekeeping(int rcvid, ipc_buf_t *b)
{
    if (rcvid == 0) {                                   /* a pulse */
        if (b->pulse.code == _PULSE_CODE_DISCONNECT)
            ConnectDetach(b->pulse.scoid);
        return 1;
    }
    if (b->type == _IO_CONNECT) {                       /* sent by name_open() */
        MsgReply(rcvid, EOK, NULL, 0);
        return 1;
    }
    if (b->type > _IO_BASE && b->type <= _IO_MAX) {     /* other QNX io message */
        MsgError(rcvid, ENOSYS);
        return 1;
    }
    return 0;
}

#endif /* SHARED_IPC_H */