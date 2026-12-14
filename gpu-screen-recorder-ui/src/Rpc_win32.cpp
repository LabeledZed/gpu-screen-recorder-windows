#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <afunix.h>
#include <windows.h>
#undef ERROR
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../include/Rpc.hpp"
#include "../include/Win32Compat.hpp"

namespace gsr {

static void ensure_wsa_rpc() {
    static bool inited = false;
    if(!inited) {
        WSADATA wd;
        WSAStartup(MAKEWORD(2, 2), &wd);
        inited = true;
    }
}

static bool build_win32_sock_path(const char *name, std::string &out_path, SOCKADDR_UN *addr) {
    WCHAR wtmp[MAX_PATH];
    DWORD wlen = GetTempPathW(MAX_PATH, wtmp);
    if(wlen == 0 || wlen >= MAX_PATH)
        wcscpy(wtmp, L"C:\\Windows\\Temp\\");
    WCHAR wshort[MAX_PATH];
    DWORD slen = GetShortPathNameW(wtmp, wshort, MAX_PATH);
    std::string tmp_dir = win32_wide_to_utf8((slen > 0 && slen < MAX_PATH) ? wshort : wtmp);
    out_path = tmp_dir + name + ".sock";
    if(out_path.size() >= sizeof(addr->sun_path))
        return false;
    memset(addr, 0, sizeof(*addr));
    addr->sun_family = AF_UNIX;
    memcpy(addr->sun_path, out_path.c_str(), out_path.size() + 1);
    return true;
}

static void set_nonblock(SOCKET s) {
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
}

Rpc::Rpc() {
    ensure_wsa_rpc();
    socket_handle = (uintptr_t)INVALID_SOCKET;
    num_polls = 0;
    for(int i = 0; i < GSR_RPC_MAX_POLLS; ++i)
        client_handles[i] = (uintptr_t)INVALID_SOCKET;
}

Rpc::~Rpc() {
    for(int i = 0; i < num_polls; ++i) {
        if((SOCKET)client_handles[i] != INVALID_SOCKET && client_handles[i] != socket_handle)
            closesocket((SOCKET)client_handles[i]);
    }
    if((SOCKET)socket_handle != INVALID_SOCKET) {
        closesocket((SOCKET)socket_handle);
        socket_handle = (uintptr_t)INVALID_SOCKET;
    }
    if(!bound_socket_path.empty()) {
        DeleteFileW(win32_utf8_to_wide(bound_socket_path).c_str());
        bound_socket_path.clear();
    }
}

bool Rpc::create(const char *name) {
    if((SOCKET)socket_handle != INVALID_SOCKET)
        return false;

    std::string path;
    SOCKADDR_UN addr;
    if(!build_win32_sock_path(name, path, &addr))
        return false;

    /* Remove stale socket file if no active listener */
    DeleteFileW(win32_utf8_to_wide(path).c_str());

    SOCKET s = socket(AF_UNIX, SOCK_STREAM, 0);
    if(s == INVALID_SOCKET)
        return false;
    set_nonblock(s);

    if(bind(s, (struct sockaddr*)&addr, (int)sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        return false;
    }

    if(listen(s, GSR_RPC_MAX_CONNECTIONS) == SOCKET_ERROR) {
        closesocket(s);
        DeleteFileW(win32_utf8_to_wide(path).c_str());
        return false;
    }

    socket_handle = (uintptr_t)s;
    bound_socket_path = path;
    client_handles[0] = socket_handle;
    polls_data[0].buffer_size = 0;
    num_polls = 1;
    return true;
}

RpcOpenResult Rpc::open(const char *name) {
    if((SOCKET)socket_handle != INVALID_SOCKET)
        return RpcOpenResult::ERROR;

    std::string path;
    SOCKADDR_UN addr;
    if(!build_win32_sock_path(name, path, &addr))
        return RpcOpenResult::ERROR;

    if(GetFileAttributesW(win32_utf8_to_wide(path).c_str()) == INVALID_FILE_ATTRIBUTES)
        return RpcOpenResult::CONNECTION_REFUSED;

    SOCKET s = socket(AF_UNIX, SOCK_STREAM, 0);
    if(s == INVALID_SOCKET)
        return RpcOpenResult::ERROR;

    DWORD tv = 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));

