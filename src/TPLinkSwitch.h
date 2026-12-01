#pragma once
#include "BaseSwitch.h"
#include "TPLinkItem.h"

#include "core/MiniJson.h"

#include <atomic>
#include <mutex>
#include <string>

// Any TP-Link plug or power strip outlet (plug number 1 and up): Kasa or Tapo.
// The first command finds out how to talk to it and the answer is kept per IP:
//   - the old Kasa commands on TCP 9999 (no account needed),
//   - the same commands over KLAP (Kasa firmware that moved to KLAP, e.g.
//     newer EP40s), or
//   - the SMART commands over KLAP (Tapo plugs and strips, newer Kasa models).
// KLAP uses the one Kasa/Tapo account from the plugin's settings.
class TPLinkSwitch : public TPLinkItem, public BaseSwitch{
public:
    // The ports are fixed on real devices; only the tests change them.
    TPLinkSwitch(std::string const& ip, unsigned int startChannel, int plug_num,
                 tplink::tapo::Credentials const& klapCredentials = tplink::tapo::Credentials(),
                 uint16_t legacyPort = 9999, uint16_t klapPort = 80);
    virtual ~TPLinkSwitch();

    bool setRelayOn() override;
    bool setRelayOff() override;

    bool setLedOn() override;
    bool setLedOff() override;

    std::string GetType() const override { return "TPLinkSwitch"; }
    std::string GetConfigString() const override;

protected:
    bool sendRelayState(bool on, std::atomic<bool> const& stop) override;

private:
    // Which command set the device takes; Unknown while it can't be reached.
    enum class Dialect { Unknown, Iot, Smart };
    Dialect dialect(std::atomic<bool> const* cancel);

    // The outlet's id: the IOT child id, or the SMART device_id. Looked up
    // once and cached; the sequence sender and the commands can both fill it.
    mutable std::mutex m_deviceIdMutex;
    std::string m_deviceId;
    std::string deviceId() const;
    void setDeviceId(std::string const& id);

    // IOT side
    std::string iotOutletId(std::atomic<bool> const* cancel);
    std::string appendPlugData(std::string const& cmd, std::atomic<bool> const* cancel);
    bool sendIot(std::string const& cmd, std::atomic<bool> const* cancel);
    bool sendIotRelay(bool on, std::atomic<bool> const* cancel);
    bool sendIotLed(bool on);

    // SMART side
    bool smartCall(std::string const& method, std::string const& paramsJson, tplink::json::Value& result,
                   std::atomic<bool> const* cancel, std::string const& childId = std::string());
    std::string smartOutletId(std::atomic<bool> const* cancel);
    bool sendSmartRelay(bool on, std::atomic<bool> const* cancel);
    bool sendSmartLed(bool on);

    bool sendRelay(bool on, std::atomic<bool> const* cancel);
    bool sendLed(bool on);
};
