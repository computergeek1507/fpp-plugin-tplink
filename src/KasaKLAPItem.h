#pragma once

#include "BaseItem.h"

#include "core/MiniJson.h"
#include "core/TapoClient.h"

#include <atomic>
#include <memory>
#include <string>

#include "log.h"

// A device that takes TP-Link's SMART commands over KLAP: Tapo plugs, strips
// and bulbs, and newer Kasa models. Spoken to natively (see core/TapoClient.h).
// Some Kasa models (the EP40 on newer firmware, for one) do KLAP but still only
// understand the old IOT commands; usesIot() finds those out on first use. All
// Tapo devices share the one Tapo account set in the plugin's settings, which
// holds only the account's KLAP auth hashes, not its password.
class KasaKLAPItem : virtual public BaseItem {
public:
    // `port` is KLAP's HTTP port; only the tests change it.
    KasaKLAPItem(std::string const& ip, unsigned int startChannel, tplink::tapo::Credentials const& credentials,
                 uint16_t port = 80);
    virtual ~KasaKLAPItem();

    // get_device_info's result as JSON text, or "" when it fails.
    std::string getInfo();

protected:
    // One SMART request; logs and returns false on failure. When `cancel` is
    // given, a slow exchange gives up as soon as it turns true.
    bool call(std::string const& method, std::string const& paramsJson, tplink::json::Value& result,
              std::atomic<bool> const* cancel = nullptr);
    bool callChild(std::string const& childId, std::string const& method, std::string const& paramsJson,
                   tplink::json::Value& result, std::atomic<bool> const* cancel = nullptr);

    // True when the device turned out to want the old Kasa IOT commands
    // ({"system":{...}}) over KLAP rather than SMART ones. Asks the device the
    // first time and remembers the answer; false (and asks again next time)
    // while it can't be reached.
    bool usesIot(std::atomic<bool> const* cancel = nullptr);

    // One IOT request over KLAP; logs and returns false on failure, or when the
    // reply reports a non-zero err_code.
    bool iotRequest(std::string const& json, std::string& reply, std::atomic<bool> const* cancel = nullptr);

    std::shared_ptr<tplink::tapo::Client> m_client;

private:
    void logResult(char const* method, bool ok, std::string const& error);

    enum Dialect : int { Unknown, Smart, Iot };
    std::atomic<int> m_dialect{Unknown};
};
