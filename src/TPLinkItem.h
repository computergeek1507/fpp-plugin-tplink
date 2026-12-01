#pragma once

#include "BaseItem.h"

#include "core/MiniJson.h"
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

// A TP-Link device reached by IP: Kasa or Tapo. The first command finds out
// how to talk to it (dialect()) and the answer is kept per IP:
//   - the old Kasa ("IOT") commands on TCP 9999 (no account needed),
//   - the same commands over KLAP (Kasa firmware that moved to KLAP, e.g.
//     newer EP40s), or
//   - the newer SMART commands over KLAP (Tapo, newer Kasa models).
// KLAP uses the one Kasa/Tapo account from the plugin's settings.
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
    // Which command set the device takes; Unknown while it can't be reached.
    enum class Dialect { Unknown, Iot, Smart };
    // Asks the device the first time (an IOT get_sysinfo, on 9999 and then
    // over KLAP, then a SMART get_device_info) and uses the per-IP route after
    // that. `sysinfoPlug` other than 0 asks for a strip's children; when the
    // device answers IOT, its sysinfo reply is put in `iotSysinfo`.
    Dialect dialect(std::atomic<bool> const* cancel, int sysinfoPlug = 0, std::string* iotSysinfo = nullptr);

    // One SMART request over KLAP (to strip outlet `childId` when given).
    // Logs the first failure as a warning, repeats at debug level.
    bool smartCall(std::string const& method, std::string const& paramsJson, tplink::json::Value& result,
                   std::atomic<bool> const* cancel, std::string const& childId = std::string());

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
