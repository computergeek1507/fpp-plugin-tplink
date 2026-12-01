#pragma once

#include "BaseItem.h"

#include "core/TapoClient.h"

#include <memory>
#include <mutex>

#include <stdlib.h>
#include <list>
#include <string>
#include <atomic>
#include <chrono>

//#include "common.h"
#include "log.h"

// A TP-Link device reached by IP. Sends the old Kasa ("IOT") commands on TCP
// 9999, and carries them over KLAP instead when the device no longer answers
// there, as Kasa firmware that moved to KLAP does. Subclasses that also speak
// the newer SMART commands (Tapo) get the KLAP client from smartClient().
class TPLinkItem  : virtual public BaseItem {
public:
    // How a device is reached, learnt the first time it answers. Kept per IP
    // address for the whole process, so the short-lived items the FPP commands
    // create don't have to find out again on every command.
    enum class Route : int {
        Unknown,
        Legacy,     // IOT commands on TCP 9999
        KlapIot,    // IOT commands over KLAP (Kasa firmware that moved to KLAP)
        KlapSmart,  // SMART commands over KLAP (Tapo, newer Kasa models)
    };
    static Route knownRoute(std::string const& ip);
    static void rememberRoute(std::string const& ip, Route route);
    // Forgets every learnt route (for tests).
    static void forgetRoutes();

    // `klapCredentials` are used only if the device turns out to need KLAP.
    // The ports are fixed on real devices; only the tests change them.
    TPLinkItem(std::string const& ip, unsigned int startChannel,
               tplink::tapo::Credentials const& klapCredentials = tplink::tapo::Credentials(),
               uint16_t legacyPort = 9999, uint16_t klapPort = 80);
    virtual ~TPLinkItem();

    std::string getInfo();

protected:
    // Sends one IOT command and returns the device's decrypted reply, or ""
    // when it fails. When `cancel` is given, a slow exchange gives up as soon
    // as it turns true.
    std::string sendCmd(std::string const& cmd, std::atomic<bool> const* cancel = nullptr);

    // The shared KLAP client for this device (one session per device and
    // account across the whole plugin).
    std::shared_ptr<tplink::tapo::Client> smartClient();

private:
    // The KLAP client once the device has answered over KLAP, else null.
    std::shared_ptr<tplink::tapo::Client> klapClient();

    uint16_t m_port{9999};
    uint16_t m_klapPort{80};
    tplink::tapo::Credentials m_klapCredentials;
    std::mutex m_klapMutex;
    std::shared_ptr<tplink::tapo::Client> m_klap;
    // After a timeout on 9999, when KLAP may next be tried (see sendCmd).
    std::chrono::steady_clock::time_point m_nextKlapProbe{};
    std::atomic<bool> m_klapWarned{false};
};
