#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <afunix.h>
#include <windows.h>

#include "../../include/cli/ipc.h"
#include "../../include/recorder/error.h"
#include "../../include/recorder/replay_save.h"
#include "../../include/json.h"
#include "../../include/log.h"

#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <limits.h>
#include <sys/stat.h>

#define GSR_IPC_MAX_REQUEST_NAME_SIZE 64
#define GSR_IPC_SHUTDOWN_SEND_TIMEOUT_MILLISECONDS 1000
#define GSR_IPC_WAKEUP_QUIT (1 << 0)
#define GSR_IPC_WAKEUP_COMPLETED_REQUEST (1 << 1)

typedef struct {
    int64_t id;
    char name[GSR_IPC_MAX_REQUEST_NAME_SIZE];
    sj_Value data;
    bool has_data;
    const char *request_end;
} gsr_ipc_request;

static bool string_is_only_whitespace(const char *str, size_t size) {
    for(size_t i = 0; i < size; ++i) {
        if(str[i] != ' ' && str[i] != '\t' && str[i] != '\r' && str[i] != '\n')
            return false;
    }
    return true;
}

static bool sock_set_nonblocking(SOCKET s) {
    u_long mode = 1;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
}

/* Create a loopback TCP socketpair to wake up select() reliably on Windows */
static bool create_wakeup_socketpair(gsr_ipc_socket_t out[2]) {
    out[0] = (gsr_ipc_socket_t)INVALID_SOCKET;
    out[1] = (gsr_ipc_socket_t)INVALID_SOCKET;

    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if(listener == INVALID_SOCKET)
        return false;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;

    int addrlen = (int)sizeof(addr);
    if(bind(listener, (struct sockaddr*)&addr, addrlen) != 0 ||
       getsockname(listener, (struct sockaddr*)&addr, &addrlen) != 0 ||
       listen(listener, 1) != 0)
    {
        closesocket(listener);
        return false;
    }

    SOCKET writer = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if(writer == INVALID_SOCKET || connect(writer, (struct sockaddr*)&addr, addrlen) != 0) {
        if(writer != INVALID_SOCKET) closesocket(writer);
        closesocket(listener);
        return false;
    }

    SOCKET reader = accept(listener, NULL, NULL);
    closesocket(listener);
    if(reader == INVALID_SOCKET) {
        closesocket(writer);
        return false;
    }

    sock_set_nonblocking(reader);
    out[0] = (gsr_ipc_socket_t)reader;
    out[1] = (gsr_ipc_socket_t)writer;
    return true;
}

static bool ipc_send_all_blocking(SOCKET s, const char *data, size_t size) {
    size_t offset = 0;
    while(offset < size) {
        const int sent = send(s, data + offset, (int)(size - offset), 0);
        if(sent > 0) {
            offset += (size_t)sent;
            continue;
        }
        const int err = WSAGetLastError();
        if(err == WSAEWOULDBLOCK) {
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(s, &wfds);
            struct timeval tv = { GSR_IPC_SHUTDOWN_SEND_TIMEOUT_MILLISECONDS / 1000, (GSR_IPC_SHUTDOWN_SEND_TIMEOUT_MILLISECONDS % 1000) * 1000 };
            if(select(0, NULL, &wfds, NULL, &tv) <= 0)
                return false;
            continue;
        }
        return false;
    }
    return true;
}

static bool ipc_client_send_data(gsr_ipc_client *client, const char *data, size_t size) {
    size_t offset = 0;
    if(client->send_buffer_size == 0) {
        while(offset < size) {
            const int sent = send((SOCKET)client->fd, data + offset, (int)(size - offset), 0);
            if(sent > 0) {
                offset += (size_t)sent;
                continue;
            }
            if(WSAGetLastError() == WSAEWOULDBLOCK)
                break;
            return false;
        }
    }

    const size_t remaining = size - offset;
    if(remaining == 0)
        return true;

    if(client->send_buffer_size + remaining > sizeof(client->send_buffer)) {
        gsr_log(GSR_LOG_LEVEL_WARNING, "gsr_ipc: client send buffer full, disconnecting");
        return false;
    }

    memcpy(client->send_buffer + client->send_buffer_size, data + offset, remaining);
    client->send_buffer_size += remaining;
    return true;
}

