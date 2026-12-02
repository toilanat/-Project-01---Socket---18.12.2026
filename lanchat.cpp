/*
 * LAN Chat & File Sharing (Command-Line) - Single-File C++17 Implementation
 * -------------------------------------------------------------------------
 * Build:
 *   Windows (MinGW):  g++ -std=c++17 -O2 lanchat.cpp -lws2_32 -o lanchat.exe
 *   Windows (MSVC):   cl /std:c++17 /EHsc /O2 lanchat.cpp ws2_32.lib
 *   Linux / macOS:    g++ -std=c++17 -O2 -pthread lanchat.cpp -o lanchat
 *
 * Run:
 *   ./lanchat --name Quan --port 5000
 *   ./lanchat --name Quan --port 5001 --bcast 127.255.255.255  (local multi-instance)
 */

#ifdef _WIN32
  #ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0601
  #endif
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <conio.h>
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #pragma comment(lib, "ws2_32.lib")
  using socket_t = SOCKET;
  #define CLOSE_SOCKET(s) closesocket(s)
  #define IS_VALID_SOCKET(s) ((s) != INVALID_SOCKET)
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <termios.h>
  #include <unistd.h>
  using socket_t = int;
  constexpr socket_t INVALID_SOCKET = -1;
  #define CLOSE_SOCKET(s) close(s)
  #define IS_VALID_SOCKET(s) ((s) >= 0)
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

// ============================================================================
// 1. Cross-Platform Network Initialization
// ============================================================================
namespace Net {
    inline void init() {
#ifdef _WIN32
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    }

    inline void cleanup() {
#ifdef _WIN32
        WSACleanup();
#endif
    }
}

// ============================================================================
// 2. Thread-Safe Console UI (Non-blocking input redraw)
// ============================================================================
namespace UI {
    namespace {
        const std::string PROMPT     = "> ";
        const std::string CLEAR_LINE = "\r\033[K";
        std::string g_input_buffer;
        std::mutex g_screen_mutex;

#ifndef _WIN32
        termios g_old_settings;
#endif

        int get_key() {
#ifdef _WIN32
            int ch = _getch();
            if (ch == 0 || ch == 0xE0) {
                _getch();
                return -1;
            }
            return ch;
#else
            char c;
            if (read(STDIN_FILENO, &c, 1) != 1) return 3; // EOF -> Ctrl+C
            if (c == 27) {
                char seq[2];
                if (read(STDIN_FILENO, seq, 2) < 2) return -1;
                return -1;
            }
            return static_cast<unsigned char>(c);
#endif
        }
    }

    void setup_terminal() {
#ifdef _WIN32
        HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD mode = 0;
        GetConsoleMode(out, &mode);
        SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
        tcgetattr(STDIN_FILENO, &g_old_settings);
        termios raw = g_old_settings;
        raw.c_lflag &= ~(ICANON | ECHO);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSANOW, &raw);
#endif
    }

    void restore_terminal() {
#ifndef _WIN32
        tcsetattr(STDIN_FILENO, TCSANOW, &g_old_settings);
#endif
    }

    void show_message(const std::string& line) {
        std::lock_guard<std::mutex> lock(g_screen_mutex);
        std::cout << CLEAR_LINE
                  << line << "\n"
                  << PROMPT << g_input_buffer
                  << std::flush;
    }

    std::string read_command_line() {
        {
            std::lock_guard<std::mutex> lock(g_screen_mutex);
            std::cout << CLEAR_LINE << PROMPT << g_input_buffer << std::flush;
        }
        while (true) {
            int ch = get_key();
            if (ch == -1) continue;

            std::lock_guard<std::mutex> lock(g_screen_mutex);
            if (ch == '\r' || ch == '\n') {
                std::string text = g_input_buffer;
                g_input_buffer.clear();
                std::cout << CLEAR_LINE << std::flush;
                return text;
            } else if (ch == 8 || ch == 127) {
                if (!g_input_buffer.empty()) {
                    g_input_buffer.pop_back();
                    std::cout << "\b \b" << std::flush;
                }
            } else if (ch == 3) { // Ctrl+C
                std::cout << "\n" << std::flush;
                return "/quit";
            } else if (ch >= 32 && ch < 127) {
                g_input_buffer += static_cast<char>(ch);
                std::cout << static_cast<char>(ch) << std::flush;
            }
        }
    }
}

