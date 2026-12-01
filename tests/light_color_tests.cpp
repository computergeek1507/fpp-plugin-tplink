// Host-side tests for the sequence-channel -> Kasa bulb conversion.
// TPLinkItem's network layer is replaced by a fake that records commands.
#include "../src/TPLinkLight.h"

#include <chrono>
#include <cstdio>
#include <thread>
#include <string>
#include <vector>

static std::vector<std::string> g_sent;

// ---- fake TPLinkItem (no sockets) ----
TPLinkItem::TPLinkItem(std::string const& ip, unsigned int startChannel, tplink::tapo::Credentials const& c,
                       uint16_t, uint16_t)
    : BaseItem(ip, startChannel), m_klapCredentials(c) {}
TPLinkItem::~TPLinkItem() {}
std::string TPLinkItem::getInfo() { return ""; }
// A Kasa bulb: the old commands, which carry the colour fields checked below.
TPLinkItem::Dialect TPLinkItem::dialect(std::atomic<bool> const*, int, std::string*) { return Dialect::Iot; }
bool TPLinkItem::smartCall(std::string const&, std::string const&, tplink::json::Value&, std::atomic<bool> const*,
                           std::string const&) {
    return false;
}
std::string TPLinkItem::sendCmd(std::string const& cmd, std::atomic<bool> const*) {
    g_sent.push_back(cmd);
    return "{\"ok\":1}";
}

static int g_fail = 0;
static int field(std::string const& s, std::string const& key) {
    auto p = s.find("\"" + key + "\":");
    if (p == std::string::npos) return -999;
    return std::stoi(s.substr(p + key.size() + 3));
}
static void expect(bool ok, const char* what) {
    if (!ok) { ++g_fail; std::printf("FAIL: %s\n", what); }
}

struct Case { uint8_t r, g, b; int hue, sat, bright; bool off; const char* name; };

int main() {
    // 1) Conversion: hue 0-359, saturation/brightness 0-100.
    Case cases[] = {
        {255, 0, 0,     0, 100, 100, false, "red"},
        {0, 255, 0,   120, 100, 100, false, "green"},
        {0, 0, 255,   240, 100, 100, false, "blue"},
        {255, 255, 255, 0,  0, 100, false, "white"},
        {255, 255, 0,  60, 100, 100, false, "yellow (was shown as green)"},
        {255, 128, 0,  30, 100, 100, false, "orange (was shown as red)"},
        {128, 0, 255, 270, 100, 100, false, "purple (was shown as blue)"},
        {0, 128, 0,   120, 100,  50, false, "half green (was ignored)"},
        {255, 158, 20, 35,  92, 100, false, "gold"},
        {13, 64, 255, 227,  95, 100, false, "deep blue"},
        {1, 1, 1,       0,   0,   1, false, "almost black stays on at 1%"},
        {0, 0, 0,       0,   0,   0, true,  "black turns the bulb off"},
    };
    for (auto const& c : cases) {
        int h, s, v;
        BaseLight::RGBToHueSatBright(c.r, c.g, c.b, h, s, v);
        if (!c.off && (h != c.hue || s != c.sat || v != c.bright)) {
            ++g_fail;
            std::printf("FAIL convert %-32s got h=%d s=%d v=%d want h=%d s=%d v=%d\n", c.name, h, s, v, c.hue, c.sat, c.bright);
        }
    }

    // 2) What actually gets sent to the bulb for each colour from a sequence.
    TPLinkLight light("192.0.2.1", 1);
    for (auto const& c : cases) {
        g_sent.clear();
        light.setLightOnRGB(c.r, c.g, c.b);
        expect(g_sent.size() == 1, c.name);
        if (g_sent.empty()) continue;
        std::string const& cmd = g_sent[0];
        if (c.off) {
            expect(field(cmd, "on_off") == 0, "black sends on_off 0");
        } else {
            expect(field(cmd, "on_off") == 1, c.name);
            expect(field(cmd, "hue") == c.hue, c.name);
            expect(field(cmd, "saturation") == c.sat, c.name);
            expect(field(cmd, "brightness") == c.bright, c.name);
            expect(field(cmd, "color_temp") == 0, "colour mode (color_temp 0)");
        }
    }

    // 3) Channel data path: start channel 3 reads data[2..4].
    TPLinkLight seqLight("192.0.2.2", 3);
    unsigned char frame[8] = {9, 9, 255, 128, 0, 9, 9, 9};
    g_sent.clear();
    seqLight.SendData(frame);
    for (int i = 0; i < 50 && g_sent.empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    expect(g_sent.size() == 1 && field(g_sent[0], "hue") == 30 && field(g_sent[0], "brightness") == 100,
           "SendData orange from channels 3-5");

    std::printf(g_fail ? "%d failure(s)\n" : "all light colour tests passed\n", g_fail);
    return g_fail ? 1 : 0;
}