static bool ipc_client_flush_send_buffer(gsr_ipc_client *client) {
    if(client->send_buffer_size == 0)
        return true;

    size_t offset = 0;
    while(offset < client->send_buffer_size) {
        const int sent = send((SOCKET)client->fd, client->send_buffer + offset, (int)(client->send_buffer_size - offset), 0);
        if(sent > 0) {
            offset += (size_t)sent;
            continue;
        }
        if(WSAGetLastError() == WSAEWOULDBLOCK)
            break;
        return false;
    }

    memmove(client->send_buffer, client->send_buffer + offset, client->send_buffer_size - offset);
    client->send_buffer_size -= offset;
    return true;
}

static bool ipc_client_send_reply(gsr_ipc_client *client, int64_t id, bool success, const char *error_message, const char *data) {
    char reply[GSR_IPC_MAX_REPLY_SIZE];
    int reply_size = 0;

    if(success && data) {
        char escaped_data[GSR_IPC_MAX_ESCAPED_DATA_SIZE];
        gsr_json_escape_string(escaped_data, sizeof(escaped_data), data);
        reply_size = snprintf(reply, sizeof(reply), "{\"id\":%" PRIi64 ",\"result\":\"ok\",\"data\":\"%s\"}\n", id, escaped_data);
    } else if(success) {
        reply_size = snprintf(reply, sizeof(reply), "{\"id\":%" PRIi64 ",\"result\":\"ok\"}\n", id);
    } else {
        char escaped_error_message[GSR_IPC_MAX_ESCAPED_ERROR_MESSAGE_SIZE];
        gsr_json_escape_string(escaped_error_message, sizeof(escaped_error_message), error_message ? error_message : "");
        reply_size = snprintf(reply, sizeof(reply), "{\"id\":%" PRIi64 ",\"result\":\"error\",\"data\":\"%s\"}\n", id, escaped_error_message);
    }

    if(reply_size < 0 || reply_size >= (int)sizeof(reply))
        return false;

    return ipc_client_send_data(client, reply, (size_t)reply_size);
}

static bool ipc_request_parse(char *data, size_t size, gsr_ipc_request *request, char *error_message, size_t error_message_size) {
    memset(request, 0, sizeof(*request));
    request->request_end = data + size;

    sj_Reader reader = sj_reader(data, size);
    const sj_Value root = sj_read(&reader);
    if(root.type != SJ_OBJECT) {
        snprintf(error_message, error_message_size, "expected the request to be a json object");
        return false;
    }

    sj_Value id_value, name_value;
    bool has_id = false, has_name = false;
    sj_Value key, value;
    while(sj_iter_object(&reader, root, &key, &value)) {
        if(gsr_json_string_equals(&key, "id")) {
            id_value = value;
            has_id = true;
        } else if(gsr_json_string_equals(&key, "name")) {
            name_value = value;
            has_name = true;
        } else if(gsr_json_string_equals(&key, "data")) {
            request->data = value;
            request->has_data = true;
        }
    }

    if(reader.error) {
        snprintf(error_message, error_message_size, "failed to parse the request: %s", reader.error);
        return false;
    }
    if(!has_id || !gsr_json_number_to_int64(&id_value, &request->id)) {
        snprintf(error_message, error_message_size, "expected 'id' to be an integer");
        return false;
    }
    if(!has_name || name_value.type != SJ_STRING) {
        snprintf(error_message, error_message_size, "expected 'name' to be a string");
        return false;
    }

    snprintf(request->name, sizeof(request->name), "%.*s", (int)(name_value.end - name_value.start), name_value.start);
    return true;
}

static bool json_value_to_save_replay_seconds(const sj_Value *value, int *seconds, char *error_message, size_t error_message_size) {
    int64_t data_seconds = 0;
    if(!gsr_json_number_to_int64(value, &data_seconds) || data_seconds <= 0 || data_seconds > INT_MAX) {
        snprintf(error_message, error_message_size, "expected the number of seconds to save to be larger than 0");
        return false;
    }
    *seconds = (int)data_seconds;
    return true;
}