// ============================================================================
// 3. Application-Layer TCP Framing Protocol
// ============================================================================
namespace Protocol {
    bool send_all(socket_t sock, const char* data, size_t len) {
        size_t sent = 0;
        while (sent < len) {
            int n = send(sock, data + sent, static_cast<int>(len - sent), 0);
            if (n <= 0) return false;
            sent += static_cast<size_t>(n);
        }
        return true;
    }

    bool send_string(socket_t sock, const std::string& str) {
        return send_all(sock, str.data(), str.size());
    }

    bool recv_exact(socket_t sock, char* buf, size_t len) {
        size_t received = 0;
        while (received < len) {
            int n = recv(sock, buf + received, static_cast<int>(len - received), 0);
            if (n <= 0) return false;
            received += static_cast<size_t>(n);
        }
        return true;
    }

    bool recv_header(socket_t sock, std::string& out_line) {
        out_line.clear();
        char c;
        while (true) {
            int n = recv(sock, &c, 1, 0);
            if (n <= 0) return false;
            if (c == '\n') break;
            if (c != '\r') out_line.push_back(c);
            if (out_line.size() > 4096) return false;
        }
        return true;
    }

    std::string make_ident_frame(const std::string& name, int tcp_port) {
        return "IDENT|" + name + "|" + std::to_string(tcp_port) + "\n";
    }

    std::string make_msg_frame(const std::string& text) {
        return "MSG|" + std::to_string(text.size()) + "|\n" + text;
    }

    std::string make_file_header(const std::string& filename, uint64_t size) {
        return "FILE|" + filename + "|" + std::to_string(size) + "|\n";
    }

    std::string make_bye_frame() {
        return "BYE|\n";
    }
}

// ============================================================================
// 4. UDP Peer Discovery & Online Status
// ============================================================================
struct PeerInfo {
    std::string name;
    std::string ip;
    int tcp_port;
    std::string status;
    std::chrono::steady_clock::time_point last_seen;
};

namespace Discovery {
    namespace {
        std::atomic<bool> g_running{false};
        std::string g_my_name;
        int g_my_tcp_port = 5000;
        std::string g_broadcast_ip = "255.255.255.255";
        int g_udp_port = 9999;

        std::mutex g_status_mutex;
        std::string g_my_status = "online";

        std::mutex g_peers_mutex;
        std::map<std::string, PeerInfo> g_peers;

        socket_t create_udp_socket(int port, int recv_timeout_ms = 0) {
            socket_t sock = socket(AF_INET, SOCK_DGRAM, 0);
            if (!IS_VALID_SOCKET(sock)) return INVALID_SOCKET;

            int yes = 1;
            setsockopt(sock, SOL_SOCKET, SO_REUSEADDR,
                       reinterpret_cast<const char*>(&yes), sizeof(yes));
#ifdef SO_REUSEPORT
            setsockopt(sock, SOL_SOCKET, SO_REUSEPORT,
                       reinterpret_cast<const char*>(&yes), sizeof(yes));
#endif
            setsockopt(sock, SOL_SOCKET, SO_BROADCAST,
                       reinterpret_cast<const char*>(&yes), sizeof(yes));

            if (recv_timeout_ms > 0) {
#ifdef _WIN32
                DWORD timeout = static_cast<DWORD>(recv_timeout_ms);
                setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
                           reinterpret_cast<const char*>(&timeout), sizeof(timeout));
#else
                timeval tv{};
                tv.tv_sec = recv_timeout_ms / 1000;
                tv.tv_usec = (recv_timeout_ms % 1000) * 1000;
                setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
            }

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_ANY);
            addr.sin_port = htons(static_cast<uint16_t>(port));

