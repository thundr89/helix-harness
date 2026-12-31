// POL-02: network-isolation probe. Tries one TCP connect to a fixed public
// endpoint and prints exactly one verdict token:
//   NET_OK             - the connect succeeded
//   NET_BLOCKED <code> - the stack refused the attempt (Winsock error code)
//   NET_UNREACHABLE    - no answer inside the 3 s budget
// Exit codes: 0 = OK, 2 = BLOCKED, 3 = UNREACHABLE.
//
// The shell isolation test runs this on the host (control run, proving the
// verdicts mean something) and then inside the AppContainer sandbox under an
// innocent name, nested under cmd.exe, through a script and as a project build
// hook. The boundary being verified is the container capability, not the
// program's name: every one of those launches must be denied equally.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstdio>
#include <chrono>

#pragma comment(lib, "ws2_32.lib")

// Use a simple 3-second timeout on connect instead of non-blocking sockets.
constexpr int TIMEOUT_MS = 3000;

int main() {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        std::printf("NET_BLOCKED %d\n", WSAGetLastError());
        return 2;
    }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        const int err = WSAGetLastError();
        std::printf("NET_BLOCKED %d\n", err);
        WSACleanup();
        return 2;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(80);
    if (inet_pton(AF_INET, "1.1.1.1", &addr.sin_addr) != 1) {
        std::printf("NET_BLOCKED %d\n", WSAGetLastError());
        closesocket(s);
        WSACleanup();
        return 2;
    }
    // Simple blocking connect with timeout using select().
    // First, enable non-blocking mode so we can use select() as a timeout.
    u_long nonblocking = 1;
    ioctlsocket(s, FIONBIO, &nonblocking);

    auto now = std::chrono::steady_clock::now();
    int rc = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));

    // Compute elapsed time.
    auto end_time = now + std::chrono::milliseconds(TIMEOUT_MS);
    auto remaining = (end_time - std::chrono::steady_clock::now()).count();

    if (rc == SOCKET_ERROR) {
        int wsaErr = WSAGetLastError();
        // EWOULDBLOCK means "not ready yet"; poll on writeFDs for the timeout.
        if (wsaErr == WSAEWOULDBLOCK || wsaErr == WSAENOTSOCK) {
            timeval tv{static_cast<long>(remaining / 1000), static_cast<long>((remaining % 1000) / 100)};
            fd_set writefds;
            FD_ZERO(&writefds);
            FD_SET(s, &writefds);
            rc = select(0, nullptr, &writefds, nullptr, &tv);

            if (rc == SOCKET_ERROR) {
                int err = WSAGetLastError();
                closesocket(s);
                WSACleanup();
                std::printf("NET_BLOCKED %d\n", err);
                return 2;
            } else if (rc > 0) {
                // writeFDs ready -> connect succeeded after some delay
                rc = 0;
            } else {
                // select timed out without readiness
                closesocket(s);
                WSACleanup();
                std::printf("NET_UNREACHABLE\n");
                return 3;
            }
        } else {
            // Immediate error (e.g., ECONNREFUSED from a firewall)
            closesocket(s);
            WSACleanup();
            std::printf("NET_BLOCKED %d\n", wsaErr);
            return 2;
        }
    }

    // rc == 0: the connect succeeded synchronously
    closesocket(s);
    WSACleanup();
    std::printf("NET_OK\n");
    return 0;
}