static bool ipc_request_get_save_replay_options(const gsr_ipc_request *request, int *seconds, bool *has_restart_replay, bool *restart_replay, char *error_message, size_t error_message_size) {
    *seconds = GSR_SAVE_REPLAY_SECONDS_FULL;
    *has_restart_replay = false;
    *restart_replay = false;
    if(!request->has_data || request->data.type == SJ_NULL)
        return true;

    if(request->data.type != SJ_OBJECT) {
        snprintf(error_message, error_message_size, "expected 'data' to be an object");
        return false;
    }

    sj_Reader reader = sj_reader(request->data.start, (size_t)(request->request_end - request->data.start));
    const sj_Value data = sj_read(&reader);
    sj_Value key, value;
    while(sj_iter_object(&reader, data, &key, &value)) {
        if(gsr_json_string_equals(&key, "seconds")) {
            if(value.type == SJ_NULL) continue;
            if(!json_value_to_save_replay_seconds(&value, seconds, error_message, error_message_size))
                return false;
        } else if(gsr_json_string_equals(&key, "restart-replay")) {
            if(value.type != SJ_BOOL) {
                snprintf(error_message, error_message_size, "expected 'restart-replay' to be true or false");
                return false;
            }
            *has_restart_replay = true;
            *restart_replay = gsr_json_string_equals(&value, "true");
        }
    }
    return reader.error == NULL;
}

static bool ipc_request_get_set_paused_state(const gsr_ipc_request *request, bool *paused, char *error_message, size_t error_message_size) {
    if(request->has_data && request->data.type == SJ_BOOL) {
        *paused = gsr_json_string_equals(&request->data, "true");
        return true;
    }
    snprintf(error_message, error_message_size, "expected 'data' to be true or false");
    return false;
}

static bool ipc_request_name_to_deferred_request_type(const char *name, gsr_ipc_deferred_request_type *type) {
    if(strcmp(name, "stop") == 0) { *type = GSR_IPC_DEFERRED_REQUEST_STOP; return true; }
    if(strcmp(name, "save-replay") == 0) { *type = GSR_IPC_DEFERRED_REQUEST_SAVE_REPLAY; return true; }
    if(strcmp(name, "stop-replay-recording") == 0) { *type = GSR_IPC_DEFERRED_REQUEST_STOP_REPLAY_RECORDING; return true; }
    return false;
}

static const char* deferred_request_already_pending_error(gsr_ipc_deferred_request_type type) {
    switch(type) {
        case GSR_IPC_DEFERRED_REQUEST_STOP:                  return "GPU Screen Recorder is already stopping";
        case GSR_IPC_DEFERRED_REQUEST_SAVE_REPLAY:           return "a replay is already being saved";
        case GSR_IPC_DEFERRED_REQUEST_STOP_REPLAY_RECORDING: return "the recording is already being stopped";
        default:                                             return "the request is already being handled";
    }
}

static const char* deferred_request_failed_error(gsr_ipc_deferred_request_type type) {
    switch(type) {
        case GSR_IPC_DEFERRED_REQUEST_STOP:                  return "failed to save the recording";
        case GSR_IPC_DEFERRED_REQUEST_SAVE_REPLAY:           return "failed to save the replay";
        case GSR_IPC_DEFERRED_REQUEST_STOP_REPLAY_RECORDING: return "failed to save the recording";
        default:                                             return "the request failed";
    }
}

static bool ipc_set_deferred_request_pending(gsr_ipc *self, gsr_ipc_deferred_request_type type, gsr_ipc_socket_t client_fd, int64_t request_id) {
    pthread_mutex_lock(&self->deferred_requests_mutex);
    gsr_ipc_deferred_request *dr = &self->deferred_requests[type];
    const bool was_empty = dr->state == GSR_IPC_DEFERRED_REQUEST_STATE_EMPTY;
    if(was_empty) {
        dr->state = GSR_IPC_DEFERRED_REQUEST_STATE_PENDING;
        dr->client_fd = client_fd;
        dr->request_id = request_id;
        dr->success = false;
        dr->has_filepath = false;
    }
    pthread_mutex_unlock(&self->deferred_requests_mutex);
    return was_empty;
}

static void ipc_clear_deferred_request(gsr_ipc *self, gsr_ipc_deferred_request_type type) {
    pthread_mutex_lock(&self->deferred_requests_mutex);
    self->deferred_requests[type].state = GSR_IPC_DEFERRED_REQUEST_STATE_EMPTY;
    pthread_mutex_unlock(&self->deferred_requests_mutex);
}