            if (bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
                CLOSE_SOCKET(sock);
                return INVALID_SOCKET;
            }
            return sock;
        }

        void broadcaster_loop() {
            socket_t sock = create_udp_socket(g_udp_port);
            if (!IS_VALID_SOCKET(sock)) {
                UI::show_message("[!] Failed to create UDP broadcaster socket.");
                return;
            }

            sockaddr_in bcast_addr{};
            bcast_addr.sin_family = AF_INET;
            bcast_addr.sin_port = htons(static_cast<uint16_t>(g_udp_port));
            inet_pton(AF_INET, g_broadcast_ip.c_str(), &bcast_addr.sin_addr);

            while (g_running) {
                std::string status;
                {
                    std::lock_guard<std::mutex> lock(g_status_mutex);
                    status = g_my_status;
                }
                std::string packet = "HELLO|" + g_my_name + "|" +
                                     std::to_string(g_my_tcp_port) + "|" + status;

                sendto(sock, packet.c_str(), static_cast<int>(packet.size()), 0,
                       reinterpret_cast<sockaddr*>(&bcast_addr), sizeof(bcast_addr));

                for (int i = 0; i < 15 && g_running; ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                }
            }
            CLOSE_SOCKET(sock);
        }

        void listener_loop() {
            socket_t sock = create_udp_socket(g_udp_port, 1000);
            if (!IS_VALID_SOCKET(sock)) {
                UI::show_message("[!] Failed to bind UDP listener on port " +
                                 std::to_string(g_udp_port));
                return;
            }

            char buf[1024];
            while (g_running) {
                sockaddr_in sender_addr{};
                socklen_t addr_len = sizeof(sender_addr);
                int n = recvfrom(sock, buf, sizeof(buf) - 1, 0,
                                 reinterpret_cast<sockaddr*>(&sender_addr), &addr_len);

                if (n > 0) {
                    buf[n] = '\0';
                    std::string msg(buf, n);

                    std::stringstream ss(msg);
                    std::string tag, name, port_str, status;
                    if (std::getline(ss, tag, '|') &&
                        std::getline(ss, name, '|') &&
                        std::getline(ss, port_str, '|') &&
                        std::getline(ss, status, '|') &&
                        tag == "HELLO") {

                        int peer_tcp_port = 0;
                        try { peer_tcp_port = std::stoi(port_str); } catch (...) {}

                        if (peer_tcp_port > 0 &&
                            !(name == g_my_name && peer_tcp_port == g_my_tcp_port)) {

                            char ip_str[INET_ADDRSTRLEN];
                            inet_ntop(AF_INET, &sender_addr.sin_addr, ip_str, sizeof(ip_str));
                            std::string peer_ip(ip_str);
                            std::string key = peer_ip + ":" + std::to_string(peer_tcp_port);

                            bool is_new = false;
                            {
                                std::lock_guard<std::mutex> lock(g_peers_mutex);
                                auto it = g_peers.find(key);
                                if (it == g_peers.end()) {
                                    is_new = true;
                                    g_peers[key] = PeerInfo{
                                        name, peer_ip, peer_tcp_port, status,
                                        std::chrono::steady_clock::now()
                                    };
                                } else {
                                    it->second.name = name;
                                    it->second.status = status;
                                    it->second.last_seen = std::chrono::steady_clock::now();
                                }
                            }

                            if (is_new) {
                                UI::show_message("[*] " + name + " (" + peer_ip + ") is online");
                            }
                        }
                    }
                }

                auto now = std::chrono::steady_clock::now();
                std::vector<std::string> went_offline;
                {
                    std::lock_guard<std::mutex> lock(g_peers_mutex);
                    for (auto it = g_peers.begin(); it != g_peers.end(); ) {
                        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                            now - it->second.last_seen).count();
                        if (elapsed > 10) {
                            went_offline.push_back(it->second.name);
                            it = g_peers.erase(it);
                        } else {
                            ++it;
                        }
                    }
                }

                for (const auto& offline_name : went_offline) {
                    UI::show_message("[*] " + offline_name + " went offline");
                }
            }
            CLOSE_SOCKET(sock);
        }
    }

    void start(const std::string& my_name,
               int my_tcp_port,
               const std::string& broadcast_ip = "255.255.255.255",
               int udp_port = 9999) {
        g_my_name = my_name;
        g_my_tcp_port = my_tcp_port;
        g_broadcast_ip = broadcast_ip;
        g_udp_port = udp_port;
        g_running = true;

        std::thread(listener_loop).detach();
        std::thread(broadcaster_loop).detach();
    }

    void stop() {
        g_running = false;
    }

    void set_status(const std::string& new_status) {
        std::lock_guard<std::mutex> lock(g_status_mutex);
        g_my_status = new_status;
    }

    std::vector<PeerInfo> get_peers() {
        std::lock_guard<std::mutex> lock(g_peers_mutex);
        std::vector<PeerInfo> list;
        list.reserve(g_peers.size());
        for (const auto& kv : g_peers) {
            list.push_back(kv.second);
        }
        return list;
    }

    bool find_peer(const std::string& query, PeerInfo& out_peer) {
        auto list = get_peers();
        try {
            size_t idx_pos = 0;
            int idx = std::stoi(query, &idx_pos);
            if (idx_pos == query.size() && idx >= 1 &&
                static_cast<size_t>(idx) <= list.size()) {
                out_peer = list[idx - 1];
                return true;
            }
        } catch (...) {}

        for (const auto& peer : list) {
            if (peer.name == query) {
                out_peer = peer;
                return true;
            }
        }
        return false;
    }
}

