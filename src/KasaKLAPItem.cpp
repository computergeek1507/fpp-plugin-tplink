#include "KasaKLAPItem.h"

#include "core/KasaProtocol.h"
#include "core/MiniJson.h"
#include "core/TapoClient.h"

#include <cstdlib>
#include <exception>

namespace {

// The first non-zero "err_code" anywhere in an IOT reply, or 0.
long long firstErrCode(tplink::json::Value const& v) {
    if (v.type != tplink::json::Value::Type::Object) {
        return 0;
    }
    for (size_t i = 0; i < v.keys.size() && i < v.values.size(); ++i) {
        tplink::json::Value const& child = v.values[i];
        if (v.keys[i] == "err_code" && child.type == tplink::json::Value::Type::Number) {
            const long long code = std::strtoll(child.text.c_str(), nullptr, 10);
            if (code != 0) {
                return code;
            }
        } else if (const long long code = firstErrCode(child)) {
            return code;
        }
    }
    return 0;
}

}  // namespace

KasaKLAPItem::KasaKLAPItem(std::string const& ip, unsigned int startChannel, tplink::tapo::Credentials const& credentials,
                           uint16_t port) :
    BaseItem(ip, startChannel),
    m_client(tplink::tapo::Client::shared(ip, credentials, port))
{
    if (credentials.empty()) {
        LogWarn(VB_PLUGIN, "KasaKLAP %s: no Kasa/Tapo account set; enter it on the plugin's settings page\n",
                ip.c_str());
    }
}

KasaKLAPItem::~KasaKLAPItem() {
}

std::string KasaKLAPItem::getInfo() {
    if (usesIot()) {
        std::string reply;
        return iotRequest(tplink::kasa::sysinfoCommand(0), reply) ? reply : std::string();
    }
    tplink::json::Value result;
    if (!call("get_device_info", "", result)) {
        return std::string();
    }
    return tplink::tapo::toJson(result);
}

void KasaKLAPItem::logResult(char const* method, bool ok, std::string const& error) {
    if (ok) {
        if (m_unreachable.exchange(false)) {
            LogInfo(VB_PLUGIN, "KasaKLAP %s is answering again\n", m_ipAddress.c_str());
        }
        return;
    }
    // Log the first failure loudly, repeats only at debug level.
    if (!m_unreachable.exchange(true)) {
        LogWarn(VB_PLUGIN, "KasaKLAP %s: %s failed: %s\n", m_ipAddress.c_str(), method, error.c_str());
    } else {
        LogDebug(VB_PLUGIN, "KasaKLAP %s: %s failed: %s\n", m_ipAddress.c_str(), method, error.c_str());
    }
}

bool KasaKLAPItem::call(std::string const& method, std::string const& paramsJson, tplink::json::Value& result,
                    std::atomic<bool> const* cancel) {
    std::string error;
    bool ok = false;
    try {
        tplink::tapo::Options options;
        options.cancel = cancel;
        ok = m_client->call(method, paramsJson, result, options, &error);
    } catch (std::exception const& ex) {
        error = ex.what();
    }
    logResult(method.c_str(), ok, error);
    return ok;
}

bool KasaKLAPItem::callChild(std::string const& childId, std::string const& method, std::string const& paramsJson,
                         tplink::json::Value& result, std::atomic<bool> const* cancel) {
    std::string error;
    bool ok = false;
    try {
        tplink::tapo::Options options;
        options.cancel = cancel;
        ok = m_client->callChild(childId, method, paramsJson, result, options, &error);
    } catch (std::exception const& ex) {
        error = ex.what();
    }
    logResult(method.c_str(), ok, error);
    return ok;
}

bool KasaKLAPItem::usesIot(std::atomic<bool> const* cancel) {
    const int known = m_dialect.load();
    if (known != Unknown) {
        return known == Iot;
    }
    std::string error;
    try {
        tplink::tapo::Options options;
        options.cancel = cancel;
        tplink::json::Value result;
        if (m_client->call("get_device_info", "", result, options, &error)) {
            m_dialect = Smart;
            return false;
        }
        if (!tplink::tapo::isNotSmartError(error)) {
            // Can't tell yet (unreachable, wrong account, ...). Let the real
            // command run and report the problem; ask again next time.
            return false;
        }
        std::string reply;
        tplink::json::Value root;
        if (m_client->request(tplink::kasa::sysinfoCommand(0), reply, options, &error) &&
            tplink::json::parse(reply, root) && root.member("system") != nullptr) {
            LogInfo(VB_PLUGIN, "KasaKLAP %s takes the older Kasa commands over KLAP; using those for it\n",
                    m_ipAddress.c_str());
            m_dialect = Iot;
            return true;
        }
    } catch (std::exception const& ex) {
        error = ex.what();
    }
    logResult("get_device_info", false, error);
    return false;
}

bool KasaKLAPItem::iotRequest(std::string const& json, std::string& reply, std::atomic<bool> const* cancel) {
    std::string error;
    bool ok = false;
    try {
        tplink::tapo::Options options;
        options.cancel = cancel;
        ok = m_client->request(json, reply, options, &error);
        if (ok) {
            tplink::json::Value root;
            if (!tplink::json::parse(reply, root)) {
                ok = false;
                error = "reply is not JSON: " + reply.substr(0, 200);
            } else if (const long long code = firstErrCode(root)) {
                ok = false;
                error = "device error " + std::to_string(code) + ": " + reply.substr(0, 200);
            }
        }
    } catch (std::exception const& ex) {
        error = ex.what();
    }
    logResult("IOT request", ok, error);
    return ok;
}