static bool ipc_handle_request(gsr_ipc *self, const gsr_ipc_request *request, char *error_message, size_t error_message_size) {
    if(strcmp(request->name, "stop") == 0)
        return self->handlers.stop(error_message, error_message_size, self->handlers.userdata);
    if(strcmp(request->name, "toggle-pause") == 0)
        return self->handlers.toggle_pause(error_message, error_message_size, self->handlers.userdata);
    if(strcmp(request->name, "set-paused") == 0) {
        bool paused = false;
        if(!ipc_request_get_set_paused_state(request, &paused, error_message, error_message_size))
            return false;
        return self->handlers.set_paused(paused, error_message, error_message_size, self->handlers.userdata);
    }
    if(strcmp(request->name, "toggle-replay-recording") == 0)
        return self->handlers.toggle_replay_recording(error_message, error_message_size, self->handlers.userdata);
    if(strcmp(request->name, "start-replay-recording") == 0)
        return self->handlers.start_replay_recording(error_message, error_message_size, self->handlers.userdata);
    if(strcmp(request->name, "stop-replay-recording") == 0)
        return self->handlers.stop_replay_recording(error_message, error_message_size, self->handlers.userdata);
    if(strcmp(request->name, "save-replay") == 0) {
        int seconds = GSR_SAVE_REPLAY_SECONDS_FULL;
        bool has_restart_replay = false, restart_replay = false;
        if(!ipc_request_get_save_replay_options(request, &seconds, &has_restart_replay, &restart_replay, error_message, error_message_size))
            return false;
        return self->handlers.save_replay(seconds, has_restart_replay, restart_replay, error_message, error_message_size, self->handlers.userdata);
    }
    snprintf(error_message, error_message_size, "unknown request name '%s'", request->name);
    return false;
}

static bool ipc_client_on_request(gsr_ipc *self, gsr_ipc_client *client) {
    if(client->request_too_large)
        return ipc_client_send_reply(client, 0, false, "the request is too large", NULL);
    if(string_is_only_whitespace(client->request, client->request_size))
        return ipc_client_send_reply(client, 0, false, "the request is empty", NULL);

    char error_message[GSR_IPC_MAX_ERROR_MESSAGE_SIZE];
    error_message[0] = '\0';

    gsr_ipc_request request;
    if(!ipc_request_parse(client->request, client->request_size, &request, error_message, sizeof(error_message)))
        return ipc_client_send_reply(client, request.id, false, error_message, NULL);

    gsr_ipc_deferred_request_type deferred_type;
    const bool deferred = ipc_request_name_to_deferred_request_type(request.name, &deferred_type);
    if(deferred && !ipc_set_deferred_request_pending(self, deferred_type, client->fd, request.id))
        return ipc_client_send_reply(client, request.id, false, deferred_request_already_pending_error(deferred_type), NULL);

    if(!ipc_handle_request(self, &request, error_message, sizeof(error_message))) {
        if(deferred)
            ipc_clear_deferred_request(self, deferred_type);
        return ipc_client_send_reply(client, request.id, false, error_message, NULL);
    }

    if(deferred)
        return true;

    return ipc_client_send_reply(client, request.id, true, NULL, NULL);
}

static bool ipc_client_on_byte(gsr_ipc *self, gsr_ipc_client *client, char c) {
    if(c != '\n') {
        if(client->request_size < GSR_IPC_MAX_REQUEST_SIZE)
            client->request[client->request_size++] = c;
        else
            client->request_too_large = true;
        return true;
    }
    const bool keep = ipc_client_on_request(self, client);
    client->request_size = 0;
    client->request_too_large = false;
    return keep;
}

static bool ipc_client_receive(gsr_ipc *self, gsr_ipc_client *client) {
    for(;;) {
        char buffer[1024];
        const int n = recv((SOCKET)client->fd, buffer, (int)sizeof(buffer), 0);
        if(n == 0)
            return false;
        if(n == SOCKET_ERROR) {
            return WSAGetLastError() == WSAEWOULDBLOCK;
        }
        for(int i = 0; i < n; ++i) {
            if(!ipc_client_on_byte(self, client, buffer[i]))
                return false;
        }
    }
}

static void ipc_add_client(gsr_ipc *self, SOCKET client_sock) {
    if(self->num_clients == GSR_IPC_MAX_CLIENTS) {
        closesocket(client_sock);
        return;
    }
    sock_set_nonblocking(client_sock);
    gsr_ipc_client *client = &self->clients[self->num_clients++];
    client->fd = (gsr_ipc_socket_t)client_sock;
    client->request_size = 0;
    client->request_too_large = false;
    client->send_buffer_size = 0;
}