// ============================================================================
// 5. Multi-Peer TCP Chat & Concurrent File Transfer
// ============================================================================
namespace TcpManager {
    namespace {
        std::atomic<bool> g_running{false};
        std::string g_my_name;
        int g_listen_port = 5000;
        socket_t g_server_sock = INVALID_SOCKET;

        std::mutex g_chat_mutex;
        std::map<std::string, socket_t> g_active_sockets;
        std::map<std::string, std::mutex> g_send_mutexes;
        std::map<std::string, std::vector<std::string>> g_unread;
        std::string g_current_partner;

        std::string format_bytes(uint64_t bytes) {
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(1);
            if (bytes >= 1024 * 1024) {
                oss << (static_cast<double>(bytes) / (1024.0 * 1024.0)) << " MB";
            } else if (bytes >= 1024) {
                oss << (static_cast<double>(bytes) / 1024.0) << " KB";
            } else {
                oss << bytes << " B";
            }
            return oss.str();
        }

        void cleanup_peer_socket(const std::string& peer_name, socket_t sock) {
            bool was_current = false;
            {
                std::lock_guard<std::mutex> lock(g_chat_mutex);
                auto it = g_active_sockets.find(peer_name);
                if (it != g_active_sockets.end() && it->second == sock) {
                    g_active_sockets.erase(it);
                }
                if (g_current_partner == peer_name) {
                    g_current_partner.clear();
                    was_current = true;
                }
            }
            CLOSE_SOCKET(sock);
            if (!peer_name.empty()) {
                std::string note = "[*] " + peer_name + " disconnected.";
                if (was_current) note += " Returned to main prompt.";
                UI::show_message(note);
            }
        }

