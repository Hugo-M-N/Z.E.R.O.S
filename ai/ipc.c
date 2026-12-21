/* Activa extensiones POSIX con -std=c11 */
#define _POSIX_C_SOURCE 200809L

/*
 * ipc.c — Implementación del protocolo IPC shell ↔ AI daemon
 *
 * Protocolo de texto sobre Unix sockets (AF_UNIX, SOCK_STREAM).
 * Formato: TYPE LENGTH PAYLOAD\n
 *
 * Ejemplo de traza:
 *   → ASK 12 ¿qué hace esto?
 *   ← REPLY 42 La función lee un inodo del filesystem...
 *   ← ALERT 38 WARN T1: 78.1°C超umbral
 */

#include "ipc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/uio.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>

/* ══════════════════════════════════════════════════════════
 * Utilidades
 * ══════════════════════════════════════════════════════════ */

const char *ipc_msg_type_name(ipc_msg_type_t type) {
    switch (type) {
    case IPC_MSG_NONE:     return "NONE";
    case IPC_MSG_EVENT:    return "EVENT";
    case IPC_MSG_ASK:      return "ASK";
    case IPC_MSG_STATUS:   return "STATUS";
    case IPC_MSG_CONFIG:   return "CONFIG";
    case IPC_MSG_SHUTDOWN: return "SHUTDOWN";
    case IPC_MSG_REPLY:    return "REPLY";
    case IPC_MSG_ALERT:    return "ALERT";
    case IPC_MSG_SUGGEST:  return "SUGGEST";
    case IPC_MSG_PROGRESS: return "PROGRESS";
    case IPC_MSG_INFO:     return "INFO";
    }
    return "UNKNOWN";
}

const char *ipc_alert_level_name(ipc_alert_level_t level) {
    switch (level) {
    case IPC_ALERT_INFO:  return "INFO";
    case IPC_ALERT_WARN:  return "WARN";
    case IPC_ALERT_ERROR: return "ERROR";
    case IPC_ALERT_CRIT:  return "CRIT";
    }
    return "UNKNOWN";
}

/* ══════════════════════════════════════════════════════════
 * Server: crear socket del daemon
 * ══════════════════════════════════════════════════════════ */

int ipc_server_create(void) {
    /* Borrar socket viejo si existe */
    unlink(AI_SOCK_PATH);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("ipc: socket");
        return -1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, AI_SOCK_PATH, sizeof(addr.sun_path) - 1);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("ipc: bind");
        close(fd);
        return -1;
    }

    /* Permisos: solo el usuario actual puede conectarse */
    chmod(AI_SOCK_PATH, 0600);

    if (listen(fd, 5) < 0) {
        perror("ipc: listen");
        close(fd);
        unlink(AI_SOCK_PATH);
        return -1;
    }

    return fd;
}

int ipc_server_accept(int server_fd) {
    int client_fd = accept(server_fd, NULL, NULL);
    if (client_fd < 0) {
        if (errno != EINTR)
            perror("ipc: accept");
        return -1;
    }
    return client_fd;
}

/* ══════════════════════════════════════════════════════════
 * Conexión del cliente (shell)
 * ══════════════════════════════════════════════════════════ */

int ipc_connect(void) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("ipc: socket");
        return -1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, AI_SOCK_PATH, sizeof(addr.sun_path) - 1);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        /* No es error — simplemente el daemon no está corriendo */
        close(fd);
        return -1;
    }

    return fd;
}

void ipc_close(int fd) {
    if (fd >= 0) close(fd);
}

/* ══════════════════════════════════════════════════════════
 * Envío de mensajes
 *
 * Formato en wire: "TYPE LENGTH PAYLOAD\n"
 * - TYPE: nombre del tipo (ASK, REPLY, etc.)
 * - LENGTH: longitud del payload en bytes (decimal, sin padding)
 * - PAYLOAD: contenido del mensaje
 * - '\n': terminador de mensaje
 * ══════════════════════════════════════════════════════════ */