static void ipc_remove_client(gsr_ipc *self, int index) {
    const gsr_ipc_socket_t cfd = self->clients[index].fd;
    pthread_mutex_lock(&self->deferred_requests_mutex);
    for(int i = 0; i < GSR_IPC_DEFERRED_REQUEST_TYPE_COUNT; ++i) {
        if(self->deferred_requests[i].state != GSR_IPC_DEFERRED_REQUEST_STATE_EMPTY &&
           self->deferred_requests[i].client_fd == cfd)
            self->deferred_requests[i].state = GSR_IPC_DEFERRED_REQUEST_STATE_EMPTY;
    }
    pthread_mutex_unlock(&self->deferred_requests_mutex);

    closesocket((SOCKET)cfd);
    for(int i = index; i < self->num_clients - 1; ++i)
        self->clients[i] = self->clients[i + 1];
    --self->num_clients;
}

static int ipc_find_client_index_by_fd(const gsr_ipc *self, gsr_ipc_socket_t fd) {
    for(int i = 0; i < self->num_clients; ++i) {
        if(self->clients[i].fd == fd)
            return i;
    }
    return -1;
}

static void ipc_send_completed_request_replies(gsr_ipc *self) {
    for(int i = 0; i < GSR_IPC_DEFERRED_REQUEST_TYPE_COUNT; ++i) {
        pthread_mutex_lock(&self->deferred_requests_mutex);
        const gsr_ipc_deferred_request dr = self->deferred_requests[i];
        if(dr.state == GSR_IPC_DEFERRED_REQUEST_STATE_COMPLETED)
            self->deferred_requests[i].state = GSR_IPC_DEFERRED_REQUEST_STATE_EMPTY;
        pthread_mutex_unlock(&self->deferred_requests_mutex);

        if(dr.state != GSR_IPC_DEFERRED_REQUEST_STATE_COMPLETED)
            continue;

        const int ci = ipc_find_client_index_by_fd(self, dr.client_fd);
        if(ci == -1)
            continue;

        const char *err = deferred_request_failed_error((gsr_ipc_deferred_request_type)i);
        const char *fp = dr.has_filepath ? dr.filepath : NULL;
        if(!ipc_client_send_reply(&self->clients[ci], dr.request_id, dr.success, err, fp))
            ipc_remove_client(self, ci);
    }
}

static void ipc_fail_pending_requests(gsr_ipc *self) {
    for(int i = 0; i < GSR_IPC_DEFERRED_REQUEST_TYPE_COUNT; ++i) {
        pthread_mutex_lock(&self->deferred_requests_mutex);
        const gsr_ipc_deferred_request dr = self->deferred_requests[i];
        self->deferred_requests[i].state = GSR_IPC_DEFERRED_REQUEST_STATE_EMPTY;
        pthread_mutex_unlock(&self->deferred_requests_mutex);

        if(dr.state != GSR_IPC_DEFERRED_REQUEST_STATE_PENDING)
            continue;

        const int ci = ipc_find_client_index_by_fd(self, dr.client_fd);
        if(ci == -1)
            continue;

        if(!ipc_client_send_reply(&self->clients[ci], dr.request_id, false, "GPU Screen Recorder exited before the request finished", NULL))
            ipc_remove_client(self, ci);
    }
}

static void ipc_flush_clients_blocking(gsr_ipc *self) {
    for(int i = 0; i < self->num_clients; ++i) {
        gsr_ipc_client *c = &self->clients[i];
        if(c->send_buffer_size > 0)
            ipc_send_all_blocking((SOCKET)c->fd, c->send_buffer, c->send_buffer_size);
        c->send_buffer_size = 0;
    }
}

static int ipc_drain_wakeup(gsr_ipc *self) {
    int flags = 0;
    char buf[64];
    for(;;) {
        int n = recv((SOCKET)self->wakeup_sockets[0], buf, (int)sizeof(buf), 0);
        if(n <= 0)
            break;
        for(int i = 0; i < n; ++i) {
            if(buf[i] == 'q') flags |= GSR_IPC_WAKEUP_QUIT;
            else if(buf[i] == 'c') flags |= GSR_IPC_WAKEUP_COMPLETED_REQUEST;
        }
    }
    return flags;
}

static void ipc_wakeup_thread(gsr_ipc *self, char v) {
    send((SOCKET)self->wakeup_sockets[1], &v, 1, 0);
}