        void receiver_loop(socket_t sock, std::string peer_name) {
            if (peer_name.empty()) {
                std::string ident_line;
                if (!Protocol::recv_header(sock, ident_line)) {
                    CLOSE_SOCKET(sock);
                    return;
                }
                std::stringstream ss(ident_line);
                std::string tag, remote_name, port_str;
                if (std::getline(ss, tag, '|') &&
                    std::getline(ss, remote_name, '|') &&
                    tag == "IDENT" && !remote_name.empty()) {
                    peer_name = remote_name;
                } else {
                    CLOSE_SOCKET(sock);
                    return;
                }

                std::lock_guard<std::mutex> lock(g_chat_mutex);
                auto old_it = g_active_sockets.find(peer_name);
                if (old_it != g_active_sockets.end()) {
                    CLOSE_SOCKET(old_it->second);
                }
                g_active_sockets[peer_name] = sock;
            }

            while (g_running) {
                std::string header;
                if (!Protocol::recv_header(sock, header)) {
                    break;
                }

                std::stringstream ss(header);
                std::string type;
                std::getline(ss, type, '|');

                if (type == "MSG") {
                    std::string len_str;
                    if (!std::getline(ss, len_str, '|')) break;
                    size_t msg_len = 0;
                    try { msg_len = std::stoull(len_str); } catch (...) { break; }

                    std::string payload(msg_len, '\0');
                    if (msg_len > 0 && !Protocol::recv_exact(sock, &payload[0], msg_len)) {
                        break;
                    }

                    bool show_now = false;
                    size_t unread_count = 0;
                    {
                        std::lock_guard<std::mutex> lock(g_chat_mutex);
                        if (g_current_partner == peer_name) {
                            show_now = true;
                        } else {
                            g_unread[peer_name].push_back(payload);
                            unread_count = g_unread[peer_name].size();
                        }
                    }

                    if (show_now) {
                        UI::show_message("[" + peer_name + "] " + payload);
                    } else {
                        UI::show_message("[*] New message from " + peer_name +
                                         " (" + std::to_string(unread_count) + " unread)");
                    }

                } else if (type == "FILE") {
                    std::string raw_filename, size_str;
                    if (!std::getline(ss, raw_filename, '|') ||
                        !std::getline(ss, size_str, '|')) {
                        break;
                    }

                    uint64_t file_size = 0;
                    try { file_size = std::stoull(size_str); } catch (...) { break; }

                    std::string safe_name = fs::path(raw_filename).filename().string();
                    if (safe_name.empty()) safe_name = "received_file";

                    fs::create_directories("downloads");
                    fs::path out_path = fs::path("downloads") / safe_name;

                    UI::show_message("[*] Receiving " + safe_name +
                                     " (" + format_bytes(file_size) + ") from " + peer_name + "...");

                    std::ofstream out(out_path, std::ios::binary);
                    if (!out.is_open()) {
                        UI::show_message("[!] Cannot write to " + out_path.string());
                        break;
                    }

                    uint64_t remaining = file_size;
                    char buf[8192];
                    bool transfer_ok = true;

                    while (remaining > 0) {
                        size_t to_read = static_cast<size_t>(
                            std::min<uint64_t>(sizeof(buf), remaining));
                        int n = recv(sock, buf, static_cast<int>(to_read), 0);
                        if (n <= 0) {
                            transfer_ok = false;
                            break;
                        }
                        out.write(buf, n);
                        remaining -= static_cast<uint64_t>(n);
                    }
                    out.close();

                    if (!transfer_ok) {
                        std::error_code ec;
                        fs::remove(out_path, ec);
                        UI::show_message("[!] File transfer from " + peer_name +
                                         " interrupted. Partial file deleted.");
                        break;
                    }

                    UI::show_message("[*] Saved " + out_path.string() + " (100%)");

                } else if (type == "BYE") {
                    break;
                }
            }

            cleanup_peer_socket(peer_name, sock);
        }

