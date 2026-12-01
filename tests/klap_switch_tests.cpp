// Tests KasaKLAPSwitch against fake_tapo.py: a Tapo plug/strip (SMART) and a
// Kasa EP40 on newer firmware, which does KLAP but only the old IOT commands.
// run_tapo_tests.sh builds and runs this with the fake device up.

#include "KasaKLAPSwitch.h"

#include "core/MiniJson.h"
#include "core/TapoClient.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>

using tplink::json::Value;
namespace tapo = tplink::tapo;

static int g_failures = 0;
static int g_checks = 0;
static uint16_t g_port = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

static std::string http(std::string const& method, std::string const& path, std::string const& body = "") {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(g_port);
    ::inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        ::close(fd);
        return "";
    }
    std::string req = method + " " + path + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\nContent-Length: " +
                      std::to_string(body.size()) + "\r\n\r\n" + body;
    ::send(fd, req.data(), req.size(), 0);
    std::string out;
    char buf[4096];
    ssize_t n;
    while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
        out.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    auto p = out.find("\r\n\r\n");
    return p == std::string::npos ? "" : out.substr(p + 4);
}

static Value state() {
    Value v;
    tplink::json::parse(http("GET", "/test/state"), v);
    return v;
}
static bool flag(Value const* v) { return v != nullptr && v->text == "true"; }
static long long num(Value const* v) { return v != nullptr ? std::atoll(v->text.c_str()) : -1; }

static tapo::Credentials creds() {
    return tapo::Credentials::fromPassword("user@example.com", "s3cret!$ \"quoted\"");
}

static void testEp40Outlets() {
    std::puts("EP40 (IOT over KLAP) outlets switch with the old commands");
    http("POST", "/test/reset");
    http("POST", "/test/set", "{\"version\":1,\"iot_only\":true}");
    KasaKLAPSwitch outlet2("127.0.0.1", 0, 2, creds(), g_port);
    CHECK(outlet2.setRelayOn());
    Value st = state();
    Value const* kids = st.member("iot_children");
    CHECK(kids != nullptr && flag(kids->member("80063B01")) && !flag(kids->member("80063B00")));
    CHECK(outlet2.setRelayOff());
    st = state();
    CHECK(!flag(st.member("iot_children")->member("80063B01")));
    CHECK(outlet2.setLedOff());
    CHECK(num(state().member("led_off")) == 1);

    KasaKLAPSwitch outlet3("127.0.0.1", 0, 3, creds(), g_port);  // an EP40 has two
    CHECK(!outlet3.setRelayOn());
}

static void testTapoStillSmart() {
    std::puts("a Tapo strip still gets SMART commands");
    http("POST", "/test/reset");
    KasaKLAPSwitch outlet1("127.0.0.1", 0, 1, creds(), g_port);
    CHECK(outlet1.setRelayOn());
    Value st = state();
    CHECK(flag(st.member("children")->member("child-aaa")->member("device_on")));
    CHECK(!flag(st.member("iot_children")->member("80063B00")));
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s PORT\n", argv[0]);
        return 2;
    }
    g_port = static_cast<uint16_t>(std::atoi(argv[1]));
    testEp40Outlets();
    testTapoStillSmart();
    std::printf("%d switch checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
