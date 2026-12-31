// RR2 (Rec Room 2) — Physics Server
// Authoritative player movement / physics simulation.
// Speaks a simple newline-delimited JSON protocol over TCP on port 9000.
//
// Build (Windows / MinGW):  g++ -std=c++17 -O2 -o rr2-physics physics_server.cpp -lws2_32
// Build (Linux):            g++ -std=c++17 -O2 -o rr2-physics physics_server.cpp -lpthread

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>
#include <thread>
#include <mutex>
#include <chrono>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using socket_t = SOCKET;
#define RR2_INVALID_SOCKET INVALID_SOCKET
#define RR2_CLOSE_SOCKET closesocket
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <arpa/inet.h>
using socket_t = int;
#define RR2_INVALID_SOCKET -1
#define RR2_CLOSE_SOCKET close
#endif

static constexpr int PORT = 9000;
static constexpr float GRAVITY = -22.0f;
static constexpr float WALK_SPEED = 6.0f;
static constexpr float JUMP_SPEED = 8.5f;
static constexpr float GROUND_Y = 0.0f;

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

struct PlayerState {
    Vec3 position;
    Vec3 velocity;
    bool onGround = true;
};

static std::unordered_map<std::string, PlayerState> g_players;
static std::mutex g_playersMutex;

// --- ultra-light JSON helpers (no external deps) ---

static std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else out += c;
    }
    return out;
}

// Extract a nested numeric field like "position.y" from a flat-ish JSON string.
static bool jsonGetFloat(const std::string& json, const std::string& dotted, float& out) {
    size_t pos = 0;
    std::string needle = "\"";
    std::vector<std::string> parts;
    std::string part;
    for (size_t i = 0; i <= dotted.size(); ++i) {
        if (i == dotted.size() || dotted[i] == '.') {
            parts.push_back(part);
            part.clear();
        } else part += dotted[i];
    }
    for (size_t i = 0; i < parts.size(); ++i) {
        needle = "\"" + parts[i] + "\"";
        pos = json.find(needle, pos);
        if (pos == std::string::npos) return false;
        pos += needle.size();
        pos = json.find(':', pos);
        if (pos == std::string::npos) return false;
        ++pos;
        if (i + 1 < parts.size()) {
            pos = json.find('{', pos);
            if (pos == std::string::npos) return false;
        }
    }
    out = strtof(json.c_str() + pos, nullptr);
    return true;
}

static bool jsonGetString(const std::string& json, const std::string& key, std::string& out) {
    std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '"')) ++pos;
    size_t end = pos;
    while (end < json.size() && json[end] != '"' && json[end] != ',' && json[end] != '}' && json[end] != '\n') ++end;
    out = json.substr(pos, end - pos);
    return true;
}

// --- physics simulation ---

static void stepPlayer(PlayerState& p, const Vec3& input, bool wantJump, float dt) {
    // Horizontal movement in input direction.
    float len = std::sqrt(input.x * input.x + input.z * input.z);
    if (len > 0.0f) {
        p.velocity.x = (input.x / len) * WALK_SPEED;
        p.velocity.z = (input.z / len) * WALK_SPEED;
    } else {
        p.velocity.x = 0;
        p.velocity.z = 0;
    }

    if (wantJump && p.onGround) {
        p.velocity.y = JUMP_SPEED;
        p.onGround = false;
    }

    p.velocity.y += GRAVITY * dt;

    p.position.x += p.velocity.x * dt;
    p.position.y += p.velocity.y * dt;
    p.position.z += p.velocity.z * dt;

    if (p.position.y <= GROUND_Y) {
        p.position.y = GROUND_Y;
        p.velocity.y = 0;
        p.onGround = true;
    }
}

static std::string snapshotJson() {
    std::lock_guard<std::mutex> lock(g_playersMutex);
    std::string out = "{\"type\":\"snapshot\",\"players\":[";
    bool first = true;
    for (const auto& [id, p] : g_players) {
        if (!first) out += ",";
        first = false;
        out += "{\"id\":\"" + jsonEscape(id) + "\",\"position\":{";
        out += "\"x\":" + std::to_string(p.position.x) + ",";
        out += "\"y\":" + std::to_string(p.position.y) + ",";
        out += "\"z\":" + std::to_string(p.position.z) + "}}";
    }
    out += "]}";
    return out;
}

// Simulation tick: 30 Hz.
static void simulationLoop() {
    auto last = std::chrono::steady_clock::now();
    const float dt = 1.0f / 30.0f;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
        auto now = std::chrono::steady_clock::now();
        float frame = std::chrono::duration<float>(now - last).count();
        if (frame > 0.25f) frame = dt;
        last = now;

        std::lock_guard<std::mutex> lock(g_playersMutex);
        for (auto& [id, p] : g_players) {
            (void)id;
            stepPlayer(p, Vec3{}, false, frame); // gravity-only when no input queued
        }
    }
}

static void handleClient(socket_t client) {
    char buf[4096];
    std::string pending;

    for (;;) {
        int n = recv(client, buf, sizeof(buf) - 1, 0);
        if (n <= 0) break;
        buf[n] = '\0';
        pending += buf;

        size_t nl;
        while ((nl = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, nl);
            pending.erase(0, nl + 1);
            if (line.empty()) continue;

            std::string id, cmd;
            jsonGetString(line, "id", id);
            jsonGetString(line, "cmd", cmd);

            if (cmd == "join" && !id.empty()) {
                std::lock_guard<std::mutex> lock(g_playersMutex);
                g_players[id] = PlayerState{};
                std::string reply = "{\"type\":\"joined\",\"id\":\"" + jsonEscape(id) + "\"}\n";
                send(client, reply.c_str(), (int)reply.size(), 0);
            } else if (cmd == "input" && !id.empty()) {
                Vec3 input{};
                jsonGetFloat(line, "input.x", input.x);
                jsonGetFloat(line, "input.z", input.z);
                bool jump = line.find("\"jump\":true") != std::string::npos;
                std::lock_guard<std::mutex> lock(g_playersMutex);
                auto it = g_players.find(id);
                if (it != g_players.end()) stepPlayer(it->second, input, jump, 1.0f / 30.0f);
            } else if (cmd == "snapshot") {
                std::string snap = snapshotJson() + "\n";
                send(client, snap.c_str(), (int)snap.size(), 0);
            }
        }
    }
    RR2_CLOSE_SOCKET(client);
}

#ifdef _WIN32
static bool winsockInit() {
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
}
#endif

int main() {
#ifdef _WIN32
    if (!winsockInit()) {
        std::fprintf(stderr, "WSAStartup failed\n");
        return 1;
    }
#endif

    socket_t listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == RR2_INVALID_SOCKET) {
        std::fprintf(stderr, "socket() failed\n");
        return 1;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(PORT);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(listener, (sockaddr*)&addr, sizeof(addr)) != 0) {
        std::fprintf(stderr, "bind() failed on port %d\n", PORT);
        return 1;
    }
    if (listen(listener, 16) != 0) {
        std::fprintf(stderr, "listen() failed\n");
        return 1;
    }

    std::fprintf(stderr, "RR2 Physics Server listening on tcp://localhost:%d\n", PORT);

    std::thread sim(simulationLoop);
    sim.detach();

    for (;;) {
        socket_t client = accept(listener, nullptr, nullptr);
        if (client == RR2_INVALID_SOCKET) continue;
        std::thread(handleClient, client).detach();
    }
}
