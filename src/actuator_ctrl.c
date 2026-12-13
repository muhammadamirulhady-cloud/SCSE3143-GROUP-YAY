/*
 * actuator_ctrl.c - Member 2: Hard Real-Time Actuator & Safety (watchdog)
 * Usage: runon -c 0 ./actuator_ctrl [baseline|resolution]
 *
 * Threads (SCHED_FIFO priorities):
 *   actuator  40  highest, waits on a condition variable, needs log_mtx
 *   watchdog  35  checks that commands keep arriving
 *   receiver  30  (main) name_attach server, gets actuator_msg_t from broker
 *   hog       20  medium-priority CPU load
 *   logger    10  low priority, holds log_mtx while "writing a log"
 *
 * Concurrency problem (baseline): PRIORITY INVERSION
 *   logger holds log_mtx -> actuator blocks -> hog preempts logger -> actuator late.
 * QNX resolution: PTHREAD_PRIO_INHERIT on log_mtx (logger is boosted to 40).
 * Run with 'runon -c 0' so all threads share one CPU, otherwise the inversion
 * does not show on a multi-core VM.
 */
#include <stdlib.h>
#include <pthread.h>
#include <sched.h>
#include "shared_ipc.h"

#define PRIO_ACTUATOR 40
#define PRIO_WATCHDOG 35
#define PRIO_RECEIVER 30
#define PRIO_HOG      20
#define PRIO_LOGGER   10

static int mode;
static actuator_msg_t cmd;
static uint64_t cmd_time_us = 0, last_cmd_us = 0;
static int new_cmd = 0;
static pthread_mutex_t cmd_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  cmd_cv  = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t log_mtx;                      /* shared: actuator + logger */

static void busy_ms(int ms)                          /* burn CPU */
{
    uint64_t end = now_us() + (uint64_t)ms * 1000;
    while (now_us() < end) ;
}

static void spawn(void *(*fn)(void *), int prio)     /* create SCHED_FIFO thread */
{
    pthread_attr_t a;
    struct sched_param sp = { .sched_priority = prio };
    pthread_t t;
    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_FIFO);
    pthread_attr_setschedparam(&a, &sp);
    if (pthread_create(&t, &a, fn, NULL) != 0) perror("pthread_create");
}

/* ---------- highest priority control thread ---------- */
static void *actuator_thread(void *arg)
{
    uint64_t wcet = 0;
    long n = 0, miss = 0;
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&cmd_mtx);
        while (!new_cmd) pthread_cond_wait(&cmd_cv, &cmd_mtx);
        actuator_msg_t c = cmd;
        uint64_t t0 = cmd_time_us;
        new_cmd = 0;
        pthread_mutex_unlock(&cmd_mtx);

        pthread_mutex_lock(&log_mtx);                /* may block behind logger */
        busy_ms(1);                                  /* drive servo / buzzer */
        pthread_mutex_unlock(&log_mtx);

        uint64_t lat = now_us() - t0;                /* response time Ri */
        if (lat > wcet) wcet = lat;
        n++;
        int late = lat > DEADLINE_US;
        if (late) miss++;
        printf("[actuator] servo=%d buzzer=%ds latency=%llu us WCET=%llu us %s (misses %ld/%ld)\n",
               c.servo_cmd, c.buzzer_sec,
               (unsigned long long)lat, (unsigned long long)wcet,
               late ? "** DEADLINE MISS **" : "ok", miss, n);
    }
    return NULL;
}

/* ---------- watchdog ---------- */
static void *watchdog_thread(void *arg)
{
    (void)arg;
    for (;;) {
        sleep(1);
        pthread_mutex_lock(&cmd_mtx);
        uint64_t last = last_cmd_us;
        pthread_mutex_unlock(&cmd_mtx);
        if (last && now_us() - last > 2000000)
            printf("[watchdog] NO COMMAND for %llu ms\n",
                   (unsigned long long)((now_us() - last) / 1000));
    }
    return NULL;
}

/* ---------- low priority logger (holds the shared mutex) ---------- */
static void *logger_thread(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&log_mtx);
        busy_ms(10);                                 /* "write log" */
        pthread_mutex_unlock(&log_mtx);
        usleep(10000);
    }
    return NULL;
}

/* ---------- medium priority CPU hog ---------- */
static void *hog_thread(void *arg)
{
    (void)arg;
    for (;;) {
        busy_ms(150);
        usleep(100000);
    }
    return NULL;
}

int main(int argc, char *argv[])
{
    mode = get_mode(argc, argv);
    printf("[actuator] mode = %s\n",
           mode == MODE_RESOLUTION ? "RESOLUTION (PTHREAD_PRIO_INHERIT)" : "BASELINE (no inheritance)");

    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    if (mode == MODE_RESOLUTION)
        pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    else                                         
        pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_NONE);
    pthread_mutex_init(&log_mtx, &ma);

    name_attach_t *att = name_attach(NULL, IPC_ACTUATOR_CHANNEL, 0);
    if (!att) { perror("name_attach"); return 1; }

    spawn(actuator_thread, PRIO_ACTUATOR);
    spawn(watchdog_thread, PRIO_WATCHDOG);
    spawn(hog_thread,      PRIO_HOG);
    spawn(logger_thread,   PRIO_LOGGER);

    struct sched_param sp = { .sched_priority = PRIO_RECEIVER };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    /* receiver loop: commands from the broker */
    ipc_buf_t buf;
    struct _msg_info info;
    for (;;) {
        int rcvid = MsgReceive(att->chid, &buf, sizeof(buf), &info);
        if (rcvid == -1) continue;
        uint64_t t0 = now_us();                      /* arrival time of the command */
        if (ipc_housekeeping(rcvid, &buf)) continue;

        ipc_reply_t r = { 0, 0, 0 };
        if (info.msglen != sizeof(actuator_msg_t) || buf.act.auth_token != IPC_SECURITY_MAGIC) {
            r.status_code = -1;
            MsgReply(rcvid, EOK, &r, sizeof(r));
            continue;
        }
        r.applied_servo      = buf.act.servo_cmd;
        r.applied_buzzer_sec = buf.act.buzzer_sec;
        MsgReply(rcvid, EOK, &r, sizeof(r));

        pthread_mutex_lock(&cmd_mtx);
        cmd = buf.act;
        cmd_time_us = last_cmd_us = t0;
        new_cmd = 1;
        pthread_cond_signal(&cmd_cv);
        pthread_mutex_unlock(&cmd_mtx);
    }
    return 0;
}
