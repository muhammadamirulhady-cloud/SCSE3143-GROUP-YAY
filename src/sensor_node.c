/*
 * sensor_node.c - Member 1: Edge Sensor Polling & Context-Awareness Engine
 * Usage: ./sensor_node [baseline|resolution]
 *
 * Periodic timer -> producer (simulate + filter + classify) -> ring buffer
 *                -> consumer thread -> MsgSend(sensor_msg_t) to broker
 * Anomaly (fault / flood danger) -> MsgSendPulse to broker
 *
 * Concurrency problem (baseline): race condition on the ring buffer 'count'.
 * QNX resolution: pthread_mutex_t protects the ring buffer.
 */
#include <stdlib.h>
#include <pthread.h>
#include <sys/siginfo.h>
#include "shared_ipc.h"

#define RING_SIZE       8
#define RACE_WINDOW_US  20000      /* baseline only: widens the unprotected window */

static sensor_msg_t ring[RING_SIZE];
static int  head = 0, tail = 0, count = 0;
static long produced = 0, consumed = 0, dropped = 0, race_errors = 0;
static int  mode, broker_coid;
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;

/* the mutex is only used in resolution mode */
#define LOCK()   do { if (mode == MODE_RESOLUTION) pthread_mutex_lock(&mtx);   } while (0)
#define UNLOCK() do { if (mode == MODE_RESOLUTION) pthread_mutex_unlock(&mtx); } while (0)

/* ---------- ring buffer ---------- */
static void ring_push(sensor_msg_t m)
{
    LOCK();
    int c = count;                                   /* read */
    if (c >= RING_SIZE) { dropped++; UNLOCK(); return; }
    ring[head] = m;
    head = (head + 1) % RING_SIZE;
    if (mode == MODE_BASELINE) usleep(RACE_WINDOW_US);   /* consumer can interleave here */
    count = c + 1;                                   /* write (may overwrite consumer's update) */
    produced++;
    UNLOCK();
}

static int ring_pop(sensor_msg_t *m)
{
    int ok = 0;
    LOCK();
    if (count > 0) {
        *m = ring[tail];
        tail = (tail + 1) % RING_SIZE;
        int c = count;
        if (mode == MODE_BASELINE) usleep(RACE_WINDOW_US);
        count = c - 1;
        consumed++;
        ok = 1;
    }
    if (count != produced - consumed) {              /* integrity check */
        race_errors++;
        count = produced - consumed;                 /* resync so the run continues */
    }
    UNLOCK();
    return ok;
}

/* ---------- consumer thread: send to broker ---------- */
static void *consumer(void *arg)
{
    sensor_msg_t m;
    (void)arg;
    for (;;) {
        if (ring_pop(&m)) {
            MsgSend(broker_coid, &m, sizeof(m), NULL, 0);
            printf("[sensor] rain=%d water=%.1fcm(%d) bin=%.1fcm(%d) conveyor=%d | race_errors=%ld dropped=%ld\n",
                   m.is_raining, m.water_dist_cm, m.water_status,
                   m.trash_dist_cm, m.bin_status, m.request_conveyor_run,
                   race_errors, dropped);
        }
        usleep(50000);
    }
    return NULL;
}

/* ---------- simulated sensors: noise + injected faults ---------- */
static float noise(float r) { return ((float)rand() / RAND_MAX * 2 - 1) * r; }

static void read_sensors(sensor_msg_t *m)
{
    static float water = 100, trash = 50;            /* true values (cm) */
    static int tick = 0;

    m->is_raining = (tick % 60 >= 20 && tick % 60 < 50);   /* storm every 6 s */
    tick++;

    water += m->is_raining ? -3.0f : 1.5f;           /* rain -> water rises (distance drops) */
    if (water > 100) water = 100;
    if (water < 3)   water = 3;
    trash -= 0.3f;
    if (trash < 5) trash = 50;                       /* bin emptied */

    m->water_dist_cm = water + noise(1);
    m->trash_dist_cm = trash + noise(1);
    m->temperature_c = 30 + noise(2);
    m->humidity_pct  = (m->is_raining ? 90 : 65) + noise(3);

    if (rand() % 100 < 5) m->water_dist_cm = 999;    /* injected ultrasonic fault */
}

int main(int argc, char *argv[])
{
    mode = get_mode(argc, argv);
    srand(time(NULL));
    printf("[sensor] mode = %s\n", mode == MODE_RESOLUTION ? "RESOLUTION (mutex)" : "BASELINE (no mutex)");

    broker_coid = connect_retry(IPC_BROKER_CHANNEL);

    /* periodic POSIX timer -> pulse on our own channel */
    int chid = ChannelCreate(0);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, PULSE_CODE_TIMER, 0);
    timer_t tid;
    timer_create(CLOCK_MONOTONIC, &ev, &tid);
    struct itimerspec its = { {0, PERIOD_MS * 1000000L}, {0, PERIOD_MS * 1000000L} };
    timer_settime(tid, 0, &its, NULL);

    pthread_t th;
    pthread_create(&th, NULL, consumer, NULL);

    float good_water = 100;                          /* last valid water reading */
    struct _pulse p;

    for (;;) {
        if (MsgReceivePulse(chid, &p, sizeof(p), NULL) == -1) continue;

        sensor_msg_t m;
        memset(&m, 0, sizeof(m));
        m.auth_token = IPC_SECURITY_MAGIC;
        m.node_id    = 1;
        read_sensors(&m);

        /* filter: reject out-of-range reading (HC-SR04 ~2-400 cm), smooth the rest */
        if (m.water_dist_cm < 2 || m.water_dist_cm > 400)
            MsgSendPulse(broker_coid, SIGEV_PULSE_PRIO_INHERIT, PULSE_CODE_ANOMALY, ANOMALY_FAULT);
        else
            good_water = 0.5f * good_water + 0.5f * m.water_dist_cm;
        m.water_dist_cm = good_water;

        /* classify (context-aware: warn earlier while raining) */
        float warn = m.is_raining ? 35 : 25;
        m.water_status = (good_water <= 10) ? 2 : (good_water <= warn) ? 1 : 0;
        m.bin_status   = (m.trash_dist_cm <= 10) ? 3 : (m.trash_dist_cm <= 20) ? 2
                       : (m.trash_dist_cm <= 30) ? 1 : 0;
        m.request_conveyor_run = m.is_raining && m.bin_status != 3;
        m.timestamp_ms = now_us() / 1000;

        if (m.water_status == 2)
            MsgSendPulse(broker_coid, SIGEV_PULSE_PRIO_INHERIT, PULSE_CODE_ANOMALY, ANOMALY_DANGER);

        ring_push(m);
    }
    return 0;
}