    if(connect(s, (struct sockaddr*)&addr, (int)sizeof(addr)) == 0) {
        set_nonblock(s);
        socket_handle = (uintptr_t)s;
        return RpcOpenResult::OK;
    }

    int err = WSAGetLastError();
    closesocket(s);
    if(err == WSAECONNREFUSED || err == WSAENETUNREACH || err == ERROR_FILE_NOT_FOUND)
        return RpcOpenResult::CONNECTION_REFUSED;
    return RpcOpenResult::ERROR;
}

bool Rpc::write(const char *str, size_t size) {
    if((SOCKET)socket_handle == INVALID_SOCKET)
        return false;
    size_t offset = 0;
    while(offset < size) {
        int n = send((SOCKET)socket_handle, str + offset, (int)(size - offset), 0);
        if(n > 0) {
            offset += (size_t)n;
        } else if(n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET((SOCKET)socket_handle, &wfds);
            struct timeval tv = { 1, 0 };
            if(select(0, nullptr, &wfds, nullptr, &tv) <= 0)
                return false;
        } else {
            return false;
        }
    }
    return true;
}

void Rpc::accept_client() {
    SOCKET c = accept((SOCKET)socket_handle, nullptr, nullptr);
    if(c == INVALID_SOCKET)
        return;
    if(num_polls >= GSR_RPC_MAX_POLLS) {
        closesocket(c);
        return;
    }
    set_nonblock(c);
    client_handles[num_polls] = (uintptr_t)c;
    polls_data[num_polls].buffer_size = 0;
    ++num_polls;
}

void Rpc::handle_client_data(int idx, PollData &poll_data) {
    SOCKET cs = (SOCKET)client_handles[idx];
    char *write_buf = poll_data.buffer + poll_data.buffer_size;
    int avail = (int)sizeof(poll_data.buffer) - poll_data.buffer_size;
    if(avail <= 0) {
        poll_data.buffer_size = 0;
        write_buf = poll_data.buffer;
        avail = (int)sizeof(poll_data.buffer);
    }

    int n = recv(cs, write_buf, avail, 0);
    if(n <= 0) {
        if(n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK)
            return;
        closesocket(cs);
        client_handles[idx] = client_handles[num_polls - 1];
        polls_data[idx] = polls_data[num_polls - 1];
        --num_polls;
        return;
    }

    poll_data.buffer_size += n;
    for(;;) {
        const char *nl = (const char*)memchr(poll_data.buffer, '\n', (size_t)poll_data.buffer_size);
        if(!nl) break;
        size_t cmd_len = (size_t)(nl - poll_data.buffer);
        std::string name(poll_data.buffer, cmd_len);
        if(!name.empty() && name.back() == '\r')
            name.pop_back();
        size_t rem = (size_t)poll_data.buffer_size - (cmd_len + 1);
        memmove(poll_data.buffer, nl + 1, rem);
        poll_data.buffer_size = (int)rem;

        auto it = handlers_by_name.find(name);
        if(it != handlers_by_name.end()) {
            std::string resp = it->second(name);
            if(!resp.empty())
                send(cs, resp.data(), (int)resp.size(), 0);
        }
    }
}

void Rpc::poll() {
    if((SOCKET)socket_handle == INVALID_SOCKET || num_polls <= 0)
        return;

    fd_set rfds;
    FD_ZERO(&rfds);
    for(int i = 0; i < num_polls; ++i)
        FD_SET((SOCKET)client_handles[i], &rfds);

    struct timeval tv = { 0, 0 };
    if(select(0, &rfds, nullptr, nullptr, &tv) <= 0)
        return;

    int old_num_polls = num_polls;
    if(FD_ISSET((SOCKET)socket_handle, &rfds))
        accept_client();

    for(int i = 1; i < num_polls; ++i) {
        SOCKET cs = (SOCKET)client_handles[i];
        if(i >= old_num_polls || FD_ISSET(cs, &rfds)) {
            int before = num_polls;
            handle_client_data(i, polls_data[i]);
            if(num_polls < before) {
                --i;
                if(old_num_polls > num_polls)
                    old_num_polls = num_polls;
            }
        }
    }
}

bool Rpc::add_handler(const std::string &name, RpcCallback callback) {
    return handlers_by_name.insert(std::make_pair(name, std::move(callback))).second;
}

} // namespace gsr

#endif /* _WIN32 */