        void acceptor_loop() {
            while (g_running) {
                sockaddr_in client_addr{};
                socklen_t len = sizeof(client_addr);
                socket_t client_sock = accept(
                    g_server_sock, reinterpret_cast<sockaddr*>(&client_addr), &len);

                if (!IS_VALID_SOCKET(client_sock)) {
                    if (!g_running) break;
                    continue;
                }

                std::thread(receiver_loop, client_sock, "").detach();
            }
        }

        void file_sender_worker(std::string partner, socket_t sock, fs::path file_path) {
            std::error_code ec;
            uint64_t total_size = fs::file_size(file_path, ec);
            if (ec) {
                UI::show_message("[!] Failed to read file size: " + file_path.string());
                return;
            }

            std::ifstream in(file_path, std::ios::binary);
            if (!in.is_open()) {
                UI::show_message("[!] Cannot open file: " + file_path.string());
                return;
            }

            std::string filename = file_path.filename().string();
            std::string header = Protocol::make_file_header(filename, total_size);

            std::lock_guard<std::mutex> write_lock(g_send_mutexes[partner]);

            if (!Protocol::send_string(sock, header)) {
                UI::show_message("[!] Failed to send file header to " + partner);
                return;
            }

            char buf[8192];
            uint64_t sent = 0;
            int last_pct = -1;

            while (in && sent < total_size) {
                in.read(buf, sizeof(buf));
                std::streamsize bytes_read = in.gcount();
                if (bytes_read <= 0) break;

                if (!Protocol::send_all(sock, buf, static_cast<size_t>(bytes_read))) {
                    UI::show_message("[!] Connection lost while sending " + filename);
                    return;
                }

                sent += static_cast<uint64_t>(bytes_read);
                int pct = (total_size == 0)
                              ? 100
                              : static_cast<int>((sent * 100) / total_size);

                if (pct >= last_pct + 25 || pct == 100) {
                    last_pct = pct;
                    UI::show_message("[*] Sending " + filename + " (" +
                                     format_bytes(total_size) + ") ... " +
                                     std::to_string(pct) + "%" +
                                     (pct == 100 ? "  Done." : ""));
                }
            }
        }
    }

    bool start_server(const std::string& my_name, int listen_port) {
        g_my_name = my_name;
        g_listen_port = listen_port;

        g_server_sock = socket(AF_INET, SOCK_STREAM, 0);
        if (!IS_VALID_SOCKET(g_server_sock)) return false;

        int yes = 1;
        setsockopt(g_server_sock, SOL_SOCKET, SO_REUSEADDR,
                   reinterpret_cast<const char*>(&yes), sizeof(yes));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(static_cast<uint16_t>(listen_port));

        if (bind(g_server_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
            CLOSE_SOCKET(g_server_sock);
            return false;
        }

        if (listen(g_server_sock, 16) < 0) {
            CLOSE_SOCKET(g_server_sock);
            return false;
        }

        g_running = true;
        std::thread(acceptor_loop).detach();
        return true;
    }

    void stop_all() {
        g_running = false;
        if (IS_VALID_SOCKET(g_server_sock)) {
            CLOSE_SOCKET(g_server_sock);
            g_server_sock = INVALID_SOCKET;
        }

        std::map<std::string, socket_t> sockets_copy;
        {
            std::lock_guard<std::mutex> lock(g_chat_mutex);
            sockets_copy = g_active_sockets;
            g_active_sockets.clear();
            g_current_partner.clear();
        }

        for (auto& kv : sockets_copy) {
            Protocol::send_string(kv.second, Protocol::make_bye_frame());
            CLOSE_SOCKET(kv.second);
        }
    }

    bool open_chat(const PeerInfo& peer) {
        socket_t existing_sock = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lock(g_chat_mutex);
            auto it = g_active_sockets.find(peer.name);
            if (it != g_active_sockets.end()) {
                existing_sock = it->second;
            }
        }

        if (!IS_VALID_SOCKET(existing_sock)) {
            socket_t sock = socket(AF_INET, SOCK_STREAM, 0);
            if (!IS_VALID_SOCKET(sock)) {
                UI::show_message("[!] Socket creation error.");
                return false;
            }

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(static_cast<uint16_t>(peer.tcp_port));
            inet_pton(AF_INET, peer.ip.c_str(), &addr.sin_addr);

            if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
                CLOSE_SOCKET(sock);
                UI::show_message("[!] Could not connect to " + peer.name +
                                 " (" + peer.ip + ":" + std::to_string(peer.tcp_port) + ")");
                return false;
            }

            std::string ident = Protocol::make_ident_frame(g_my_name, g_listen_port);
            if (!Protocol::send_string(sock, ident)) {
                CLOSE_SOCKET(sock);
                UI::show_message("[!] Handshake failed with " + peer.name);
                return false;
            }

            {
                std::lock_guard<std::mutex> lock(g_chat_mutex);
                g_active_sockets[peer.name] = sock;
            }

            std::thread(receiver_loop, sock, peer.name).detach();
            UI::show_message("[*] Connected to " + peer.name +
                             " (" + peer.ip + ":" + std::to_string(peer.tcp_port) + ")");
        } else {
            UI::show_message("[*] Switched to " + peer.name);
        }

