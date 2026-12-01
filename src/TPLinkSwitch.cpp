#include "TPLinkSwitch.h"

#include "core/KasaProtocol.h"
#include "core/TapoClient.h"

#include <exception>
#include <string>

TPLinkSwitch::TPLinkSwitch(std::string const& ip, unsigned int startChannel, int plug_num,
                           tplink::tapo::Credentials const& klapCredentials,
                           uint16_t legacyPort, uint16_t klapPort) :
BaseItem(ip,startChannel), TPLinkItem(ip,startChannel,klapCredentials,legacyPort,klapPort),
BaseSwitch(ip,startChannel,plug_num)
{
}

TPLinkSwitch::~TPLinkSwitch() {
    // The sequence sender calls into this object; stop it before anything here goes away.
    StopSequenceControl();
}

std::string TPLinkSwitch::GetConfigString() const
{
    return "IP: " + GetIPAddress() + " Start Channel: " + std::to_string(GetStartChannel()) + " Device Type: " + GetType() +
    " Plug Number: " + std::to_string(m_plug_num);
}

std::string TPLinkSwitch::deviceId() const {
    std::lock_guard<std::mutex> lock(m_deviceIdMutex);
    return m_deviceId;
}

void TPLinkSwitch::setDeviceId(std::string const& id) {
    std::lock_guard<std::mutex> lock(m_deviceIdMutex);
    m_deviceId = id;
}

TPLinkSwitch::Dialect TPLinkSwitch::dialect(std::atomic<bool> const* cancel) {
    switch (knownRoute(m_ipAddress)) {
    case Route::Legacy:
    case Route::KlapIot:
        return Dialect::Iot;
    case Route::KlapSmart:
        return Dialect::Smart;
    case Route::Unknown:
        break;
    }
    // Ask the old way first (9999, then KLAP if 9999 is closed): no account
    // is needed for a Kasa device that still answers on 9999.
    const std::string reply = sendCmd(tplink::kasa::sysinfoCommand(m_plug_num), cancel);
    if (reply.empty()) {
        return Dialect::Unknown;
    }
    tplink::json::Value root;
    if (tplink::json::parse(reply, root) && root.member("system") != nullptr) {
        if (m_plug_num > 0) {
            const std::string id = tplink::kasa::idFromSysinfo(reply, m_plug_num);
            if (!id.empty()) {
                setDeviceId(id);
            }
        }
        return Dialect::Iot;
    }
    // It answered over KLAP, but not in the old format: a SMART device.
    tplink::json::Value result;
    if (smartCall("get_device_info", "", result, cancel)) {
        LogInfo(VB_PLUGIN, "TPLink %s takes the newer (Tapo) commands; using those for it\n", m_ipAddress.c_str());
        rememberRoute(m_ipAddress, Route::KlapSmart);
        return Dialect::Smart;
    }
    return Dialect::Unknown;
}

bool TPLinkSwitch::setRelayOn() {
    return sendRelay(true, nullptr);
}

bool TPLinkSwitch::setRelayOff() {
    return sendRelay(false, nullptr);
}

bool TPLinkSwitch::sendRelayState(bool on, std::atomic<bool> const& stop) {
    return sendRelay(on, &stop);
}

bool TPLinkSwitch::setLedOff() {
    return sendLed(false);
}

bool TPLinkSwitch::setLedOn() {
    return sendLed(true);
}

bool TPLinkSwitch::sendRelay(bool on, std::atomic<bool> const* cancel) {
    switch (dialect(cancel)) {
    case Dialect::Iot:
        return sendIotRelay(on, cancel);
    case Dialect::Smart:
        return sendSmartRelay(on, cancel);
    case Dialect::Unknown:
        break;
    }
    LogDebug(VB_PLUGIN, "TPLink %s is not answering\n", m_ipAddress.c_str());
    return false;
}

bool TPLinkSwitch::sendLed(bool on) {
    switch (dialect(nullptr)) {
    case Dialect::Iot:
        return sendIotLed(on);
    case Dialect::Smart:
        return sendSmartLed(on);
    case Dialect::Unknown:
        break;
    }
    return false;
}

// ---- IOT (old Kasa commands, on 9999 or over KLAP) ----

std::string TPLinkSwitch::iotOutletId(std::atomic<bool> const* cancel) {
    std::string id = deviceId();
    if (!id.empty()) {
        return id;
    }
    try {
        const std::string reply = sendCmd(tplink::kasa::sysinfoCommand(m_plug_num), cancel);
        if (reply.empty()) {
            LogInfo(VB_PLUGIN, "No sysinfo returned\n");
            return "";
        }
        id = tplink::kasa::idFromSysinfo(reply, m_plug_num);
        if (id.empty()) {
            LogInfo(VB_PLUGIN, "No device id for plug %d in sysinfo %s\n", m_plug_num, reply.c_str());
        } else {
            setDeviceId(id);
        }
    } catch (std::exception const& ex) {
        LogInfo(VB_PLUGIN, "Error %s \n", ex.what());
    }
    return id;
}