int ipc_send(int fd, ipc_msg_type_t type, const char *payload) {
    if (fd < 0 || !payload) return -1;

    const char *type_name = ipc_msg_type_name(type);
    size_t payload_len = strlen(payload);

    /* "TYPE LENGTH PAYLOAD\n" */
    char header[64];
    int header_len = snprintf(header, sizeof(header), "%s %zu ", type_name, payload_len);

    /* Enviar header + payload + newline */
    struct iovec iov[3];
    iov[0].iov_base = header;
    iov[0].iov_len  = header_len;
    iov[1].iov_base = (void *)payload;
    iov[1].iov_len  = payload_len;
    iov[2].iov_base = "\n";
    iov[2].iov_len  = 1;

    ssize_t total = header_len + payload_len + 1;
    ssize_t sent = writev(fd, iov, 3);
    if (sent != total) {
        perror("ipc: writev");
        return -1;
    }

    return 0;
}

int ipc_send_event(int fd, const char *event_type, const char *data) {
    char payload[4096];
    snprintf(payload, sizeof(payload), "%s %s", event_type, data);
    return ipc_send(fd, IPC_MSG_EVENT, payload);
}

int ipc_send_ask(int fd, const char *question) {
    return ipc_send(fd, IPC_MSG_ASK, question);
}

int ipc_send_reply(int fd, const char *answer) {
    return ipc_send(fd, IPC_MSG_REPLY, answer);
}

int ipc_send_alert(int fd, ipc_alert_level_t level, const char *message) {
    char payload[4096];
    snprintf(payload, sizeof(payload), "%s %s", ipc_alert_level_name(level), message);
    return ipc_send(fd, IPC_MSG_ALERT, payload);
}

int ipc_send_suggest(int fd, const char *command) {
    return ipc_send(fd, IPC_MSG_SUGGEST, command);
}

/* ══════════════════════════════════════════════════════════
 * Recepción de mensajes
 *
 * Lee del socket hasta encontrar '\n', parsea "TYPE LEN PAYLOAD".
 * ══════════════════════════════════════════════════════════ */

int ipc_recv(int fd, ipc_msg_t *msg) {
    if (fd < 0 || !msg) return -1;
    memset(msg, 0, sizeof(*msg));

    /* Buffer circular para leer byte a byte hasta '\n' */
    char buf[8192];
    int  buf_len = 0;

    while (buf_len < (int)sizeof(buf) - 1) {
        ssize_t n = read(fd, &buf[buf_len], 1);
        if (n <= 0) return -1;  /* desconexión o error */
        if (buf[buf_len] == '\n') {
            buf[buf_len] = '\0';
            break;
        }
        buf_len++;
    }

    if (buf_len == 0) return -1;

    /* Parsear: "TYPE LENGTH PAYLOAD" */
    char type_str[32] = {0};
    size_t payload_len = 0;

    int scanned = sscanf(buf, "%31s %zu", type_str, &payload_len);
    if (scanned < 2) return -1;

    /* Encontrar el payload (después de "TYPE LENGTH ") */
    char *payload_start = strchr(buf, ' ');
    if (!payload_start) return -1;
    payload_start = strchr(payload_start + 1, ' ');
    if (!payload_start) return -1;
    payload_start++;  /* saltar el espacio */

    /* Mapear string a tipo */
    if      (strcmp(type_str, "EVENT")    == 0) msg->type = IPC_MSG_EVENT;
    else if (strcmp(type_str, "ASK")      == 0) msg->type = IPC_MSG_ASK;
    else if (strcmp(type_str, "STATUS")   == 0) msg->type = IPC_MSG_STATUS;
    else if (strcmp(type_str, "CONFIG")   == 0) msg->type = IPC_MSG_CONFIG;
    else if (strcmp(type_str, "SHUTDOWN") == 0) msg->type = IPC_MSG_SHUTDOWN;
    else if (strcmp(type_str, "REPLY")    == 0) msg->type = IPC_MSG_REPLY;
    else if (strcmp(type_str, "ALERT")    == 0) msg->type = IPC_MSG_ALERT;
    else if (strcmp(type_str, "SUGGEST")  == 0) msg->type = IPC_MSG_SUGGEST;
    else if (strcmp(type_str, "PROGRESS") == 0) msg->type = IPC_MSG_PROGRESS;
    else if (strcmp(type_str, "INFO")     == 0) msg->type = IPC_MSG_INFO;
    else msg->type = IPC_MSG_NONE;

    /* Copiar payload (limitado al tamaño del buffer) */
    size_t copy_len = payload_len;
    if (copy_len >= sizeof(msg->payload))
        copy_len = sizeof(msg->payload) - 1;
    memcpy(msg->payload, payload_start, copy_len);
    msg->payload[copy_len] = '\0';

    return 0;
}