        std::vector<std::string> queued;
        {
            std::lock_guard<std::mutex> lock(g_chat_mutex);
            g_current_partner = peer.name;
            auto u_it = g_unread.find(peer.name);
            if (u_it != g_unread.end()) {
                queued = std::move(u_it->second);
                g_unread.erase(u_it);
            }
        }

        if (!queued.empty()) {
            UI::show_message("[*] " + std::to_string(queued.size()) + " unread message(s):");
            for (const auto& msg : queued) {
                UI::show_message("[" + peer.name + "] " + msg);
            }
        }
        return true;
    }

    void leave_chat() {
        std::lock_guard<std::mutex> lock(g_chat_mutex);
        if (g_current_partner.empty()) {
            UI::show_message("[*] Not currently in a chat.");
        } else {
            UI::show_message("[*] Left chat with " + g_current_partner);
            g_current_partner.clear();
        }
    }

    void send_chat_message(const std::string& text) {
        std::string partner;
        socket_t sock = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lock(g_chat_mutex);
            partner = g_current_partner;
            auto it = g_active_sockets.find(partner);
            if (it != g_active_sockets.end()) {
                sock = it->second;
            }
        }

        if (partner.empty() || !IS_VALID_SOCKET(sock)) {
            UI::show_message("[!] No active chat. Use /list and /chat <name|number> first.");
            return;
        }

        std::string frame = Protocol::make_msg_frame(text);
        bool ok = false;
        {
            std::lock_guard<std::mutex> write_lock(g_send_mutexes[partner]);
            ok = Protocol::send_string(sock, frame);
        }

        if (ok) {
            UI::show_message("[" + g_my_name + "] " + text);
        } else {
            UI::show_message("[!] Failed to send message to " + partner);
        }
    }

    void send_file_async(const std::string& filepath) {
        std::string partner;
        socket_t sock = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lock(g_chat_mutex);
            partner = g_current_partner;
            auto it = g_active_sockets.find(partner);
            if (it != g_active_sockets.end()) {
                sock = it->second;
            }
        }

        if (partner.empty() || !IS_VALID_SOCKET(sock)) {
            UI::show_message("[!] No active chat. Use /chat <name|number> before /send.");
            return;
        }

        fs::path path(filepath);
        std::error_code ec;
        if (!fs::exists(path, ec) || !fs::is_regular_file(path, ec)) {
            UI::show_message("[!] File not found: " + filepath);
            return;
        }

        std::thread(file_sender_worker, partner, sock, path).detach();
    }
}