static void* ipc_thread(void *userdata) {
    gsr_ipc *self = userdata;
    bool running = true;

    while(running) {
        fd_set rfds, wfds;
        FD_ZERO(&rfds);
        FD_ZERO(&wfds);
        FD_SET((SOCKET)self->wakeup_sockets[0], &rfds);
        FD_SET((SOCKET)self->socket_fd, &rfds);
        for(int i = 0; i < self->num_clients; ++i) {
            FD_SET((SOCKET)self->clients[i].fd, &rfds);
            if(self->clients[i].send_buffer_size > 0)
                FD_SET((SOCKET)self->clients[i].fd, &wfds);
        }

        const int ready = select(0, &rfds, &wfds, NULL, NULL);
        if(ready == SOCKET_ERROR)
            break;

        if(FD_ISSET((SOCKET)self->wakeup_sockets[0], &rfds)) {
            const int flags = ipc_drain_wakeup(self);
            if(flags & GSR_IPC_WAKEUP_COMPLETED_REQUEST)
                ipc_send_completed_request_replies(self);
            if(flags & GSR_IPC_WAKEUP_QUIT)
                running = false;
        }

        if(FD_ISSET((SOCKET)self->socket_fd, &rfds)) {
            for(;;) {
                SOCKET cs = accept((SOCKET)self->socket_fd, NULL, NULL);
                if(cs == INVALID_SOCKET)
                    break;
                ipc_add_client(self, cs);
            }
        }

        for(int i = self->num_clients - 1; i >= 0; --i) {
            gsr_ipc_client *c = &self->clients[i];
            bool keep = true;
            if(FD_ISSET((SOCKET)c->fd, &rfds))
                keep = ipc_client_receive(self, c);
            if(keep && FD_ISSET((SOCKET)c->fd, &wfds))
                keep = ipc_client_flush_send_buffer(c);
            if(!keep)
                ipc_remove_client(self, i);
        }
    }

    ipc_send_completed_request_replies(self);
    ipc_fail_pending_requests(self);
    ipc_flush_clients_blocking(self);
    return NULL;
}

static bool ipc_socket_filepath_in_use(const char *socket_filepath) {
    SOCKADDR_UN addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", socket_filepath);

    SOCKET s = socket(AF_UNIX, SOCK_STREAM, 0);
    if(s == INVALID_SOCKET)
        return true;

    const bool in_use = connect(s, (const struct sockaddr*)&addr, (int)sizeof(addr)) == 0;
    closesocket(s);
    return in_use;
}

int gsr_ipc_init(gsr_ipc *self, const char *socket_filepath) {
    memset(self, 0, sizeof(*self));
    self->socket_fd = (gsr_ipc_socket_t)INVALID_SOCKET;
    self->wakeup_sockets[0] = (gsr_ipc_socket_t)INVALID_SOCKET;
    self->wakeup_sockets[1] = (gsr_ipc_socket_t)INVALID_SOCKET;

    WSADATA wsa;
    if(WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_ipc_init: WSAStartup failed");
        return GSR_ERROR_GENERIC;
    }
    self->wsa_initialized = true;

    SOCKADDR_UN addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if(snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", socket_filepath) >= (int)sizeof(addr.sun_path)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_ipc_init: socket path too long: \"%s\"", socket_filepath);
        goto fail;
    }
    snprintf(self->socket_filepath, sizeof(self->socket_filepath), "%s", socket_filepath);

    WCHAR wsocket_path[MAX_PATH];
    wsocket_path[0] = L'\0';
    MultiByteToWideChar(CP_UTF8, 0, socket_filepath, -1, wsocket_path, MAX_PATH);
    if(wsocket_path[0] != L'\0' && GetFileAttributesW(wsocket_path) != INVALID_FILE_ATTRIBUTES) {
        if(ipc_socket_filepath_in_use(socket_filepath)) {
            gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_ipc_init: another program is already listening on \"%s\"", socket_filepath);
            goto fail;
        }
        DeleteFileW(wsocket_path);
    }

    SOCKET srv = socket(AF_UNIX, SOCK_STREAM, 0);
    if(srv == INVALID_SOCKET) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_ipc_init: AF_UNIX socket creation failed (%d)", WSAGetLastError());
        goto fail;
    }
    self->socket_fd = (gsr_ipc_socket_t)srv;
    sock_set_nonblocking(srv);

    if(bind(srv, (const struct sockaddr*)&addr, (int)sizeof(addr)) != 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_ipc_init: bind failed on \"%s\" (%d)", socket_filepath, WSAGetLastError());
        goto fail;
    }
    self->socket_bound = true;

    if(listen(srv, GSR_IPC_MAX_CLIENTS) != 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_ipc_init: listen failed (%d)", WSAGetLastError());
        goto fail;
    }

    if(!create_wakeup_socketpair(self->wakeup_sockets)) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_ipc_init: failed to create wakeup socketpair");
        goto fail;
    }

    if(pthread_mutex_init(&self->deferred_requests_mutex, NULL) != 0)
        goto fail;
    self->deferred_requests_mutex_created = true;

    self->initialized = true;
    return GSR_ERROR_OK;

