#include "ome/net/udp_multicast.hpp"

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #ifdef _MSC_VER
  #pragma comment(lib, "ws2_32.lib")
  #endif
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <unistd.h>
#endif

#include <cstring>

namespace ome::net {
namespace {

#ifdef _WIN32
using sock_t = SOCKET;
void one_time_init()          { static struct W { W() { WSADATA d; WSAStartup(MAKEWORD(2, 2), &d); } } w; }
void close_sock(std::intptr_t fd) { closesocket(static_cast<sock_t>(fd)); }
#else
using sock_t = int;
void one_time_init()          {}
void close_sock(std::intptr_t fd) { ::close(static_cast<sock_t>(fd)); }
#endif

constexpr std::intptr_t BAD = -1;

sock_t S(std::intptr_t fd) { return static_cast<sock_t>(fd); }

sockaddr_in make_addr(const std::string& group, std::uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port   = htons(port);
    inet_pton(AF_INET, group.c_str(), &a.sin_addr);
    return a;
}

} // namespace

// ---- sender ---------------------------------------------------------------

UdpMulticastSender::UdpMulticastSender(const std::string& group, std::uint16_t port)
    : fd_(BAD), group_(group), port_(port) {
    one_time_init();
    const std::intptr_t fd = static_cast<std::intptr_t>(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (fd == BAD) return;

#ifdef _WIN32
    DWORD loop = 1, ttl = 1;
    setsockopt(S(fd), IPPROTO_IP, IP_MULTICAST_LOOP, reinterpret_cast<const char*>(&loop), sizeof(loop));
    setsockopt(S(fd), IPPROTO_IP, IP_MULTICAST_TTL,  reinterpret_cast<const char*>(&ttl),  sizeof(ttl));
#else
    unsigned char loop = 1, ttl = 1;   // stay on the local host / segment
    setsockopt(S(fd), IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    setsockopt(S(fd), IPPROTO_IP, IP_MULTICAST_TTL,  &ttl,  sizeof(ttl));
#endif
    fd_ = fd;
}

UdpMulticastSender::~UdpMulticastSender() {
    if (fd_ != BAD) close_sock(fd_);
}

bool UdpMulticastSender::send(const std::uint8_t* data, std::size_t len) {
    if (fd_ == BAD) return false;
    sockaddr_in a = make_addr(group_, port_);
    const int n = static_cast<int>(sendto(S(fd_), reinterpret_cast<const char*>(data),
                                          static_cast<int>(len), 0,
                                          reinterpret_cast<sockaddr*>(&a), sizeof(a)));
    return n == static_cast<int>(len);
}

// ---- receiver -------------------------------------------------------------

UdpMulticastReceiver::UdpMulticastReceiver(const std::string& group, std::uint16_t port)
    : fd_(BAD) {
    one_time_init();
    const std::intptr_t fd = static_cast<std::intptr_t>(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (fd == BAD) return;

    int reuse = 1;
    setsockopt(S(fd), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_port        = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(S(fd), reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) { close_sock(fd); return; }

    ip_mreq mreq{};
    inet_pton(AF_INET, group.c_str(), &mreq.imr_multiaddr);
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);
    if (setsockopt(S(fd), IPPROTO_IP, IP_ADD_MEMBERSHIP,
                   reinterpret_cast<const char*>(&mreq), sizeof(mreq)) != 0) {
        close_sock(fd);
        return;
    }
    fd_ = fd;
}

UdpMulticastReceiver::~UdpMulticastReceiver() {
    if (fd_ != BAD) close_sock(fd_);
}

int UdpMulticastReceiver::recv(std::uint8_t* buf, std::size_t buf_len, int timeout_ms) {
    if (fd_ == BAD) return -1;

    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(S(fd_), &rd);
    timeval tv{};
    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

#ifdef _WIN32
    const int nfds = 0;                       // ignored by Winsock
#else
    const int nfds = static_cast<int>(S(fd_)) + 1;
#endif
    const int sel = select(nfds, &rd, nullptr, nullptr, &tv);
    if (sel <= 0) return sel;                 // 0 = timeout, <0 = error

    sockaddr_in from{};
    socklen_t   fl = static_cast<socklen_t>(sizeof(from));
    return static_cast<int>(recvfrom(S(fd_), reinterpret_cast<char*>(buf),
                                     static_cast<int>(buf_len), 0,
                                     reinterpret_cast<sockaddr*>(&from), &fl));
}

} // namespace ome::net
