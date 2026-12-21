/* Activa extensiones POSIX con -std=c11 */
#define _POSIX_C_SOURCE 200809L

#ifndef AI_IPC_H
#define AI_IPC_H

/*
 * ipc.h — Protocolo IPC para la comunicación shell ↔ AI daemon
 *
 * Usa Unix sockets (AF_UNIX, SOCK_STREAM) en /tmp/zeros_ai.sock.
 * Protocolo basado en texto:TYPE LENGTH PAYLOAD\n
 *
 * Flujo típico:
 *   Shell envía:  ASK 12 ¿qué hace esto?\n
 *   Daemon responde: REPLY 42 La función lee un inodo del filesystem...\n
 *
 * El daemon también puede enviar mensajes espontáneos:
 *   ALERT 38 WARN T1: 78.1°C超过umbral\n
 *   SUGGEST 29 ¿Quieres ejecutar make clean?\n
 *
 * Diseño:
 *   - Simple: texto plano, fácil de debugear con netcat
 *   - Extensible: añadir tipos nuevos sin romper clientes viejos
 *   - Bidireccional: tanto shell como daemon pueden iniciar comunicación
 */

#include <stdint.h>
#include <stddef.h>

/* ── Socket path ───────────────────────────────────────── */

#define AI_SOCK_PATH  "/tmp/zeros_ai.sock"

/* ── Tipos de mensaje ──────────────────────────────────── */

typedef enum {
    IPC_MSG_NONE     = 0,

    /* Shell → Daemon */
    IPC_MSG_EVENT    = 1,   /* EVENT <tipo> <datos>         — notificar evento */
    IPC_MSG_ASK      = 2,   /* ASK <pregunta>               — preguntar al modelo */
    IPC_MSG_STATUS   = 3,   /* STATUS                        — consultar estado */
    IPC_MSG_CONFIG   = 4,   /* CONFIG <key> <value>          — cambiar configuración */
    IPC_MSG_SHUTDOWN = 5,   /* SHUTDOWN                      — apagar daemon */

    /* Daemon → Shell */
    IPC_MSG_REPLY    = 10,  /* REPLY <respuesta>             — respuesta del modelo */
    IPC_MSG_ALERT    = 11,  /* ALERT <nivel> <mensaje>       — alerta de anomalía */
    IPC_MSG_SUGGEST  = 12,  /* SUGGEST <comando>             — sugerencia de comando */
    IPC_MSG_PROGRESS = 13,  /* PROGRESS <percent> <msg>      — progreso de carga */
    IPC_MSG_INFO     = 14,  /* INFO <mensaje>                — información general */
} ipc_msg_type_t;

/* ── Niveles de alerta ─────────────────────────────────── */

typedef enum {
    IPC_ALERT_INFO   = 0,   /* Informativo */
    IPC_ALERT_WARN   = 1,   /* Advertencia */
    IPC_ALERT_ERROR  = 2,   /* Error */
    IPC_ALERT_CRIT   = 3,   /* Crítico */
} ipc_alert_level_t;

/* ── Estructura de mensaje parseado ────────────────────── */

typedef struct {
    ipc_msg_type_t type;
    char           payload[4096];
} ipc_msg_t;

/* ── API de conexión ───────────────────────────────────── */

/* Conectar al daemon (devuelve fd del socket, -1 si falla) */
int ipc_connect(void);

/* Aceptar una conexión de cliente (devuelve fd del cliente, -1 si falla) */
int ipc_server_accept(int server_fd);

/* Cerrar una conexión */
void ipc_close(int fd);

/* ── API de envío ──────────────────────────────────────── */

/* Enviar un mensaje raw (type + payload) */
int ipc_send(int fd, ipc_msg_type_t type, const char *payload);

/* Enviar un evento: EVENT <event_type> <data> */
int ipc_send_event(int fd, const char *event_type, const char *data);

/* Enviar una pregunta: ASK <question> */
int ipc_send_ask(int fd, const char *question);

/* Enviar una respuesta: REPLY <answer> */
int ipc_send_reply(int fd, const char *answer);

/* Enviar una alerta: ALERT <level> <message> */
int ipc_send_alert(int fd, ipc_alert_level_t level, const char *message);

/* Enviar una sugerencia: SUGGEST <command> */
int ipc_send_suggest(int fd, const char *command);

/* ── API de recepción ──────────────────────────────────── */

/* Recibir un mensaje (bloqueante). Devuelve 0 si OK, -1 si error/desconexión */
int ipc_recv(int fd, ipc_msg_t *msg);

/* ── Server: crear el socket del daemon ────────────────── */

/* Crear y bindear el socket del daemon. Devuelve fd del server, -1 si falla */
int ipc_server_create(void);

/* ── Utilidades ────────────────────────────────────────── */

/* Nombre legible de un tipo de mensaje (para logging) */
const char *ipc_msg_type_name(ipc_msg_type_t type);

/* Nombre legible de un nivel de alerta */
const char *ipc_alert_level_name(ipc_alert_level_t level);

#endif /* AI_IPC_H */