fail:
    gsr_ipc_deinit(self);
    return GSR_ERROR_GENERIC;
}

void gsr_ipc_deinit(gsr_ipc *self) {
    gsr_ipc_stop(self);

    for(int i = 0; i < self->num_clients; ++i)
        closesocket((SOCKET)self->clients[i].fd);
    self->num_clients = 0;

    if(self->wakeup_sockets[0] != (gsr_ipc_socket_t)INVALID_SOCKET) {
        closesocket((SOCKET)self->wakeup_sockets[0]);
        self->wakeup_sockets[0] = (gsr_ipc_socket_t)INVALID_SOCKET;
    }
    if(self->wakeup_sockets[1] != (gsr_ipc_socket_t)INVALID_SOCKET) {
        closesocket((SOCKET)self->wakeup_sockets[1]);
        self->wakeup_sockets[1] = (gsr_ipc_socket_t)INVALID_SOCKET;
    }
    if(self->socket_fd != (gsr_ipc_socket_t)INVALID_SOCKET) {
        closesocket((SOCKET)self->socket_fd);
        self->socket_fd = (gsr_ipc_socket_t)INVALID_SOCKET;
    }
    if(self->socket_bound) {
        WCHAR wsocket_path[MAX_PATH];
        wsocket_path[0] = L'\0';
        MultiByteToWideChar(CP_UTF8, 0, self->socket_filepath, -1, wsocket_path, MAX_PATH);
        if(wsocket_path[0] != L'\0')
            DeleteFileW(wsocket_path);
        self->socket_bound = false;
    }
    if(self->deferred_requests_mutex_created) {
        pthread_mutex_destroy(&self->deferred_requests_mutex);
        self->deferred_requests_mutex_created = false;
    }
    if(self->wsa_initialized) {
        WSACleanup();
        self->wsa_initialized = false;
    }
    self->initialized = false;
}

int gsr_ipc_start(gsr_ipc *self, const gsr_ipc_handlers *handlers) {
    if(!self->initialized)
        return GSR_ERROR_OK;

    self->handlers = *handlers;
    if(pthread_create(&self->thread, NULL, ipc_thread, self) != 0) {
        gsr_log(GSR_LOG_LEVEL_ERROR, "gsr_ipc_start: failed to create thread");
        return GSR_ERROR_GENERIC;
    }
    self->thread_running = true;
    return GSR_ERROR_OK;
}

void gsr_ipc_stop(gsr_ipc *self) {
    if(!self->thread_running)
        return;

    ipc_wakeup_thread(self, 'q');
    pthread_join(self->thread, NULL);
    self->thread_running = false;
}

void gsr_ipc_complete_request(gsr_ipc *self, gsr_ipc_deferred_request_type type, bool success, const char *filepath) {
    if(!self->initialized || !self->thread_running)
        return;

    bool should_wakeup = false;
    pthread_mutex_lock(&self->deferred_requests_mutex);
    gsr_ipc_deferred_request *dr = &self->deferred_requests[type];
    if(dr->state == GSR_IPC_DEFERRED_REQUEST_STATE_PENDING) {
        dr->state = GSR_IPC_DEFERRED_REQUEST_STATE_COMPLETED;
        dr->success = success;
        dr->has_filepath = filepath != NULL;
        if(filepath)
            snprintf(dr->filepath, sizeof(dr->filepath), "%s", filepath);
        else
            dr->filepath[0] = '\0';
        should_wakeup = true;
    }
    pthread_mutex_unlock(&self->deferred_requests_mutex);

    if(should_wakeup)
        ipc_wakeup_thread(self, 'c');
}

#endif /* _WIN32 */
