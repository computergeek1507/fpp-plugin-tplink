// Tests TPLinkSwitch and TPLinkLight, the one switch and one light class for
// every TP-Link device, against fake_tapo.py: Kasa devices on port 9999, Kasa
// devices that moved their old commands onto KLAP (newer EP40), and Tapo
// devices that take SMART commands.
// run_tapo_tests.sh builds and runs this with the fake device up.

#include "TPLinkLight.h"
#include "TPLinkSwitch.h"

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

// The fake's legacy (port 9999 style) listener, and a port nothing listens on,
// which refuses connections the way a KLAP-only device's port 9999 does.
static uint16_t legacyPort() { return static_cast<uint16_t>(g_port + 1); }
static uint16_t closedPort() { return static_cast<uint16_t>(g_port + 2); }

static void fresh(std::string const& deviceJson) {
    http("POST", "/test/reset");
    if (!deviceJson.empty()) {
        http("POST", "/test/set", deviceJson);
    }
    TPLinkItem::forgetRoutes();
}

static size_t requestCount() {
    Value st = state();
    Value const* r = st.member("requests");
    return r != nullptr ? r->values.size() : 0;
}

static void testLegacyPlug() {
    std::puts("a Kasa plug on port 9999 uses the old protocol and needs no KLAP");
    fresh("");
    TPLinkSwitch plug("127.0.0.1", 0, 0, tapo::Credentials(), legacyPort(), g_port);
    CHECK(plug.setRelayOn());
    Value st = state();
    CHECK(flag(st.member("device_on")));
    CHECK(num(st.member("handshakes")) == 0);
    CHECK(TPLinkItem::knownRoute("127.0.0.1") == TPLinkItem::Route::Legacy);
    CHECK(plug.setRelayOff());
    CHECK(!flag(state().member("device_on")));
}

static void testLegacyStripOutlet() {
    std::puts("a Kasa strip outlet on port 9999 is addressed by its child id");
    fresh("{\"iot_only\":true}");
    TPLinkSwitch outlet2("127.0.0.1", 0, 2, tapo::Credentials(), legacyPort(), g_port);
    CHECK(outlet2.setRelayOn());
    Value st = state();
    Value const* kids = st.member("iot_children");
    CHECK(kids != nullptr && flag(kids->member("80063B01")) && !flag(kids->member("80063B00")));
    CHECK(num(st.member("handshakes")) == 0);
}

static void testEp40OverKlap() {
    std::puts("an EP40 with port 9999 closed gets the old commands over KLAP");
    fresh("{\"version\":1,\"iot_only\":true}");
    TPLinkSwitch outlet2("127.0.0.1", 0, 2, creds(), closedPort(), g_port);
    CHECK(outlet2.setRelayOn());
    Value st = state();
    Value const* kids = st.member("iot_children");
    CHECK(kids != nullptr && flag(kids->member("80063B01")) && !flag(kids->member("80063B00")));
    CHECK(TPLinkItem::knownRoute("127.0.0.1") == TPLinkItem::Route::KlapIot);
    CHECK(outlet2.setRelayOff());
    CHECK(!flag(state().member("iot_children")->member("80063B01")));
    CHECK(outlet2.setLedOff());
    CHECK(num(state().member("led_off")) == 1);

    TPLinkSwitch outlet3("127.0.0.1", 0, 3, creds(), closedPort(), g_port);  // an EP40 has two
    CHECK(!outlet3.setRelayOn());
}

static void testTapoStrip() {
    std::puts("a Tapo strip gets SMART commands, found by the same class");
    fresh("{\"smart_only\":true}");
    TPLinkSwitch outlet1("127.0.0.1", 0, 1, creds(), closedPort(), g_port);
    CHECK(outlet1.setRelayOn());
    Value st = state();
    CHECK(flag(st.member("children")->member("child-aaa")->member("device_on")));
    CHECK(!flag(st.member("children")->member("child-bbb")->member("device_on")));
    CHECK(TPLinkItem::knownRoute("127.0.0.1") == TPLinkItem::Route::KlapSmart);
    CHECK(outlet1.setLedOff());
    Value const* led = state().member("led_rule");
    CHECK(led != nullptr && led->text == "never");
}

