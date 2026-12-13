/*
 * telemetry_genai_client.c - Member 4: Analytics, GenAI Offloader & Fault Injection
 * Usage: ./telemetry_genai_client [stress]
 *
 * Receives telemetry_msg_t from the broker, builds a JSON string and a
 * lower-priority worker thread sends it by UDP to the host dashboard / GenAI script.
 * 'stress' starts a low-priority CPU-load thread (fault-injection trigger).
 *
 * HOST_IP 10.0.2.2 = the host PC when the VM uses a NAT network adapter.
 */
#include <stdlib.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "shared_ipc.h"

#define HOST_IP    "10.0.2.2"
#define HOST_PORT  5005

static char json[512];
static int  has_json = 0;
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  cv  = PTHREAD_COND_INITIALIZER;

/* ---------- low priority worker: UDP bridge to host ---------- */
static void *sender(void *arg)
{
    char out[512];
    struct sockaddr_in to;
    (void)arg;

    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port   = htons(HOST_PORT);
    inet_pton(AF_INET, HOST_IP, &to.sin_addr);

    for (;;) {
        pthread_mutex_lock(&mtx);
        while (!has_json) pthread_cond_wait(&cv, &mtx);
        strcpy(out, json);
        has_json = 0;
        pthread_mutex_unlock(&mtx);
        sendto(sock, out, strlen(out), 0, (struct sockaddr *)&to, sizeof(to));
    }
    return NULL;
}

/* ---------- fault injection: CPU load ---------- */
static void *stress(void *arg)
{
    (void)arg;
    for (;;) ;
    return NULL;
}

int main(int argc, char *argv[])
{
    name_attach_t *att = name_attach(NULL, IPC_TELEMETRY_CHANNEL, 0);
    if (!att) { perror("name_attach"); return 1; }

    pthread_t th;
    pthread_create(&th, NULL, sender, NULL);
    pthread_setschedprio(th, 8);                       /* below default 10 */

    if (argc > 1 && strcmp(argv[1], "stress") == 0) {
        pthread_create(&th, NULL, stress, NULL);
        pthread_setschedprio(th, 5);
        printf("[telemetry] STRESS thread started\n");
    }
    printf("[telemetry] ready, sending UDP to %s:%d\n", HOST_IP, HOST_PORT);

    ipc_buf_t buf;
    struct _msg_info info;
    long n = 0;

    for (;;) {
        int rcvid = MsgReceive(att->chid, &buf, sizeof(buf), &info);
        if (rcvid == -1) continue;
        if (ipc_housekeeping(rcvid, &buf)) continue;

        ipc_reply_t r = { 0, 0, 0 };
        if (info.msglen != sizeof(telemetry_msg_t) || !buf.tel.integrity_verified) {
            r.status_code = -1;
            MsgReply(rcvid, EOK, &r, sizeof(r));
            continue;
        }
        MsgReply(rcvid, EOK, &r, sizeof(r));

        telemetry_msg_t *t = &buf.tel;
        pthread_mutex_lock(&mtx);
        snprintf(json, sizeof(json),
                 "{\"rain\":%d,\"water_cm\":%.1f,\"water_status\":%d,"
                 "\"bin_cm\":%.1f,\"bin_status\":%d,\"temp_c\":%.1f,\"hum_pct\":%.1f,"
                 "\"servo\":%d,\"buzzer_s\":%d,\"ts_ms\":%llu}",
                 t->sensor.is_raining, t->sensor.water_dist_cm, t->sensor.water_status,
                 t->sensor.trash_dist_cm, t->sensor.bin_status,
                 t->sensor.temperature_c, t->sensor.humidity_pct,
                 t->actuator.servo_cmd, t->actuator.buzzer_sec,
                 (unsigned long long)t->sensor.timestamp_ms);
        has_json = 1;
        pthread_cond_signal(&cv);
        pthread_mutex_unlock(&mtx);

        if (++n % 10 == 0) printf("[telemetry] %ld packets: %s\n", n, json);
    }
    return 0;
}