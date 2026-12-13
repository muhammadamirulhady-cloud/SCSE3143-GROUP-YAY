/*
 * ipc_security_broker.c - Member 3: QNX IPC & Security Gateway
 * Usage: ./ipc_security_broker
 *
 * Receives sensor_msg_t from sensor_node, validates size + auth token,
 * decides the actuator command, forwards actuator_msg_t to actuator_ctrl
 * and telemetry_msg_t to telemetry_genai_client.
 * Also handles the anomaly pulse and _PULSE_CODE_DISCONNECT.
 */
#include <stdlib.h>
#include "shared_ipc.h"

int main(void)
{
    name_attach_t *att = name_attach(NULL, IPC_BROKER_CHANNEL, 0);
    if (!att) { perror("name_attach"); return 1; }
    printf("[broker] started, waiting for actuator and telemetry...\n");

    int act_coid = connect_retry(IPC_ACTUATOR_CHANNEL);
    int tel_coid = connect_retry(IPC_TELEMETRY_CHANNEL);
    printf("[broker] ready\n");

    ipc_buf_t buf;
    struct _msg_info info;
    long accepted = 0, rejected = 0;

    for (;;) {
        int rcvid = MsgReceive(att->chid, &buf, sizeof(buf), &info);
        if (rcvid == -1) continue;

        /* anomaly interrupt from the sensor node */
        if (rcvid == 0 && buf.pulse.code == PULSE_CODE_ANOMALY) {
            printf("[broker] ANOMALY pulse: %s\n",
                   buf.pulse.value.sival_int == ANOMALY_DANGER ? "FLOOD DANGER" : "sensor fault");
            continue;
        }
        if (ipc_housekeeping(rcvid, &buf)) continue;   /* connect / disconnect */

        /* security check: size + token */
        if (info.msglen != sizeof(sensor_msg_t) || buf.sensor.auth_token != IPC_SECURITY_MAGIC) {
            ipc_reply_t bad = { -1, 0, 0 };
            MsgReply(rcvid, EOK, &bad, sizeof(bad));
            rejected++;
            printf("[broker] REJECTED message (total rejected %ld)\n", rejected);
            continue;
        }

        sensor_msg_t *s = &buf.sensor;

        /* decide the actuator command */
        actuator_msg_t a;
        a.auth_token        = IPC_SECURITY_MAGIC;
        a.servo_cmd         = !s->request_conveyor_run ? 0 : (s->water_status >= 1 ? 2 : 1);
        a.water_alert_level = s->water_status;
        a.bin_alert_level   = s->bin_status;
        a.buzzer_sec        = (s->water_status == 2) ? 5
                            : (s->water_status == 1 || s->bin_status == 3) ? 3 : 0;

        ipc_reply_t ok = { 0, a.servo_cmd, a.buzzer_sec };
        MsgReply(rcvid, EOK, &ok, sizeof(ok));         /* unblock the sensor first */
        accepted++;

        /* route to actuator and telemetry */
        ipc_reply_t r;
        if (MsgSend(act_coid, &a, sizeof(a), &r, sizeof(r)) == -1)
            perror("[broker] MsgSend actuator");

        telemetry_msg_t t;
        t.sensor = *s;
        t.actuator = a;
        t.integrity_verified = true;
        if (MsgSend(tel_coid, &t, sizeof(t), &r, sizeof(r)) == -1)
            perror("[broker] MsgSend telemetry");

        if (accepted % 10 == 0)
            printf("[broker] accepted=%ld rejected=%ld servo=%d buzzer=%d\n",
                   accepted, rejected, a.servo_cmd, a.buzzer_sec);
    }
    return 0;
}