static void testTapoPlugAndRouteCache() {
    std::puts("a Tapo plug; a second item for the same IP skips detection");
    fresh("{\"smart_only\":true}");
    {
        TPLinkSwitch plug("127.0.0.1", 0, 0, creds(), closedPort(), g_port);
        CHECK(plug.setRelayOn());
        CHECK(flag(state().member("device_on")));
    }
    // What an FPP command does: a fresh item per command.
    const size_t before = requestCount();
    TPLinkSwitch again("127.0.0.1", 0, 0, creds(), closedPort(), g_port);
    CHECK(again.setRelayOff());
    CHECK(!flag(state().member("device_on")));
    CHECK(requestCount() == before + 1);
}

static long long stateNum(char const* key) { return num(state().member(key)); }

static void testKasaBulbLegacy() {
    std::puts("a Kasa bulb on port 9999 gets the old commands, with the fade time");
    fresh("");
    TPLinkLight bulb("127.0.0.1", 0, tapo::Credentials(), legacyPort(), g_port);
    CHECK(bulb.setLightOnRGB(255, 128, 0, 0, 500));  // orange
    Value st = state();
    CHECK(flag(st.member("device_on")));
    CHECK(num(st.member("hue")) == 30 && num(st.member("saturation")) == 100 && num(st.member("brightness")) == 100);
    CHECK(num(st.member("transition_period")) == 500);
    CHECK(num(st.member("handshakes")) == 0);
    CHECK(bulb.setLightOff());
    CHECK(!flag(state().member("device_on")));
}

static void testKasaBulbOverKlap() {
    std::puts("a Kasa bulb with port 9999 closed gets the old commands over KLAP");
    fresh("{\"version\":1}");
    TPLinkLight bulb("127.0.0.1", 0, creds(), closedPort(), g_port);
    CHECK(bulb.setLightOnHSV(200, 60, 70, 0, 250));
    CHECK(stateNum("hue") == 200 && stateNum("saturation") == 60 && stateNum("brightness") == 70);
    CHECK(stateNum("transition_period") == 250);
    CHECK(TPLinkItem::knownRoute("127.0.0.1") == TPLinkItem::Route::KlapIot);
}

static void testTapoBulb() {
    std::puts("a Tapo bulb gets SMART commands from the same class");
    fresh("{\"smart_only\":true}");
    TPLinkLight bulb("127.0.0.1", 0, creds(), closedPort(), g_port);
    CHECK(bulb.setLightOnHSV(120, 50, 40));
    Value st = state();
    CHECK(flag(st.member("device_on")));
    CHECK(num(st.member("hue")) == 120 && num(st.member("saturation")) == 50 && num(st.member("brightness")) == 40);
    CHECK(num(st.member("transition_period")) == -1);  // no IOT command reached it
    CHECK(TPLinkItem::knownRoute("127.0.0.1") == TPLinkItem::Route::KlapSmart);
    CHECK(bulb.setLightOnHSV(0, 0, 80, 2700));
    CHECK(stateNum("color_temp") == 2700 && stateNum("brightness") == 80);
    CHECK(bulb.setLightOnRGB(0, 0, 0));  // black turns it off
    CHECK(!flag(state().member("device_on")));
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s PORT\n", argv[0]);
        return 2;
    }
    g_port = static_cast<uint16_t>(std::atoi(argv[1]));
    testLegacyPlug();
    testLegacyStripOutlet();
    testEp40OverKlap();
    testTapoStrip();
    testTapoPlugAndRouteCache();
    testKasaBulbLegacy();
    testKasaBulbOverKlap();
    testTapoBulb();
    std::printf("%d device checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