// `cmd` addressed to this outlet, or "" when the outlet's id can't be found
// (a strip with fewer outlets, or one that isn't answering).
std::string TPLinkSwitch::appendPlugData(std::string const& cmd, std::atomic<bool> const* cancel) {
    if (m_plug_num == 0) {
        return cmd;
    }
    const std::string id = iotOutletId(cancel);
    if (id.empty()) {
        LogInfo(VB_PLUGIN, "DeviceId is empty for %s \n", m_ipAddress.c_str());
        return std::string();
    }
    return tplink::kasa::addressedCommand(cmd, m_plug_num, id);
}

// Sends an IOT command and checks the reply's err_code.
bool TPLinkSwitch::sendIot(std::string const& cmd, std::atomic<bool> const* cancel) {
    if (cmd.empty()) {
        return false;
    }
    const std::string reply = sendCmd(cmd, cancel);
    if (reply.empty()) {
        return false;
    }
    if (const long long code = tplink::kasa::replyErrCode(reply)) {
        LogWarn(VB_PLUGIN, "TPLink %s refused the command (err_code %lld): %s\n", m_ipAddress.c_str(), code,
                reply.substr(0, 200).c_str());
        return false;
    }
    return true;
}

bool TPLinkSwitch::sendIotRelay(bool on, std::atomic<bool> const* cancel) {
    return sendIot(appendPlugData(tplink::kasa::relayStateCommand(on), cancel), cancel);
}

bool TPLinkSwitch::sendIotLed(bool on) {
    const std::string cmd = on ? "{\"system\":{\"set_led_off\":{\"off\":0}}}"
                               : "{\"system\":{\"set_led_off\":{\"off\":1}}}";
    return sendIot(appendPlugData(cmd, nullptr), nullptr);
}

// ---- SMART (Tapo commands over KLAP) ----

bool TPLinkSwitch::smartCall(std::string const& method, std::string const& paramsJson, tplink::json::Value& result,
                             std::atomic<bool> const* cancel, std::string const& childId) {
    std::string error;
    bool ok = false;
    try {
        tplink::tapo::Options options;
        options.cancel = cancel;
        auto client = smartClient();
        ok = childId.empty() ? client->call(method, paramsJson, result, options, &error)
                             : client->callChild(childId, method, paramsJson, result, options, &error);
    } catch (std::exception const& ex) {
        error = ex.what();
    }
    if (ok) {
        if (m_unreachable.exchange(false)) {
            LogInfo(VB_PLUGIN, "TPLink %s is answering again\n", m_ipAddress.c_str());
        }
    } else if (!m_unreachable.exchange(true)) {
        // The first failure loudly, repeats only at debug level.
        LogWarn(VB_PLUGIN, "TPLink %s: %s failed: %s\n", m_ipAddress.c_str(), method.c_str(), error.c_str());
    } else {
        LogDebug(VB_PLUGIN, "TPLink %s: %s failed: %s\n", m_ipAddress.c_str(), method.c_str(), error.c_str());
    }
    return ok;
}

std::string TPLinkSwitch::smartOutletId(std::atomic<bool> const* cancel) {
    std::string id = deviceId();
    if (!id.empty()) {
        return id;
    }
    tplink::json::Value result;
    if (!smartCall("get_child_device_list", "{\"start_index\":0}", result, cancel)) {
        return std::string();
    }
    id = tplink::tapo::childIdAt(result, m_plug_num);
    if (id.empty()) {
        LogWarn(VB_PLUGIN, "TPLink %s has no outlet %d\n", m_ipAddress.c_str(), m_plug_num);
    } else {
        setDeviceId(id);
    }
    return id;
}

bool TPLinkSwitch::sendSmartRelay(bool on, std::atomic<bool> const* cancel) {
    const std::string params = on ? "{\"device_on\":true}" : "{\"device_on\":false}";
    tplink::json::Value result;
    if (m_plug_num <= 0) {
        return smartCall("set_device_info", params, result, cancel);
    }
    const std::string id = smartOutletId(cancel);
    return !id.empty() && smartCall("set_device_info", params, result, cancel, id);
}

// The LED belongs to the whole device, so a strip outlet sets the strip's.
// set_led_info wants the device's full LED settings back with led_rule changed.
bool TPLinkSwitch::sendSmartLed(bool on) {
    tplink::json::Value info;
    if (!smartCall("get_led_info", "", info, nullptr)) {
        return false;
    }
    std::string params = "{";
    bool first = true;
    if (info.type == tplink::json::Value::Type::Object) {
        for (size_t i = 0; i < info.keys.size() && i < info.values.size(); ++i) {
            if (info.keys[i] == "led_rule") {
                continue;
            }
            params += (first ? "" : ",") + tplink::tapo::quote(info.keys[i]) + ":" + tplink::tapo::toJson(info.values[i]);
            first = false;
        }
    }
    params += std::string(first ? "" : ",") + "\"led_rule\":" + (on ? "\"always\"" : "\"never\"") + "}";
    tplink::json::Value result;
    return smartCall("set_led_info", params, result, nullptr);
}
