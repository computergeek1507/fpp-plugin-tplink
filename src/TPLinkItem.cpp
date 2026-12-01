#include "TPLinkItem.h"

#include "core/KasaProtocol.h"
#include "core/MiniJson.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <exception>
#include <map>
#include <string>

namespace {

// Port 9999 actively turned us away: the device is there but no longer takes
// the legacy protocol, which is what Kasa firmware that moved to KLAP does.
bool refusedLegacyPort(std::string const& error) {
    return error.find(std::strerror(ECONNREFUSED)) != std::string::npos ||
           error.find(std::strerror(ECONNRESET)) != std::string::npos;
}

// Port 9999 let us down in a way that could also be a plug that moved to KLAP
// (some firmware drops the port silently, or accepts and hangs up without a
// reply), but could just as well be a plug that is off the network.
bool unansweredLegacyPort(std::string const& error) {
    return error == "connect timed out" ||
           error.find("closed the connection before its reply") != std::string::npos;
}

// How often to try KLAP after one of those, so an unplugged device doesn't
// cost a KLAP attempt on every command.
constexpr auto kKlapProbeInterval = std::chrono::seconds(60);

std::mutex g_routesMutex;
std::map<std::string, TPLinkItem::Route> g_routes;

}  // namespace

TPLinkItem::Route TPLinkItem::knownRoute(std::string const& ip) {
    std::lock_guard<std::mutex> lock(g_routesMutex);
    auto const it = g_routes.find(ip);
    return it == g_routes.end() ? Route::Unknown : it->second;
}

void TPLinkItem::rememberRoute(std::string const& ip, Route route) {
    std::lock_guard<std::mutex> lock(g_routesMutex);
    g_routes[ip] = route;
}

void TPLinkItem::forgetRoutes() {
    std::lock_guard<std::mutex> lock(g_routesMutex);
    g_routes.clear();
}

TPLinkItem::TPLinkItem(std::string const& ip, unsigned int startChannel,
                       tplink::tapo::Credentials const& klapCredentials,
                       uint16_t legacyPort, uint16_t klapPort):
    BaseItem(ip,startChannel), m_port(legacyPort), m_klapPort(klapPort), m_klapCredentials(klapCredentials)
{
}

std::shared_ptr<tplink::tapo::Client> TPLinkItem::smartClient() {
    return tplink::tapo::Client::shared(m_ipAddress, m_klapCredentials, m_klapPort);
}

std::shared_ptr<tplink::tapo::Client> TPLinkItem::klapClient() {
    std::lock_guard<std::mutex> lock(m_klapMutex);
    if (!m_klap) {
        // Another item already found this device on KLAP: start there too.
        const Route route = knownRoute(m_ipAddress);
        if (route == Route::KlapIot || route == Route::KlapSmart) {
            m_klap = tplink::tapo::Client::shared(m_ipAddress, m_klapCredentials, m_klapPort);
        }
    }
    return m_klap;
}

TPLinkItem::~TPLinkItem() {

}

std::string TPLinkItem::getInfo() {
    return sendCmd(tplink::kasa::sysinfoCommand(0));
}

std::string TPLinkItem::sendCmd(std::string const& cmd, std::atomic<bool> const* cancel) {
    // One exchange per item at a time, as before: a send that finds another in
    // flight on this item is dropped and reports failure.
    if (m_issending.exchange(true)) {
        return std::string();
    }
    std::string reply;
    std::string error;
    bool ok = false;
    try {
        if (auto klap = klapClient()) {
            tplink::tapo::Options options;
            options.cancel = cancel;
            ok = klap->request(cmd, reply, options, &error);
        } else {
            tplink::kasa::QueryOptions options;
            options.cancel = cancel;
            ok = tplink::kasa::query(m_ipAddress, m_port, cmd, reply, options, &error);
            if (ok && knownRoute(m_ipAddress) == Route::Unknown) {
                rememberRoute(m_ipAddress, Route::Legacy);
            }
            bool tryKlap = false;
            if (!ok && refusedLegacyPort(error)) {
                tryKlap = true;
            } else if (!ok && unansweredLegacyPort(error)) {
                std::lock_guard<std::mutex> lock(m_klapMutex);
                const auto now = std::chrono::steady_clock::now();
                if (now >= m_nextKlapProbe) {
                    m_nextKlapProbe = now + kKlapProbeInterval;
                    tryKlap = true;
                }
            }
            if (tryKlap) {
                // Same commands, carried over KLAP instead. Stay on KLAP only
                // once it has worked, so a plug that is just rebooting is
                // tried on 9999 again next time.
                auto klap = tplink::tapo::Client::shared(m_ipAddress, m_klapCredentials, m_klapPort);
                tplink::tapo::Options klapOptions;
                klapOptions.cancel = cancel;
                std::string klapError;
                if (klap->request(cmd, reply, klapOptions, &klapError)) {
                    ok = true;
                    LogInfo(VB_PLUGIN, "TPLink %s: port 9999 is closed; using KLAP for this device\n",
                            m_ipAddress.c_str());
                    // Only an IOT-shaped reply says it takes IOT over KLAP; a
                    // Tapo device answers this too, with a SMART error.
                    tplink::json::Value root;
                    if (knownRoute(m_ipAddress) != Route::KlapSmart && tplink::json::parse(reply, root) &&
                        root.member("system") != nullptr) {
                        rememberRoute(m_ipAddress, Route::KlapIot);
                    }
                    std::lock_guard<std::mutex> lock(m_klapMutex);
                    m_klap = klap;
                } else {
                    error += "; KLAP: " + klapError;
                    if (!m_klapWarned.exchange(true)) {
                        LogWarn(VB_PLUGIN, "TPLink %s: no answer on port 9999 and KLAP failed: %s\n",
                                m_ipAddress.c_str(), error.c_str());
                    }
                }
            }
        }
    } catch (std::exception const& ex) {
        error = ex.what();
    }
    m_issending = false;
    if (!ok) {
        LogDebug(VB_PLUGIN, "TPLink %s: %s\n", m_ipAddress.c_str(), error.c_str());
        return std::string();
    }
    return reply;
}