// ============================================================================
// 6. Main CLI Entry Point & Command Loop
// ============================================================================
namespace {
    void print_help() {
        UI::show_message("Commands:");
        UI::show_message("  /list                 Show online users");
        UI::show_message("  /chat <name|number>   Open chat with a user");
        UI::show_message("  <any text>            Send message to current chat partner");
        UI::show_message("  /send <file>          Send a file to current chat partner");
        UI::show_message("  /leave                Close the current chat");
        UI::show_message("  /status <online|away> Change your status");
        UI::show_message("  /help                 Show this help message");
        UI::show_message("  /quit                 Exit the program");
    }

    std::string trim(const std::string& s) {
        size_t start = s.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) return "";
        size_t end = s.find_last_not_of(" \t\r\n");
        return s.substr(start, end - start + 1);
    }
}

int main(int argc, char* argv[]) {
    std::string my_name;
    int my_port = 5000;
    std::string bcast_ip = "255.255.255.255";

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--name" && i + 1 < argc) {
            my_name = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            my_port = std::stoi(argv[++i]);
        } else if (arg == "--bcast" && i + 1 < argc) {
            bcast_ip = argv[++i];
        }
    }

    if (my_name.empty()) {
        std::cerr << "Usage: " << argv[0]
                  << " --name <Name> [--port 5000] [--bcast 255.255.255.255]\n";
        return 1;
    }

    Net::init();

    if (!TcpManager::start_server(my_name, my_port)) {
        std::cerr << "[!] Failed to bind TCP port " << my_port << "\n";
        Net::cleanup();
        return 1;
    }

    UI::setup_terminal();
    UI::show_message("[*] Listening on TCP port " + std::to_string(my_port));

    Discovery::start(my_name, my_port, bcast_ip, 9999);
    UI::show_message("[*] Broadcasting presence on UDP port 9999");

    while (true) {
        std::string line = UI::read_command_line();
        std::string trimmed = trim(line);
        if (trimmed.empty()) continue;

        if (trimmed[0] == '/') {
            if (trimmed == "/quit") {
                break;
            } else if (trimmed == "/help") {
                print_help();
            } else if (trimmed == "/list") {
                auto peers = Discovery::get_peers();
                if (peers.empty()) {
                    UI::show_message("[*] No other users online.");
                } else {
                    for (size_t i = 0; i < peers.size(); ++i) {
                        UI::show_message("  " + std::to_string(i + 1) + ". " +
                                         peers[i].name + "   (" + peers[i].ip + ")  " +
                                         peers[i].status);
                    }
                }
            } else if (trimmed.rfind("/chat ", 0) == 0) {
                std::string target = trim(trimmed.substr(6));
                PeerInfo peer;
                if (target.empty()) {
                    UI::show_message("[!] Usage: /chat <name|number>");
                } else if (Discovery::find_peer(target, peer)) {
                    TcpManager::open_chat(peer);
                } else {
                    UI::show_message("[!] User '" + target + "' not found or offline.");
                }
            } else if (trimmed.rfind("/send ", 0) == 0) {
                std::string filepath = trim(trimmed.substr(6));
                if (filepath.empty()) {
                    UI::show_message("[!] Usage: /send <filepath>");
                } else {
                    TcpManager::send_file_async(filepath);
                }
            } else if (trimmed == "/leave") {
                TcpManager::leave_chat();
            } else if (trimmed.rfind("/status ", 0) == 0) {
                std::string st = trim(trimmed.substr(8));
                if (st == "online" || st == "away") {
                    Discovery::set_status(st);
                    UI::show_message("[*] Status set to " + st);
                } else {
                    UI::show_message("[!] Usage: /status <online|away>");
                }
            } else {
                UI::show_message("[!] Unknown command. Type /help for available commands.");
            }
        } else {
            TcpManager::send_chat_message(line);
        }
    }

    Discovery::stop();
    TcpManager::stop_all();
    UI::restore_terminal();
    Net::cleanup();
    std::cout << "[*] Bye!\n";
    return 0;
}